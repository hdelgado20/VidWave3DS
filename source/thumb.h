#ifndef THUMB_H
#define THUMB_H

#include <stdbool.h>
#include <3ds.h>
#include <citro2d.h>

/* Lado de la textura: potencia de dos que cubre la miniatura de 120x90 */
#define THUMB_TEX 128

typedef enum {
    THUMB_NONE,    /* todavía no se ha intentado cargar */
    THUMB_OK,      /* textura lista para dibujar */
    THUMB_FAILED   /* la descarga o la decodificación fallaron; no se reintenta */
} ThumbState;

typedef struct {
    ThumbState state;
    C3D_Tex tex;
    Tex3DS_SubTexture sub;
} Thumb;

/* Descarga una miniatura JPEG, la decodifica y crea la textura.
   Devuelve true si la textura está lista. Si falla, la lista sigue
   funcionando con la caja oscura de siempre. */
bool thumb_load(Thumb *t, const char *url);

/* Libera la textura (debe hacerse antes de ui_exit). */
void thumb_free(Thumb *t);

#endif
