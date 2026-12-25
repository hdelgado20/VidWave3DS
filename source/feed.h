#ifndef FEED_H
#define FEED_H
 
typedef struct {
    char id[16];
    char title[160];
    char author[64];
    int  duration;      /* segundos */
    int  views;         /* yt:statistics viewCount */
    char thumb[256];    /* miniatura 120x90 (JPEG) */
    char mp4url[384];   /* URL directa del MP4 (fase 2: reproducción) */
} Video;
 
typedef struct {
    char name[64];      /* nombre de usuario, para /feeds/api/users/NAME */
    char title[128];    /* nombre visible del canal */
} Channel;
 
/* Añade al array los videos del feed a partir de la posición 'start'
   (sin duplicados respecto a out[0..start)). Devuelve el total en out. */
int feed_parse(const char *xml, Video *out, int start, int max);
 
/* Número de entradas del feed, incluidos duplicados. Sirve para saber
   si la página venía llena y puede haber más. */
int feed_count_entries(const char *xml);
 
/* Igual que feed_parse, para resultados de canales. */
int feed_parse_channels(const char *xml, Channel *out, int start, int max);
 
#endif
 #ifndef FEED_H
#define FEED_H

typedef struct {
    char id[16];
    char title[160];
    char author[64];
    int  duration;      /* segundos */
    int  views;         /* yt:statistics viewCount */
    char thumb[256];    /* miniatura 120x90 (JPEG), para una fase posterior */
    char mp4url[384];   /* URL directa del MP4 (la usará la fase 2: reproducción) */
} Video;

/* Lee un feed Atom de la API de VidWave (formato GData v2) y rellena out
   con hasta max videos, sin duplicados. Devuelve cuántos encontró. */
int feed_parse(const char *xml, Video *out, int max);

#endif
