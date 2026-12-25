#include <stdio.h>
#include <string.h>
#include "ui.h"

#define HEADER_H 30
#define TABS_H   24
#define ROW_H    40
#define LIST_Y   (HEADER_H + TABS_H)
#define FOOTER_Y (LIST_Y + UI_ROWS * ROW_H)

static C3D_RenderTarget *g_top = NULL;
static C3D_RenderTarget *g_bottom = NULL;
static C2D_TextBuf g_buf = NULL;

const char *UI_TAB_LABELS[UI_TABS] = { "Featured", "Most viewed", "Most discussed", "Favorites" };

bool ui_init(void) {
    gfxInitDefault();
    if (!C3D_Init(C3D_DEFAULT_CMDBUF_SIZE)) return false;
    if (!C2D_Init(C2D_DEFAULT_MAX_OBJECTS)) return false;
    C2D_Prepare();

    g_top = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    g_bottom = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
    g_buf = C2D_TextBufNew(8192);

    return g_buf != NULL;
}

void ui_exit(void) {
    if (g_buf) C2D_TextBufDelete(g_buf);
    C2D_Fini();
    C3D_Fini();
    gfxExit();
}

/* ---- Utilidades de dibujo ---- */

static void rect(float x, float y, float w, float h, u32 color) {
    C2D_DrawRectSolid(x, y, 0.5f, w, h, color);
}

/* Ancho de un texto con la fuente del sistema (NULL = fuente del sistema). */
static float text_width(const char *str, float scale) {
    C2D_Text t;
    float w = 0.0f, h = 0.0f;
    C2D_TextFontParse(&t, NULL, g_buf, str);
    C2D_TextGetDimensions(&t, scale, scale, &w, &h);
    return w;
}

static void text_at(const char *str, float x, float y, float scale, u32 color) {
    C2D_Text t;
    C2D_TextFontParse(&t, NULL, g_buf, str);
    C2D_DrawText(&t, C2D_WithColor, x, y, 0.5f, scale, scale, color);
}

static void text_center(const char *str, float cx, float y, float scale, u32 color) {
    text_at(str, cx - text_width(str, scale) / 2.0f, y, scale, color);
}

/* Copia como máximo maxChars caracteres (no bytes) y añade "..." si hay corte.
   No parte nunca una secuencia UTF-8. */
static void truncate_utf8(const char *src, int maxChars, char *dst, size_t size) {
    int chars = 0;
    size_t o = 0;
    size_t i = 0;
    int cut = 0;

    while (src[i] != '\0') {
        unsigned char c = (unsigned char)src[i];
        size_t seq = 1;
        if (c >= 0xC0) {
            while (((unsigned char)src[i + seq] & 0xC0) == 0x80) seq++;
        }

        if (chars == maxChars || o + seq + 4 > size) {
            cut = 1;
            break;
        }

        memcpy(dst + o, src + i, seq);
        o += seq;
        i += seq;
        chars++;
    }

    if (cut) {
        strcpy(dst + o, "...");
    } else {
        dst[o] = '\0';
    }
}

/* Primera letra del nombre en mayúscula, para la caja de un canal. */
static char initial_of(const char *name) {
    char c = name[0];
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    return (c != '\0') ? c : '?';
}

/* ---- Cabecera, pestañas y pie ---- */

static void draw_header(const UiState *s) {
    rect(0, 0, 400, HEADER_H, COL_BRAND);
    text_at("VidWave", 10, 6, 0.6f, COL_WHITE);

    if (s->label && s->label[0] != '\0') {
        char shown[40];
        truncate_utf8(s->label, 26, shown, sizeof(shown));
        text_at(shown, 390 - text_width(shown, 0.42f), 10, 0.42f, COL_WHITE);
    }
}

static void draw_tabs(const UiState *s) {
    rect(0, HEADER_H, 400, TABS_H, COL_ROW);
    float tabW = 400.0f / UI_TABS;
    for (int t = 0; t < UI_TABS; t++) {
        float x = t * tabW;
        u32 color = (t == s->tab) ? COL_BRAND_DARK : COL_MUTED;
        text_center(UI_TAB_LABELS[t], x + tabW / 2.0f, HEADER_H + 5, 0.44f, color);
        if (t == s->tab) rect(x + 20, HEADER_H + TABS_H - 3, tabW - 40, 3, COL_BRAND);
    }
    rect(0, LIST_Y - 1, 400, 1, COL_SEPARATOR);
}

static void draw_footer(const UiState *s) {
    rect(0, FOOTER_Y, 400, 240 - FOOTER_Y, COL_ROW);
    if (s->notice && s->notice[0] != '\0') {
        text_at(s->notice, 8, FOOTER_Y + 6, 0.36f, COL_BRAND_DARK);
    } else {
        text_at("A open   X search videos   Y channels   B back   L/R tabs   START quit",
                8, FOOTER_Y + 6, 0.32f, COL_MUTED);
    }
}

/* ---- Filas de la lista ---- */

static void draw_video_rows(const UiState *s) {
    for (int row = 0; row < UI_ROWS && s->scrollTop + row < s->count; row++) {
        int idx = s->scrollTop + row;
        const Video *v = &s->videos[idx];
        float y = LIST_Y + row * ROW_H;
        int sel = (idx == s->selected);

        rect(0, y, 400, ROW_H, sel ? COL_SELECTED : COL_ROW);
        if (sel) rect(0, y, 3, ROW_H, COL_BRAND);

        /* miniatura: caja oscura de fondo; si la imagen está cargada, 120x90 reducida a 40x30 */
        rect(12, y + 5, 52, 30, COL_THUMB);
        char dur[12];
        snprintf(dur, sizeof(dur), "%d:%02d", v->duration / 60, v->duration % 60);

        Thumb *th = &s->thumbs[idx];
        if (th->state == THUMB_OK) {
            C2D_Image img = { &th->tex, &th->sub };
            C2D_DrawImageAt(img, 18, y + 5, 0.5f, NULL, 1.0f / 3.0f, 1.0f / 3.0f);
            /* la duración va sobre una franja oscura semitransparente para leerse sobre la imagen */
            rect(12, y + 22, 52, 13, C2D_Color32(0, 0, 0, 0xA0));
            text_center(dur, 38, y + 23, 0.36f, COL_WHITE);
        } else {
            text_center(dur, 38, y + 12, 0.36f, COL_WHITE);
        }

        char title[64];
        truncate_utf8(v->title, 40, title, sizeof(title));
        text_at(title, 74, y + 5, 0.46f, COL_TEXT);

        char meta[96];
        snprintf(meta, sizeof(meta), "%d views  |  %s", v->views, v->author[0] ? v->author : "Unknown");
        text_at(meta, 74, y + 22, 0.38f, COL_MUTED);

        rect(74, y + ROW_H - 1, 326, 1, COL_SEPARATOR);
    }
}

static void draw_channel_rows(const UiState *s) {
    for (int row = 0; row < UI_ROWS && s->scrollTop + row < s->count; row++) {
        int idx = s->scrollTop + row;
        const Channel *c = &s->channels[idx];
        float y = LIST_Y + row * ROW_H;
        int sel = (idx == s->selected);

        rect(0, y, 400, ROW_H, sel ? COL_SELECTED : COL_ROW);
        if (sel) rect(0, y, 3, ROW_H, COL_BRAND);

        /* avatar del canal; si todavía no se ha cargado, la inicial sobre la caja azul */
        rect(12, y + 5, 52, 30, COL_BRAND);
        Thumb *av = &s->avatars[idx];
        if (av->state == THUMB_OK) {
            float longest = (float)((av->sub.width > av->sub.height) ? av->sub.width : av->sub.height);
            float sc = 30.0f / longest;
            C2D_Image img = { &av->tex, &av->sub };
            C2D_DrawImageAt(img, 23, y + 5, 0.5f, NULL, sc, sc);
        } else {
            char letter[2] = { initial_of(c->name), '\0' };
            text_center(letter, 38, y + 9, 0.7f, COL_WHITE);
        }

        char title[64];
        truncate_utf8(c->title, 40, title, sizeof(title));
        text_at(title, 74, y + 5, 0.46f, COL_TEXT);

        char meta[96];
        snprintf(meta, sizeof(meta), "Channel  |  %s", c->name);
        text_at(meta, 74, y + 22, 0.38f, COL_MUTED);

        rect(74, y + ROW_H - 1, 326, 1, COL_SEPARATOR);
    }
}

/* Mensaje centrado en la lista: cargando, sin resultados o error */
static void draw_list_status(const UiState *s) {
    if ((s->count == 0 || s->loading) && s->status && s->status[0] != '\0') {
        text_center(s->status, 200, LIST_Y + 60, 0.55f, COL_MUTED);
    }
}

/* ---- Pantalla superior ---- */

static void draw_top(const UiState *s) {
    draw_header(s);
    draw_tabs(s);

    if (s->kind == LIST_CHANNELS) {
        draw_channel_rows(s);
    } else {
        draw_video_rows(s);
    }

    draw_list_status(s);
    draw_footer(s);
}

/* ---- Pantalla inferior: detalles del elemento seleccionado ---- */

static void draw_video_details(const UiState *s) {
    rect(0, 0, 320, HEADER_H, COL_BRAND);
    text_at("Details", 10, 6, 0.6f, COL_WHITE);

    const Video *v = &s->videos[s->selected];

    char meta[96];
    snprintf(meta, sizeof(meta), "%d:%02d  |  %d views  |  By %s", v->duration / 60,
             v->duration % 60, v->views, v->author[0] ? v->author : "unknown");
    text_at(meta, 12, 120, 0.42f, COL_MUTED);

    char title[128];
    truncate_utf8(v->title, 70, title, sizeof(title));
    C2D_Text t;
    C2D_TextFontParse(&t, NULL, g_buf, title);
    C2D_DrawText(&t, C2D_WithColor | C2D_WordWrap, 12, 45, 0.5f, 0.6f, 0.6f, COL_TEXT, 296.0f);

    rect(12, 212, 296, 22, COL_BUTTON);
    text_center("A  Play", 160, 216, 0.45f, COL_WHITE);
}

static void draw_channel_details(const UiState *s) {
    rect(0, 0, 320, HEADER_H, COL_BRAND);
    text_at("Channel", 10, 6, 0.6f, COL_WHITE);

    const Channel *c = &s->channels[s->selected];

    rect(12, 40, 296, 110, COL_BRAND);
    Thumb *av = &s->avatars[s->selected];
    if (av->state == THUMB_OK) {
        float w = (float)av->sub.width;
        float h = (float)av->sub.height;
        float sx = 100.0f / w;
        float sy = 100.0f / h;
        float sc = (sx < sy) ? sx : sy;
        C2D_Image img = { &av->tex, &av->sub };
        C2D_DrawImageAt(img, 160.0f - w * sc / 2.0f, 40.0f + (110.0f - h * sc) / 2.0f, 0.5f, NULL, sc, sc);
    } else {
        char letter[2] = { initial_of(c->name), '\0' };
        text_center(letter, 160, 62, 2.2f, COL_WHITE);
    }

    char name[96];
    snprintf(name, sizeof(name), "@%s", c->name);
    text_center(name, 160, 160, 0.5f, COL_MUTED);

    char title[128];
    truncate_utf8(c->title, 60, title, sizeof(title));
    C2D_Text t;
    C2D_TextFontParse(&t, NULL, g_buf, title);
    C2D_DrawText(&t, C2D_WithColor | C2D_WordWrap, 12, 178, 0.5f, 0.5f, 0.5f, COL_TEXT, 296.0f);

    rect(12, 212, 296, 22, COL_BUTTON);
    text_center("A  Open channel", 160, 216, 0.45f, COL_WHITE);
}

static void draw_bottom(const UiState *s) {
    if (s->count == 0) {
        rect(0, 0, 320, HEADER_H, COL_BRAND);
        text_at("Details", 10, 6, 0.6f, COL_WHITE);
        rect(12, 40, 296, 110, COL_THUMB);
        text_center("Nothing selected", 160, 80, 0.6f, COL_WHITE);
        return;
    }

    if (s->kind == LIST_CHANNELS) {
        draw_channel_details(s);
    } else {
        draw_video_details(s);
    }
}

/* ---- Fotograma completo ---- */

void ui_draw(const UiState *s) {
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
    C2D_TextBufClear(g_buf);

    C2D_TargetClear(g_top, COL_BG);
    C2D_SceneBegin(g_top);
    draw_top(s);

    C2D_TargetClear(g_bottom, COL_BG);
    C2D_SceneBegin(g_bottom);
    draw_bottom(s);

    C3D_FrameEnd(0);
}
