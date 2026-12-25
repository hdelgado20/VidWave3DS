#include <3ds.h>
#include <stdlib.h>
#include <string.h>
#include "net.h"
#include "thumb.h"

/* stb_image: solo JPEG, sin acceso a ficheros (la consola descarga los datos). */
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STB_IMAGE_IMPLEMENTATION
#include "third_party/stb_image.h"

/* Posición de un píxel dentro de un tile de 8x8: orden Morton.
   Comprobado contra el swizzle de tex3ds. */
static u32 morton_in_tile(u32 x, u32 y) {
    return (x & 1) | ((y & 1) << 1) | ((x & 2) << 1) | ((y & 2) << 2) | ((x & 4) << 2) | ((y & 4) << 3);
}

bool thumb_load(Thumb *t, const char *url) {
    t->state = THUMB_FAILED;

    char *jpeg = NULL;
    size_t jpegLen = 0;
    if (net_fetch(url, &jpeg, &jpegLen) != 0) return false;

    int w = 0, h = 0, comp = 0;
    unsigned char *pixels = stbi_load_from_memory((const unsigned char *)jpeg, (int)jpegLen, &w, &h, &comp, 4);
    free(jpeg);
    if (pixels == NULL) return false;

    if (w <= 0 || h <= 0) {
        stbi_image_free(pixels);
        return false;
    }

    /* Si la imagen no cabe en la textura, se reduce tomando un píxel de cada 'step'. */
    int step = 1;
    while ((w + step - 1) / step > THUMB_TEX || (h + step - 1) / step > THUMB_TEX) step++;
    const int dw = (w + step - 1) / step;
    const int dh = (h + step - 1) / step;

    if (!C3D_TexInit(&t->tex, THUMB_TEX, THUMB_TEX, GPU_RGBA8)) {
        stbi_image_free(pixels);
        return false;
    }

    /* La GPU lee la textura en tiles de 8x8 (orden Morton dentro del tile
       y tiles en orden de filas). Los datos deben estar en memoria linear. */
    const size_t texPixels = (size_t)THUMB_TEX * THUMB_TEX;
    const u32 tilesPerRow = THUMB_TEX / 8;
    u32 *tiled = (u32 *)linearAlloc(texPixels * sizeof(u32));
    if (tiled == NULL) {
        stbi_image_free(pixels);
        C3D_TexDelete(&t->tex);
        return false;
    }
    memset(tiled, 0, texPixels * sizeof(u32));   /* transparente fuera de la imagen */

    for (int y = 0; y < dh; y++) {
        for (int x = 0; x < dw; x++) {
            const unsigned char *p = pixels + ((size_t)(y * step) * w + (size_t)(x * step)) * 4;
            u32 tile = (u32)(y >> 3) * tilesPerRow + (u32)(x >> 3);
            u32 idx = tile * 64 + morton_in_tile((u32)(x & 7), (u32)(y & 7));
            tiled[idx] = C2D_Color32(p[0], p[1], p[2], p[3]);
        }
    }
    stbi_image_free(pixels);

    C3D_TexUpload(&t->tex, tiled);
    C3D_TexFlush(&t->tex);
    linearFree(tiled);

    /* Sub-textura normal (tex3ds): top > bottom, origen en la esquina superior izquierda */
    t->sub.width  = (u16)dw;
    t->sub.height = (u16)dh;
    t->sub.left   = 0.0f;
    t->sub.top    = 1.0f;
    t->sub.right  = (float)dw / THUMB_TEX;
    t->sub.bottom = 1.0f - (float)dh / THUMB_TEX;

    t->state = THUMB_OK;
    return true;
}

void thumb_free(Thumb *t) {
    if (t->state == THUMB_OK) C3D_TexDelete(&t->tex);
    t->state = THUMB_NONE;
}
