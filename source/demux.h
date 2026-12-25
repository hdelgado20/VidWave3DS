#ifndef DEMUX_H
#define DEMUX_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Una muestra (fotograma de video o paquete de audio) dentro del archivo MP4. */
typedef struct {
    uint64_t offset;    /* posición de la muestra en el archivo */
    uint32_t size;      /* tamaño en bytes */
    uint32_t dts;       /* marca de tiempo, en unidades del timescale de la pista */
    uint32_t duration;  /* duración, en unidades del timescale */
    bool     key;       /* fotograma clave (sincronismo) */
} Mp4Sample;

typedef struct {
    uint32_t handler;        /* 'vide' o 'soun' */
    uint32_t timescale;
    uint8_t  codec[4];       /* 'avc1' o 'mp4a' */
    uint32_t sampleCount;
    Mp4Sample *samples;      /* malloc; se libera con mp4_free */

    /* video */
    uint32_t width, height;
    uint8_t  avcC[256];      /* registro de configuración H.264 (SPS y PPS) */
    uint32_t avcCLen;
    uint32_t nalLengthSize;  /* bytes del prefijo de longitud de cada NAL (normalmente 4) */

    /* audio */
    uint32_t channels;
    uint32_t sampleRate;
    uint8_t  aacConfig[16];  /* AudioSpecificConfig del esds */
    uint32_t aacConfigLen;
} Mp4Track;

typedef struct {
    Mp4Track video;
    Mp4Track audio;
    bool hasVideo;
    bool hasAudio;
} Mp4File;

/* Busca una caja de primer nivel en un archivo completo. Devuelve 1 si la encuentra.
   *offset y *size incluyen la cabecera de la caja. */
int mp4_find_box(const uint8_t *data, size_t len, const char type[4], uint64_t *offset, uint64_t *size);

/* Interpreta una caja 'moov' completa (con su cabecera) y rellena las pistas.
   Devuelve 0 si encuentra al menos una pista. */
int mp4_parse_moov(const uint8_t *moov, size_t len, Mp4File *out);

void mp4_free(Mp4File *f);

#endif
