#ifndef UI_H
#define UI_H

#include <stdbool.h>
#include <3ds.h>
#include <citro2d.h>
#include "feed.h"
#include "thumb.h"

#define UI_TABS 4   /* Featured, Most viewed, Most discussed, Favorites */
#define UI_ROWS 4   /* filas visibles en la pantalla superior */

/* Colores inspirados en m.vidwave.me; el de marca es el theme-color de la web (#2a5db0) */
#define COL_BRAND      C2D_Color32(0x2a, 0x5d, 0xb0, 0xff)
#define COL_BRAND_DARK C2D_Color32(0x1f, 0x46, 0x88, 0xff)
#define COL_BG         C2D_Color32(0xf3, 0xf5, 0xf9, 0xff)
#define COL_ROW        C2D_Color32(0xff, 0xff, 0xff, 0xff)
#define COL_SELECTED   C2D_Color32(0xdc, 0xe8, 0xfb, 0xff)
#define COL_TEXT       C2D_Color32(0x22, 0x22, 0x22, 0xff)
#define COL_MUTED      C2D_Color32(0x6b, 0x72, 0x80, 0xff)
#define COL_SEPARATOR  C2D_Color32(0xdd, 0xdf, 0xe5, 0xff)
#define COL_WHITE      C2D_Color32(0xff, 0xff, 0xff, 0xff)
#define COL_SOFT       C2D_Color32(0xb8, 0xc0, 0xd0, 0xff)
#define COL_THUMB      C2D_Color32(0x2b, 0x2f, 0x3a, 0xff)
#define COL_BUTTON     C2D_Color32(0x2a, 0x5d, 0xb0, 0xff)

typedef enum {
    LIST_VIDEOS,
    LIST_CHANNELS
} ListKind;

extern const char *UI_TAB_LABELS[UI_TABS];

/* Todo lo que la interfaz necesita para dibujar un fotograma */
typedef struct {
    ListKind kind;
    const Video *videos;
    Thumb *thumbs;
    Thumb *avatars;
    const Channel *channels;
    int count;
    int selected;
    int scrollTop;
    int tab;            /* pestaña de feed activa; -1 si la lista viene de una búsqueda */
    int loading;
    int hasMore;
    const char *label;  /* texto a la derecha de la cabecera */
    const char *status; /* mensaje centrado: cargando, sin resultados o error */
    const char *notice; /* mensaje en el pie; si está vacío se muestran los controles */
} UiState;

bool ui_init(void);
void ui_exit(void);
void ui_draw(const UiState *s);

#endif
