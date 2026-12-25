#include <stdlib.h>
#include <string.h>
#include "demux.h"

#define FOURCC(a, b, c, d) (((uint32_t)(a) << 24) | ((uint32_t)(b) << 16) | ((uint32_t)(c) << 8) | (uint32_t)(d))

static uint32_t rd16(const uint8_t *p) {
    return ((uint32_t)p[0] << 8) | p[1];
}

static uint32_t rd32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint64_t rd64(const uint8_t *p) {
    return ((uint64_t)rd32(p) << 32) | rd32(p + 4);
}

/* Lee la cabecera de la caja que empieza en pos (dentro de [pos,end)).
   payload = inicio del contenido; next = inicio de la caja siguiente. */
static int next_box(const uint8_t *b, size_t pos, size_t end, uint32_t *type, size_t *payload, size_t *next) {
    if (pos + 8 > end) return 0;
    uint64_t size = rd32(b + pos);
    *type = rd32(b + pos + 4);
    size_t hdr = 8;
    if (size == 1) {
        if (pos + 16 > end) return 0;
        size = rd64(b + pos + 8);
        hdr = 16;
    } else if (size == 0) {
        size = end - pos;
    }
    if (size < hdr || size > end - pos) return 0;
    *payload = pos + hdr;
    *next = pos + (size_t)size;
    return 1;
}

/* Primera caja hija de tipo 'want' dentro de [start,end). */
static int find_child(const uint8_t *b, size_t start, size_t end, uint32_t want, size_t *payload, size_t *boxEnd) {
    uint32_t type;
    size_t p, n;
    size_t pos = start;
    while (next_box(b, pos, end, &type, &p, &n)) {
        if (type == want) {
            *payload = p;
            *boxEnd = n;
            return 1;
        }
        pos = n;
    }
    return 0;
}

int mp4_find_box(const uint8_t *data, size_t len, const char type[4], uint64_t *offset, uint64_t *size) {
    uint32_t want = FOURCC(type[0], type[1], type[2], type[3]);
    uint32_t t;
    size_t p, n;
    size_t pos = 0;
    while (next_box(data, pos, len, &t, &p, &n)) {
        if (t == want) {
            *offset = pos;
            *size = n - pos;
            return 1;
        }
        pos = n;
    }
    return 0;
}

/* Longitud variable de los descriptores MPEG-4 (hasta 4 bytes). */
static int read_desc_len(const uint8_t *b, size_t *pos, size_t end, uint32_t *len) {
    uint32_t n = 0;
    for (int i = 0; i < 4; i++) {
        if (*pos >= end) return 0;
        uint8_t c = b[(*pos)++];
        n = (n << 7) | (c & 0x7F);
        if (!(c & 0x80)) {
            *len = n;
            return 1;
        }
    }
    return 0;
}

/* esds: ES_Descriptor (0x03) -> DecoderConfigDescriptor (0x04) -> DecSpecificInfo (0x05). */
static int parse_esds(const uint8_t *b, size_t p, size_t e, Mp4Track *t) {
    size_t pos = p + 4;   /* versión y banderas */
    uint32_t len;

    if (pos >= e || b[pos] != 0x03) return 0;
    pos++;
    if (!read_desc_len(b, &pos, e, &len)) return 0;
    if (pos + 3 > e) return 0;

    uint8_t flags = b[pos + 2];
    pos += 3;                       /* ES_ID (2 bytes) + banderas */
    if (flags & 0x80) pos += 2;     /* dependencia de flujo */
    if (flags & 0x40) {             /* URL */
        if (pos >= e) return 0;
        pos += 1 + b[pos];
    }
    if (flags & 0x20) pos += 2;     /* OCR */

    if (pos >= e || b[pos] != 0x04) return 0;
    pos++;
    if (!read_desc_len(b, &pos, e, &len)) return 0;
    pos += 13;                      /* tipo de objeto, flujo, tamaños y bitrates */
    if (pos > e) return 0;

    if (pos >= e || b[pos] != 0x05) return 0;
    pos++;
    if (!read_desc_len(b, &pos, e, &len)) return 0;
    if (len > sizeof(t->aacConfig) || pos + len > e) return 0;

    memcpy(t->aacConfig, b + pos, len);
    t->aacConfigLen = len;
    return 1;
}

/* stsd: descripción del códec. Para video, avc1 con avcC; para audio, mp4a con esds. */
static int parse_stsd(const uint8_t *b, size_t p, size_t e, Mp4Track *t) {
    if (p + 8 > e) return 0;
    if (rd32(b + p + 4) < 1) return 0;

    uint32_t type;
    size_t entP, entN;
    if (!next_box(b, p + 8, e, &type, &entP, &entN)) return 0;

    /* el tipo de la entrada está en la cabecera de la caja: entP - 4 */
    memcpy(t->codec, b + entP - 4, 4);

    if (t->handler == FOURCC('v', 'i', 'd', 'e')) {
        /* SampleEntry (8) + campos visuales: ancho en +24, alto en +26; hijos desde +70 */
        if (entP + 70 > entN) return 0;
        t->width = rd16(b + entP + 24);
        t->height = rd16(b + entP + 26);

        size_t c, cn;
        if (find_child(b, entP + 78, entN, FOURCC('a', 'v', 'c', 'C'), &c, &cn)) {
            size_t len = cn - c;
            if (len > sizeof(t->avcC)) len = sizeof(t->avcC);
            memcpy(t->avcC, b + c, len);
            t->avcCLen = (uint32_t)len;
            t->nalLengthSize = (b[c + 4] & 3) + 1;
        }
    } else if (t->handler == FOURCC('s', 'o', 'u', 'n')) {
        /* SampleEntry (8) + canales en +16, frecuencia (16.16) en +24; hijos desde +28 */
        if (entP + 28 > entN) return 0;
        t->channels = rd16(b + entP + 16);
        t->sampleRate = rd32(b + entP + 24) >> 16;

        size_t c, cn;
        if (find_child(b, entP + 28, entN, FOURCC('e', 's', 'd', 's'), &c, &cn)) {
            if (!parse_esds(b, c, cn, t)) return 0;
        }
    }
    return 1;
}

/* stbl: tablas que dicen dónde está cada muestra, su tamaño, su tiempo y si es clave. */
static int parse_stbl(const uint8_t *b, size_t s, size_t e, Mp4Track *t) {
    size_t sdP = 0, sdN = 0, sttsP = 0, sttsN = 0, ssP = 0, ssN = 0;
    size_t scP = 0, scN = 0, szP = 0, szN = 0, coP = 0, coN = 0;
    int has_sd = 0, has_tts = 0, has_ss = 0, has_sc = 0, has_sz = 0, has_co = 0, is64 = 0;

    uint32_t type;
    size_t p, n, pos = s;
    while (next_box(b, pos, e, &type, &p, &n)) {
        switch (type) {
        case FOURCC('s', 't', 's', 'd'): sdP = p; sdN = n; has_sd = 1; break;
        case FOURCC('s', 't', 't', 's'): sttsP = p; sttsN = n; has_tts = 1; break;
        case FOURCC('s', 't', 's', 's'): ssP = p; ssN = n; has_ss = 1; break;
        case FOURCC('s', 't', 's', 'c'): scP = p; scN = n; has_sc = 1; break;
        case FOURCC('s', 't', 's', 'z'): szP = p; szN = n; has_sz = 1; break;
        case FOURCC('s', 't', 'c', 'o'): coP = p; coN = n; has_co = 1; is64 = 0; break;
        case FOURCC('c', 'o', '6', '4'): coP = p; coN = n; has_co = 1; is64 = 1; break;
        default: break;
        }
        pos = n;
    }
    if (!has_sd || !has_tts || !has_sc || !has_sz || !has_co) return 0;

    /* stsz: tamaño fijo o uno por muestra */
    if (szP + 12 > szN) return 0;
    uint32_t fixedSize = rd32(b + szP + 4);
    uint32_t count = rd32(b + szP + 8);
    if (count == 0) return 0;
    if (fixedSize == 0 && szP + 12 + (size_t)count * 4 > szN) return 0;

    t->samples = calloc(count, sizeof(Mp4Sample));
    if (t->samples == NULL) return 0;
    t->sampleCount = count;
    for (uint32_t i = 0; i < count; i++) {
        t->samples[i].size = fixedSize ? fixedSize : rd32(b + szP + 12 + (size_t)i * 4);
        t->samples[i].key = true;   /* se corrige con stss si existe */
    }

    /* stts: duración de cada muestra; de ahí salen las marcas de tiempo */
    if (sttsP + 8 > sttsN) return 0;
    uint32_t ttsCount = rd32(b + sttsP + 4);
    if (sttsP + 8 + (size_t)ttsCount * 8 > sttsN) return 0;
    uint32_t idx = 0;
    uint32_t dts = 0;
    for (uint32_t i = 0; i < ttsCount && idx < count; i++) {
        uint32_t runLen = rd32(b + sttsP + 8 + (size_t)i * 8);
        uint32_t delta = rd32(b + sttsP + 12 + (size_t)i * 8);
        for (uint32_t k = 0; k < runLen && idx < count; k++) {
            t->samples[idx].dts = dts;
            t->samples[idx].duration = delta;
            dts += delta;
            idx++;
        }
    }

    /* stsc + stco/co64: en qué fragmento está cada muestra y en qué posición del archivo */
    if (scP + 8 > scN || coP + 8 > coN) return 0;
    uint32_t scCount = rd32(b + scP + 4);
    uint32_t chunkCount = rd32(b + coP + 4);
    uint32_t entryBytes = is64 ? 8 : 4;
    if (scP + 8 + (size_t)scCount * 12 > scN) return 0;
    if (coP + 8 + (size_t)chunkCount * entryBytes > coN) return 0;
    if (scCount == 0) return 0;

    uint32_t si = 0;
    uint32_t j = 0;
    for (uint32_t c = 1; c <= chunkCount && si < count; c++) {
        while (j + 1 < scCount && rd32(b + scP + 8 + (size_t)(j + 1) * 12) <= c) j++;
        uint32_t perChunk = rd32(b + scP + 12 + (size_t)j * 12);

        const uint8_t *entry = b + coP + 8 + (size_t)(c - 1) * entryBytes;
        uint64_t off = is64 ? rd64(entry) : rd32(entry);

        for (uint32_t k = 0; k < perChunk && si < count; k++) {
            t->samples[si].offset = off;
            off += t->samples[si].size;
            si++;
        }
    }

    /* stss: muestras de sincronismo (fotogramas clave). Sin stss, todas lo son. */
    if (has_ss) {
        if (ssP + 8 > ssN) return 0;
        uint32_t ssCount = rd32(b + ssP + 4);
        if (ssP + 8 + (size_t)ssCount * 4 > ssN) return 0;
        for (uint32_t i = 0; i < count; i++) t->samples[i].key = false;
        for (uint32_t i = 0; i < ssCount; i++) {
            uint32_t num = rd32(b + ssP + 8 + (size_t)i * 4);
            if (num >= 1 && num <= count) t->samples[num - 1].key = true;
        }
    }

    return parse_stsd(b, sdP, sdN, t);
}

/* trak: mdhd (timescale), hdlr (tipo de pista) y stbl. */
static int parse_trak(const uint8_t *b, size_t s, size_t e, Mp4Track *t) {
    size_t mdiaP, mdiaN, mdhdP, mdhdN, hdlrP, hdlrN, minfP, minfN, stblP, stblN;

    if (!find_child(b, s, e, FOURCC('m', 'd', 'i', 'a'), &mdiaP, &mdiaN)) return 0;
    if (!find_child(b, mdiaP, mdiaN, FOURCC('m', 'd', 'h', 'd'), &mdhdP, &mdhdN)) return 0;
    if (!find_child(b, mdiaP, mdiaN, FOURCC('h', 'd', 'l', 'r'), &hdlrP, &hdlrN)) return 0;
    if (!find_child(b, mdiaP, mdiaN, FOURCC('m', 'i', 'n', 'f'), &minfP, &minfN)) return 0;
    if (!find_child(b, minfP, minfN, FOURCC('s', 't', 'b', 'l'), &stblP, &stblN)) return 0;

    if (mdhdP + 24 > mdhdN || hdlrP + 12 > hdlrN) return 0;

    uint8_t ver = b[mdhdP];
    t->timescale = (ver == 1) ? rd32(b + mdhdP + 20) : rd32(b + mdhdP + 12);
    t->handler = rd32(b + hdlrP + 8);

    return parse_stbl(b, stblP, stblN, t);
}

int mp4_parse_moov(const uint8_t *moov, size_t len, Mp4File *out) {
    memset(out, 0, sizeof(*out));

    uint32_t type;
    size_t mp, mn;
    if (!next_box(moov, 0, len, &type, &mp, &mn) || type != FOURCC('m', 'o', 'o', 'v')) return -1;

    size_t pos = mp;
    size_t p, n;
    while (next_box(moov, pos, mn, &type, &p, &n)) {
        if (type == FOURCC('t', 'r', 'a', 'k')) {
            Mp4Track tr;
            memset(&tr, 0, sizeof(tr));
            if (!parse_trak(moov, p, n, &tr)) {
                free(tr.samples);
            } else if (tr.handler == FOURCC('v', 'i', 'd', 'e') && !out->hasVideo) {
                out->video = tr;
                out->hasVideo = true;
            } else if (tr.handler == FOURCC('s', 'o', 'u', 'n') && !out->hasAudio) {
                out->audio = tr;
                out->hasAudio = true;
            } else {
                free(tr.samples);
            }
        }
        pos = n;
    }

    return (out->hasVideo || out->hasAudio) ? 0 : -1;
}

void mp4_free(Mp4File *f) {
    free(f->video.samples);
    free(f->audio.samples);
    memset(f, 0, sizeof(*f));
}
