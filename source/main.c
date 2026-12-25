#include <3ds.h>
#include <3ds/applets/swkbd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "feed.h"
#include "net.h"
#include "player.h"
#include "thumb.h"
#include "ui.h"

#define MAX_VIDEOS   100
#define MAX_CHANNELS 50
#define PAGE_SIZE    25
#define FEED_BASE    "http://gdata.vidwave.me/feeds/api/"

/* Listas estándar de la API, una por pestaña */
static const char *FEED_NAMES[UI_TABS] = { "recently_featured", "most_viewed", "most_discussed", "top_favorites" };

/* De dónde viene la lista que se muestra */
typedef enum {
    SRC_FEED,            /* una pestaña de listas estándar */
    SRC_VIDEO_SEARCH,    /* búsqueda de videos */
    SRC_CHANNEL_SEARCH,  /* búsqueda de canales */
    SRC_CHANNEL          /* videos de un canal */
} Source;

static Video videos[MAX_VIDEOS];
static Channel channels[MAX_CHANNELS];
static Thumb thumbs[MAX_VIDEOS];
static Thumb avatars[MAX_CHANNELS];
static int videoCount = 0;
static int channelCount = 0;

static UiState state;
static Source src = SRC_FEED;
static int feedTab = 0;

static char baseUrl[320] = "";          /* URL de la lista actual, sin paginación */
static char channelSearchUrl[320] = ""; /* para volver de un canal a los resultados */
static char label[64] = "";
static char status[96] = "";
static char notice[96] = "";

/* Estado guardado al entrar en un canal, para volver a la lista de canales */
static int savedChannelSelected = 0;
static int savedChannelScroll = 0;
static int savedChannelHasMore = 0;

/* ---- Utilidades ---- */

/* Codifica un texto para usarlo dentro de una URL (espacios, acentos y símbolos como %XX). */
static void url_encode(const char *text, char *dst, size_t size) {
    size_t o = 0;
    for (const unsigned char *p = (const unsigned char *)text; *p != '\0'; p++) {
        int safe = (*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') ||
                   (*p >= '0' && *p <= '9') || *p == '-' || *p == '_' || *p == '.' || *p == '~';
        if (safe) {
            if (o + 1 >= size) break;
            dst[o++] = (char)*p;
        } else {
            if (o + 3 >= size) break;
            snprintf(dst + o, size - o, "%%%02X", *p);
            o += 3;
        }
    }
    dst[o] = '\0';
}

static int current_count(void) {
    return state.kind == LIST_CHANNELS ? channelCount : videoCount;
}

static void redraw(void) {
    state.count = current_count();
    state.videos = videos;
    state.channels = channels;
    state.thumbs = thumbs;
    state.avatars = avatars;
    state.tab = (src == SRC_FEED) ? feedTab : -1;
    state.label = label;
    state.status = status;
    state.notice = notice;
    ui_draw(&state);
}

static void reset_thumbs(void) {
    for (int i = 0; i < MAX_VIDEOS; i++) thumb_free(&thumbs[i]);
}

static void reset_avatars(void) {
    for (int i = 0; i < MAX_CHANNELS; i++) thumb_free(&avatars[i]);
}

/* Solo se mantienen las miniaturas de las filas visibles; el resto se libera. */
static void ensure_thumbs(void) {
    if (state.kind != LIST_VIDEOS) return;

    for (int i = 0; i < videoCount; i++) {
        int visible = (i >= state.scrollTop && i < state.scrollTop + UI_ROWS);
        if (!visible && thumbs[i].state == THUMB_OK) thumb_free(&thumbs[i]);
    }
    for (int i = state.scrollTop; i < state.scrollTop + UI_ROWS && i < videoCount; i++) {
        if (thumbs[i].state == THUMB_NONE) thumb_load(&thumbs[i], videos[i].thumb);
    }
}

/* Avatares de los canales visibles (o el seleccionado, que siempre está visible). */
static void ensure_avatars(void) {
    if (state.kind != LIST_CHANNELS) return;

    for (int i = 0; i < channelCount; i++) {
        int visible = (i >= state.scrollTop && i < state.scrollTop + UI_ROWS);
        if (!visible && avatars[i].state == THUMB_OK) thumb_free(&avatars[i]);
    }
    for (int i = state.scrollTop; i < state.scrollTop + UI_ROWS && i < channelCount; i++) {
        if (avatars[i].state == THUMB_NONE) {
            char enc[192], url[320];
            url_encode(channels[i].name, enc, sizeof(enc));
            snprintf(url, sizeof(url), "http://gdata.vidwave.me/avatar/%s.jpg", enc);
            thumb_load(&avatars[i], url);
        }
    }
}

static void ensure_visible(void) {
    ensure_thumbs();
    ensure_avatars();
}

static void clamp_selection(void) {
    int n = current_count();
    if (n == 0) {
        state.selected = 0;
        state.scrollTop = 0;
        return;
    }
    if (state.selected < 0) state.selected = 0;
    if (state.selected >= n) state.selected = n - 1;

    if (state.selected < state.scrollTop) state.scrollTop = state.selected;
    if (state.selected >= state.scrollTop + UI_ROWS) state.scrollTop = state.selected - UI_ROWS + 1;
}

/* ---- Carga de listas ---- */

/* Descarga una página de baseUrl. append = 0 empieza de nuevo; append = 1 añade la siguiente. */
static bool fetch_page(int append) {
    int start = append ? current_count() + 1 : 1;
    const char *sep = strchr(baseUrl, '?') ? "&" : "?";

    char url[480];
    snprintf(url, sizeof(url), "%s%sstart-index=%d&max-results=%d", baseUrl, sep, start, PAGE_SIZE);

    char *xml = NULL;
    size_t len = 0;
    int rc = net_fetch(url, &xml, &len);
    if (rc != 0) {
        snprintf(status, sizeof(status), "Network error (code %d)", rc);
        snprintf(notice, sizeof(notice), "Network error (code %d)", rc);
        return false;
    }

    int entries = feed_count_entries(xml);

    if (!append) {
        if (state.kind == LIST_CHANNELS) {
            reset_avatars();
            channelCount = 0;
        } else {
            reset_thumbs();
            videoCount = 0;
        }
    }

    int before = current_count();
    int maxItems;
    if (state.kind == LIST_CHANNELS) {
        channelCount = feed_parse_channels(xml, channels, channelCount, MAX_CHANNELS);
        maxItems = MAX_CHANNELS;
    } else {
        videoCount = feed_parse(xml, videos, videoCount, MAX_VIDEOS);
        maxItems = MAX_VIDEOS;
    }
    free(xml);

    /* hay más páginas solo si esta vino llena, aportó elementos nuevos y no llegamos al límite */
    state.hasMore = (entries >= PAGE_SIZE) && (current_count() > before) && (current_count() < maxItems);
    return true;
}

/* Abre una lista nueva (búsqueda, pestaña, canal). */
static void open_list(Source newSrc, const char *url, const char *newLabel, ListKind kind) {
    src = newSrc;
    state.kind = kind;
    snprintf(baseUrl, sizeof(baseUrl), "%s", url);
    if (newSrc == SRC_CHANNEL_SEARCH) snprintf(channelSearchUrl, sizeof(channelSearchUrl), "%s", url);
    snprintf(label, sizeof(label), "%s", newLabel);

    state.selected = 0;
    state.scrollTop = 0;
    state.hasMore = 0;
    state.loading = 1;
    snprintf(status, sizeof(status), "Loading...");
    notice[0] = '\0';
    redraw();

    bool ok = fetch_page(0);
    state.loading = 0;

    if (!ok) {
        /* la lista anterior ya no corresponde a lo que se pidió */
        if (kind == LIST_CHANNELS) channelCount = 0;
        else { reset_thumbs(); videoCount = 0; }
    } else if (current_count() == 0) {
        snprintf(status, sizeof(status), "No results");
    } else {
        status[0] = '\0';
    }

    clamp_selection();
    ensure_visible();
    redraw();
}

static void load_feed_tab(int tab) {
    char url[256];
    feedTab = tab;
    snprintf(url, sizeof(url), FEED_BASE "standardfeeds/%s%s", FEED_NAMES[tab], tab ? "?time=this_week" : "");
    open_list(SRC_FEED, url, "", LIST_VIDEOS);
}

/* Muestra el teclado completo (letras, acentos, símbolos y móvil).
   Devuelve true si el usuario confirma un texto no vacío. */
static bool ask_text(const char *hint, char *out, size_t size) {
    SwkbdState kb;
    swkbdInit(&kb, SWKBD_TYPE_NORMAL, 2, (int)size - 1);
    swkbdSetHintText(&kb, hint);
    swkbdSetButton(&kb, SWKBD_BUTTON_LEFT, "Cancel", false);
    swkbdSetButton(&kb, SWKBD_BUTTON_RIGHT, "Search", true);

    out[0] = '\0';
    SwkbdButton button = swkbdInputText(&kb, out, size);
    return button == SWKBD_BUTTON_RIGHT && out[0] != '\0';
}

static void search_videos(void) {
    char text[64], enc[192], url[320], lbl[80];
    if (!ask_text("Search videos", text, sizeof(text))) return;

    url_encode(text, enc, sizeof(enc));
    snprintf(url, sizeof(url), FEED_BASE "videos?q=%s&orderby=relevance", enc);
    snprintf(lbl, sizeof(lbl), "Search: %s", text);
    open_list(SRC_VIDEO_SEARCH, url, lbl, LIST_VIDEOS);
}

static void search_channels(void) {
    char text[64], enc[192], url[320], lbl[80];
    if (!ask_text("Search channels", text, sizeof(text))) return;

    url_encode(text, enc, sizeof(enc));
    snprintf(url, sizeof(url), FEED_BASE "channels?q=%s", enc);
    snprintf(lbl, sizeof(lbl), "Channels: %s", text);
    open_list(SRC_CHANNEL_SEARCH, url, lbl, LIST_CHANNELS);
}

static void open_channel(void) {
    if (state.kind != LIST_CHANNELS || channelCount == 0) return;

    savedChannelSelected = state.selected;
    savedChannelScroll = state.scrollTop;
    savedChannelHasMore = state.hasMore;

    const Channel *c = &channels[state.selected];
    char enc[192], url[320], lbl[80];
    url_encode(c->name, enc, sizeof(enc));
    snprintf(url, sizeof(url), FEED_BASE "users/%s/uploads", enc);
    snprintf(lbl, sizeof(lbl), "Channel: %s", c->name);
    open_list(SRC_CHANNEL, url, lbl, LIST_VIDEOS);
}

/* B: en un canal vuelve a la lista de canales; en otras listas vuelve a la pestaña de feed. */
static void go_back(void) {
    if (src == SRC_CHANNEL) {
        src = SRC_CHANNEL_SEARCH;
        state.kind = LIST_CHANNELS;
        snprintf(baseUrl, sizeof(baseUrl), "%s", channelSearchUrl);
        snprintf(label, sizeof(label), "Channels");
        state.selected = savedChannelSelected;
        state.scrollTop = savedChannelScroll;
        state.hasMore = savedChannelHasMore;
        notice[0] = '\0';
        status[0] = '\0';
        clamp_selection();
        ensure_visible();
        redraw();
        return;
    }
    load_feed_tab(feedTab);
}

/* A: en un canal abre sus videos; en videos todavía no hay reproducción. */
static void activate(void) {
    notice[0] = '\0';
    if (state.kind == LIST_CHANNELS) {
        open_channel();
        return;
    }
    if (current_count() > 0) {
        reset_thumbs();
        reset_avatars();
        ui_exit();
        while (player_play(videos[state.selected].mp4url, notice, sizeof(notice)) == 1) {
            if (state.selected + 1 >= videoCount && state.hasMore) fetch_page(1);
            if (state.selected + 1 >= videoCount) break;
            state.selected++;
        }
        if (!ui_init()) exit(1);
        ensure_visible();
        ensure_thumbs();
    }
}

/* Carga la siguiente página cuando la selección se acerca al final de la lista. */
static void move_selection(int delta) {
    int n = current_count();
    if (n == 0) return;

    state.selected += delta;
    clamp_selection();
    notice[0] = '\0';

    if (state.hasMore && !state.loading && state.selected >= n - 5) {
        state.loading = 1;
        snprintf(notice, sizeof(notice), "Loading more...");
        redraw();

        bool ok = fetch_page(1);
        state.loading = 0;
        if (!ok) state.hasMore = 0;
        if (ok) notice[0] = '\0';
    }

    ensure_visible();
}

int main(void) {
    osSetSpeedupEnable(true);
    if (!ui_init()) return 1;
    net_init();

    state.videos = videos;
    state.channels = channels;
    state.thumbs = thumbs;
    state.avatars = avatars;
    state.label = label;
    state.status = status;
    state.notice = notice;
    state.kind = LIST_VIDEOS;

    load_feed_tab(0);

    while (aptMainLoop()) {
        hidScanInput();
        u32 down = hidKeysDown();

        if (down & KEY_START) break;

        if (down & KEY_DDOWN) move_selection(1);
        if (down & KEY_DUP)   move_selection(-1);

        if (down & KEY_R) load_feed_tab((feedTab + 1) % UI_TABS);
        if (down & KEY_L) load_feed_tab((feedTab + UI_TABS - 1) % UI_TABS);

        if (down & KEY_X) search_videos();
        if (down & KEY_Y) search_channels();

        if (down & KEY_A) activate();
        if (down & KEY_B) go_back();

        redraw();
    }

    reset_thumbs();   /* las texturas deben liberarse antes de cerrar citro2d */
    reset_avatars();
    net_exit();
    ui_exit();
    return 0;
}
