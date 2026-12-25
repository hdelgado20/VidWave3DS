#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "player.h"
#include "demux.h"
#include "helix/aacdec.h"

#define MAX_FILE   (48u * 1024 * 1024)
#define NAL_MAX    (512 * 1024)
#define NBUF       6
#define PACKETS    8      /* paquetes AAC por buffer (unos 0,19 s) */

static u8 *file, *nalBuf, *out;
static MVDSTD_Config cfg;
static u32 W, H, shown;
static double frameTime;

static HAACDecoder aac;
static const Mp4Track *aud;
static ndspWaveBuf wb[NBUF];
static s16 *pcm;
static u32 packet, ch, rate;
static int head, audioOn;
static u64 played, startMs;
static u32 skipTo, late;
static int paused, started;
static u16 xmap[400], ymap[240];

/* ---- Descarga ---- */
static int download(const char *url, size_t *len, char *err, size_t n) {
    char cur[512], loc[512];
    snprintf(cur, sizeof(cur), "%s", url);
    for (int hop = 0; hop < 4; hop++) {
        httpcContext c;
        u32 status = 0, got = 0, total = 0;
        if (R_FAILED(httpcOpenContext(&c, HTTPC_METHOD_GET, cur, 1))) break;
        httpcAddRequestHeaderField(&c, "User-Agent", "VidWave3DS/0.2");
        if (R_FAILED(httpcBeginRequest(&c)) ||
            R_FAILED(httpcGetResponseStatusCode(&c, &status))) { httpcCloseContext(&c); break; }
        if (status >= 301 && status <= 308) {
            loc[0] = 0;
            httpcGetResponseHeader(&c, "Location", loc, sizeof(loc));
            httpcCloseContext(&c);
            if (strncmp(loc, "http", 4) != 0) break;
            snprintf(cur, sizeof(cur), "%s", loc);
            continue;
        }
        httpcGetDownloadSizeState(&c, NULL, &total);
        if (status != 200 || !total || total > MAX_FILE || !(file = malloc(total))) {
            snprintf(err, n, status != 200 ? "Video not available (%lu)" : "Video too large (%lu MB)",
                     (unsigned long)(status != 200 ? status : total >> 20));
            httpcCloseContext(&c);
            return -1;
        }
        size_t done = 0;
        Result r = 0;
        do {
            hidScanInput();
            if (!aptMainLoop() || (hidKeysDown() & KEY_B)) { httpcCloseContext(&c); return -1; }
            u32 chunk = total - done > 0x8000 ? 0x8000 : total - done;
            r = httpcDownloadData(&c, file + done, chunk, &got);
            done += got;   /* bytes recibidos en esta llamada */
            printf("\rLoading %u%%  (B: cancel)", (unsigned)((u64)done * 100 / total));
        } while (r == (Result)HTTPC_RESULTCODE_DOWNLOADPENDING && done < total);
        httpcCloseContext(&c);
        if (done < total) break;
        *len = total;
        return 0;
    }
    snprintf(err, n, "Network error");
    return -1;
}

/* ---- Audio por partes ---- */
static void fill(ndspWaveBuf *b) {
    static s16 block[4096];
    s16 *dst = b->data_pcm16;
    u32 frames = 0;
    for (int k = 0; k < PACKETS && packet < aud->sampleCount; k++, packet++) {
        unsigned char *in = file + aud->samples[packet].offset;
        int left = aud->samples[packet].size;
        AACFrameInfo fi;
        u32 n = 1024;
        if (AACDecode(aac, &in, &left, block) == 0) {
            AACGetLastFrameInfo(aac, &fi);
            if (fi.outputSamps / ch < n) n = fi.outputSamps / ch;
            memcpy(dst + frames * ch, block, n * ch * 2);
        } else {
            memset(dst + frames * ch, 0, n * ch * 2);   /* silencio: mantiene el ritmo */
        }
        frames += n;
    }
    if (!frames) return;
    b->nsamples = frames;
    DSP_FlushDataCache(dst, frames * ch * 2);
    ndspChnWaveBufAdd(0, b);
}

static void pump(void) {
    if (!audioOn) return;
    for (int i = 0; i < NBUF && wb[head].status == NDSP_WBUF_DONE; i++) {
        played += wb[head].nsamples;
        wb[head].status = NDSP_WBUF_FREE;
        fill(&wb[head]);
        head = (head + 1) % NBUF;
    }
}

static void audio_start(const Mp4File *m) {
    aud = &m->audio;
    ch = aud->channels;
    rate = aud->sampleRate;
    if (!m->hasAudio || ch < 1 || ch > 2 || !rate || R_FAILED(ndspInit())) return;
    aac = AACInitDecoder();
    pcm = linearAlloc(NBUF * PACKETS * 1024 * 2 * sizeof(s16));
    if (!aac || !pcm) { ndspExit(); return; }
    AACFrameInfo fi = {0};
    fi.nChans = ch;
    fi.sampRateCore = rate;
    fi.profile = AAC_PROFILE_LC;
    AACSetRawBlockParams(aac, 0, &fi);
    ndspSetOutputMode(NDSP_OUTPUT_STEREO);
    ndspChnReset(0);
    ndspChnSetRate(0, rate);
    ndspChnSetFormat(0, ch == 2 ? NDSP_FORMAT_STEREO_PCM16 : NDSP_FORMAT_MONO_PCM16);
    float mix[12] = { 1.0f, 1.0f };
    ndspChnSetMix(0, mix);
    memset(wb, 0, sizeof(wb));
    packet = head = 0;
    played = 0;
    audioOn = 1;
    ndspChnSetPaused(0, true);      /* arranca con el primer fotograma */
    for (int i = 0; i < NBUF; i++) {
        wb[i].data_pcm16 = pcm + i * PACKETS * 1024 * 2;
        fill(&wb[i]);
    }
}

/* ---- Video ---- */
static double now(void) {
    if (audioOn && wb[(head + NBUF - 1) % NBUF].status != NDSP_WBUF_DONE) {
        double t = (double)(played + ndspChnGetSamplePos(0)) / rate;
        startMs = osGetTime() - (u64)(t * 1000);
        return t;
    }
    return (osGetTime() - startMs) / 1000.0;
}

/* Copia directa a la pantalla superior (girada, RGB565). Las tablas evitan
   dividir por cada pixel: la CPU de la 3DS no divide por hardware. */
static u32 dw, dh;
static void layout(void) {
    dw = W * 240 / H; dh = 240;
    if (dw > 400) { dw = 400; dh = H * 400 / W; }
    for (u32 x = 0; x < dw; x++) xmap[x] = x * W / dw;
    for (u32 y = 0; y < dh; y++) ymap[y] = y * H / dh;
}

static void show(void) {
    u16 *fb = (u16 *)gfxGetFramebuffer(GFX_TOP, GFX_LEFT, NULL, NULL);
    u32 x0 = (400 - dw) / 2, y0 = (240 - dh) / 2;
    memset(fb, 0, 400 * 240 * 2);
    for (u32 x = 0; x < dw; x++) {
        u16 *d = fb + (x + x0) * 240 + (239 - y0);
        const u16 *col = (const u16 *)out + xmap[x];
        for (u32 y = 0; y < dh; y++) *d-- = col[ymap[y] * W];
    }
    gfxFlushBuffers();
    gfxScreenSwapBuffers(GFX_TOP, false);
}

/* Se llama con cada fotograma decodificado: espera su instante y lo dibuja. */
static void present(void) {
    if (shown < skipTo) { shown++; return; }   /* buscando: no se muestra */
    double t = shown * frameTime;
    if (!started) {
        started = 1;
        startMs = osGetTime() - (u64)(t * 1000);
        if (audioOn) ndspChnSetPaused(0, false);
    }
    u64 limit = osGetTime() + 200;
    pump();
    while (now() < t && osGetTime() < limit) { pump(); svcSleepThread(1000000); }
    /* con retraso se saltan dibujos, pero nunca más de tres seguidos */
    if (now() < t + 2 * frameTime || ++late > 3) { show(); late = 0; }
    shown++;
}

static void nal(const u8 *data, u32 len) {
    if (len + 3 > NAL_MAX) return;
    memcpy(nalBuf, "\0\0\1", 3);
    memcpy(nalBuf + 3, data, len);
    GSPGPU_FlushDataCache(nalBuf, len + 3);
    u8 *ptr = nalBuf;
    u32 size = len + 3;
    int resent = 0;
    for (int i = 0; i < 16; i++) {
        MVDSTD_ProcessNALUnitOut o = {0};
        Result st = mvdstdProcessVideoFrame(ptr, size, 0, &o);
        if (MVD_CHECKNALUPROC_SUCCESS(st) && st != MVD_STATUS_PARAMSET &&
            st != MVD_STATUS_INCOMPLETEPROCESSING &&
            mvdstdRenderVideoFrame(&cfg, true) == MVD_STATUS_OK) {
            GSPGPU_InvalidateDataCache(out, W * H * 2);
            present();
        }
        if (st != MVD_STATUS_INCOMPLETEPROCESSING) break;
        if (o.remaining_size > 0 && o.remaining_size < size) {
            ptr += size - o.remaining_size;
            size = o.remaining_size;
        } else if (!resent) resent = 1;   /* primer IDR: reenviar */
        else break;
    }
}

/* ---- Controles ---- */
static void draw_bar(u32 frame, u32 count) {
    char bar[33];
    u32 fill_n = (u32)((u64)frame * 32 / count);
    for (u32 i = 0; i < 32; i++) bar[i] = i < fill_n ? '=' : (i == fill_n ? 'O' : '-');
    bar[32] = 0;
    u32 a = frame * frameTime, b = count * frameTime;
    printf("\x1b[14;5H%s", bar);
    printf("\x1b[16;14H%lu:%02lu / %lu:%02lu   ", (unsigned long)(a / 60),
           (unsigned long)(a % 60), (unsigned long)(b / 60), (unsigned long)(b % 60));
    printf("\x1b[22;1H  << 5s      %s     5s >>     NEXT", paused ? "PLAY " : "PAUSE");
    printf("\x1b[26;1H  Left/Right: seek   A: pause\n  R: next video      B: back");
}

/* Prepara el audio para continuar desde el instante t. */
static void audio_seek(double t) {
    if (!audioOn) return;
    ndspChnSetPaused(0, true);
    ndspChnWaveBufClear(0);
    packet = (u32)(t * rate / 1024);
    if (packet > aud->sampleCount) packet = aud->sampleCount;
    played = (u64)packet * 1024;
    head = 0;
    for (int i = 0; i < NBUF; i++) { wb[i].status = NDSP_WBUF_FREE; fill(&wb[i]); }
}

static void params(const Mp4Track *v) {
    const u8 *c = v->avcC;
    u32 p = 5;
    for (int set = 0; set < 2 && p < v->avcCLen; set++) {
        u32 count = c[p++] & (set ? 0xFF : 0x1F);
        while (count-- && p + 2 <= v->avcCLen) {
            u32 l = (c[p] << 8) | c[p + 1];
            p += 2;
            if (p + l > v->avcCLen) return;
            nal(c + p, l);
            p += l;
        }
    }
}

int player_play(const char *url, char *err, size_t errSize) {
    Mp4File m = {0};
    size_t len = 0;
    u64 off, size;
    int result = -1;
    err[0] = 0;
    file = nalBuf = out = NULL;
    pcm = NULL;
    aac = NULL;
    audioOn = 0;
    shown = skipTo = late = 0;
    paused = started = 0;

    gfxInit(GSP_RGB565_OES, GSP_BGR8_OES, false);
    consoleInit(GFX_BOTTOM, NULL);
    gfxSetDoubleBuffering(GFX_BOTTOM, false);
    if (download(url, &len, err, errSize) != 0) goto end;
    if (!mp4_find_box(file, len, "moov", &off, &size) ||
        mp4_parse_moov(file + off, size, &m) != 0 || !m.hasVideo ||
        !m.video.sampleCount || !m.video.timescale) {
        snprintf(err, errSize, "Unsupported video");
        goto end;
    }
    const Mp4Track *v = &m.video;
    W = v->width;
    H = v->height;
    frameTime = (double)v->samples[0].duration / v->timescale;
    if (R_FAILED(mvdstdInit(MVDMODE_VIDEOPROCESSING, MVD_INPUT_H264, MVD_OUTPUT_BGR565,
                            MVD_DEFAULT_WORKBUF_SIZE, NULL))) {
        snprintf(err, errSize, "Video decoder needs a New 3DS / 2DS");
        goto end;
    }
    out = linearMemAlign(W * H * 2, 0x80);
    nalBuf = linearMemAlign(NAL_MAX, 0x80);
    if (!out || !nalBuf) {
        snprintf(err, errSize, "Out of memory");
    } else {
        mvdstdGenerateDefaultConfig(&cfg, W, H, W, H, NULL, (u32 *)out, (u32 *)out);
        consoleClear();
        layout();
        audio_start(&m);
        if (!audioOn) printf("No audio (is /3ds/dspfirm.cdc there?)\n");
        params(v);
        u32 i = 0, count = v->sampleCount, tick = 0;
        while (i < count && aptMainLoop()) {
            hidScanInput();
            u32 k = hidKeysDown();
            int seek = 0;
            if (k & KEY_TOUCH) {
                touchPosition tp;
                hidTouchRead(&tp);
                if (tp.py >= 152 && tp.py < 200) {
                    if (tp.px < 80) k |= KEY_DLEFT;
                    else if (tp.px < 160) k |= KEY_A;
                    else if (tp.px < 240) k |= KEY_DRIGHT;
                    else k |= KEY_R;
                }
            }
            if (k & KEY_B) break;
            if (k & KEY_R) { result = 1; goto stop; }
            if (k & KEY_DLEFT) seek = -5;
            if (k & KEY_DRIGHT) seek = 5;
            if (k & KEY_A) {
                paused = !paused;
                if (audioOn && started) ndspChnSetPaused(0, paused);
                if (!paused) startMs = osGetTime() - (u64)(shown * frameTime * 1000);
                draw_bar(shown < count ? shown : count, count);
            }
            if (seek) {
                double t = i * frameTime + seek;
                u32 target = t > 0 ? (u32)(t / frameTime) : 0;
                if (target >= count) target = count - 1;
                u32 key = target;
                while (key > 0 && !v->samples[key].key) key--;
                audio_seek(target * frameTime);
                i = shown = key;
                skipTo = target;
                started = 0;
                paused = 0;
                draw_bar(target, count);
                params(v);
            }
            if (paused) { gspWaitForVBlank(); continue; }
            const u8 *d = file + v->samples[i].offset;
            u32 pos = 0, total = v->samples[i].size;
            while (pos + v->nalLengthSize <= total) {
                u32 l = 0;
                for (u32 n = 0; n < v->nalLengthSize; n++) l = (l << 8) | d[pos++];
                if (!l || l > total - pos) break;
                nal(d + pos, l);
                pos += l;
            }
            pump();
            i++;
            if (++tick % 12 == 0) draw_bar(i, count);
        }
        result = 0;
stop: ;
    }
    mvdstdExit();
end:
    if (audioOn) { ndspChnReset(0); ndspExit(); }
    if (aac) AACFreeDecoder(aac);
    if (pcm) linearFree(pcm);
    if (out) linearFree(out);
    if (nalBuf) linearFree(nalBuf);
    mp4_free(&m);
    free(file);
    gfxExit();
    return result;
}
