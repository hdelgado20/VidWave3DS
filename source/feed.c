#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "feed.h"

/* Entidades XML y HTML más habituales. */
static const struct { const char *name; char ch; } entities[] = {
    {"&amp;", '&'}, {"&lt;", '<'}, {"&gt;", '>'}, {"&quot;", '"'}, {"&apos;", '\''},
    {"&#039;", '\''}, {"&#39;", '\''}, {"&nbsp;", ' '}, {"&ndash;", '-'},
    {"&aacute;", 'a'}, {"&eacute;", 'e'}, {"&iacute;", 'i'}, {"&oacute;", 'o'},
    {"&uacute;", 'u'}, {"&ntilde;", 'n'},
    {"&Aacute;", 'A'}, {"&Eacute;", 'E'}, {"&Iacute;", 'I'}, {"&Oacute;", 'O'},
    {"&Uacute;", 'U'}, {"&Ntilde;", 'N'}
};

/* Copia texto XML decodificando entidades. Conserva los acentos (UTF-8),
   que citro2d sabe dibujar con la fuente del sistema. */
static void clean_text(const char *src, size_t n, char *dst, size_t dstSize) {
    size_t o = 0;
    size_t i = 0;

    while (i < n && o + 1 < dstSize) {
        unsigned char c = (unsigned char)src[i];

        if (c == '&') {
            int matched = 0;
            for (size_t e = 0; e < sizeof(entities) / sizeof(entities[0]) && !matched; e++) {
                size_t el = strlen(entities[e].name);
                if (strncmp(src + i, entities[e].name, el) == 0) {
                    dst[o++] = entities[e].ch;
                    i += el;
                    matched = 1;
                }
            }
            if (matched) continue;

            /* entidad desconocida: se sustituye por '?' */
            size_t k = i + 1;
            while (k < n && k - i <= 10 && src[k] != ';') k++;
            if (k < n && src[k] == ';' && k - i <= 10) {
                dst[o++] = '?';
                i = k + 1;
                continue;
            }
        }

        if (c >= 0xC0) {                    /* secuencia UTF-8 completa: se conserva */
            size_t seq = 1;
            while (i + seq < n && ((unsigned char)src[i + seq] & 0xC0) == 0x80) seq++;
            if (o + seq + 1 < dstSize) {
                memcpy(dst + o, src + i, seq);
                o += seq;
            }
            i += seq;
            continue;
        }

        if (c >= 0x80) {                    /* byte suelto de continuación */
            i++;
            continue;
        }

        if (c >= 0x20) dst[o++] = (char)c;  /* ASCII imprimible */
        i++;
    }

    dst[o] = '\0';
}

/* Texto entre <open ...> y <close>, dentro de un bloque terminado en '\0'. */
static int tag_text(const char *block, const char *open, const char *close, char *dst, size_t size) {
    const char *p = strstr(block, open);
    if (p == NULL) return 0;

    const char *gt = strchr(p, '>');
    if (gt == NULL) return 0;
    if (gt > p && *(gt - 1) == '/') return 0;      /* etiqueta vacía <x/> */

    gt++;
    const char *end = strstr(gt, close);
    if (end == NULL) return 0;

    clean_text(gt, (size_t)(end - gt), dst, size);
    return 1;
}

/* Copia la etiqueta que empieza en p (hasta su '>') para leer sus atributos. */
static void tag_copy(const char *p, char *tag, size_t size) {
    const char *gt = strchr(p, '>');
    size_t tl = (gt != NULL) ? (size_t)(gt - p) + 1 : strlen(p);
    if (tl >= size) tl = size - 1;
    memcpy(tag, p, tl);
    tag[tl] = '\0';
}

/* Valor de un atributo: attr="valor" dentro de una etiqueta copiada. */
static int attr_value(const char *tag, const char *attr, char *dst, size_t size) {
    for (int k = 0; k < 2; k++) {
        char quote = (k == 0) ? '"' : '\'';
        char key[32];
        snprintf(key, sizeof(key), " %s=%c", attr, quote);

        const char *p = strstr(tag, key);
        if (p == NULL) continue;
        p += strlen(key);

        const char *q = strchr(p, quote);
        if (q == NULL) return 0;

        clean_text(p, (size_t)(q - p), dst, size);
        return 1;
    }
    return 0;
}

/* Busca el <media:content> de tipo video/mp4; si no hay, el primero con URL. */
static int find_mp4_url(const char *block, char *dst, size_t size) {
    const char *p = block;
    int haveAny = 0;
    dst[0] = '\0';

    while ((p = strstr(p, "<media:content")) != NULL) {
        char tag[512];
        char type[32] = "";
        char url[384] = "";

        tag_copy(p, tag, sizeof(tag));
        attr_value(tag, "type", type, sizeof(type));
        attr_value(tag, "url", url, sizeof(url));

        if (url[0] != '\0') {
            if (strcmp(type, "video/mp4") == 0) {
                snprintf(dst, size, "%s", url);
                return 1;
            }
            if (!haveAny) {
                snprintf(dst, size, "%s", url);
                haveAny = 1;
            }
        }

        p += strlen("<media:content");
    }

    return haveAny;
}

int feed_parse(const char *xml, Video *out, int start, int max) {
    static const char entryEnd[] = "</entry>";
    int count = start;
    const char *p = xml;

    while (count < max && (p = strstr(p, "<entry")) != NULL) {
        const char *end = strstr(p, entryEnd);
        if (end == NULL) break;
        end += sizeof(entryEnd) - 1;

        size_t len = (size_t)(end - p);
        char *block = malloc(len + 1);
        if (block == NULL) break;
        memcpy(block, p, len);
        block[len] = '\0';
        p = end;

        Video v;
        memset(&v, 0, sizeof(v));

        /* ID: <yt:videoid>, o si no existe, el final de <id>tag:youtube.com,2008:video:ID</id> */
        if (!tag_text(block, "<yt:videoid", "</yt:videoid>", v.id, sizeof(v.id))) {
            char raw[160];
            if (tag_text(block, "<id>", "</id>", raw, sizeof(raw))) {
                const char *colon = strrchr(raw, ':');
                snprintf(v.id, sizeof(v.id), "%.15s", colon ? colon + 1 : raw);
            }
        }

        /* Título: <media:title>, o <title> si no hay */
        if (!tag_text(block, "<media:title", "</media:title>", v.title, sizeof(v.title))) {
            tag_text(block, "<title", "</title>", v.title, sizeof(v.title));
        }

        /* Autor: <author><name>...</name></author> */
        const char *auth = strstr(block, "<author");
        if (auth != NULL) {
            tag_text(auth, "<name>", "</name>", v.author, sizeof(v.author));
        }

        /* Duración: <yt:duration seconds="67"/> */
        const char *dur = strstr(block, "<yt:duration");
        if (dur != NULL) {
            char tag[512];
            char secs[16] = "";
            tag_copy(dur, tag, sizeof(tag));
            attr_value(tag, "seconds", secs, sizeof(secs));
            v.duration = atoi(secs);
        }

        /* Visitas: <yt:statistics favoriteCount="3" viewCount="32"/> */
        const char *stats = strstr(block, "<yt:statistics");
        if (stats != NULL) {
            char tag[512];
            char views[16] = "";
            tag_copy(stats, tag, sizeof(tag));
            attr_value(tag, "viewCount", views, sizeof(views));
            v.views = atoi(views);
        }

        /* Miniatura: primer <media:thumbnail url="..."/> (la de 120x90) */
        const char *th = strstr(block, "<media:thumbnail");
        if (th != NULL) {
            char tag[512];
            tag_copy(th, tag, sizeof(tag));
            attr_value(tag, "url", v.thumb, sizeof(v.thumb));
        }

        find_mp4_url(block, v.mp4url, sizeof(v.mp4url));

        free(block);

        if (v.id[0] == '\0' || v.title[0] == '\0') continue;

        int dup = 0;
        for (int i = 0; i < count; i++) {
            if (strcmp(out[i].id, v.id) == 0) { dup = 1; break; }
        }
        if (!dup) out[count++] = v;
    }

    return count;
}

int feed_count_entries(const char *xml) {
    int n = 0;
    const char *p = xml;
    while ((p = strstr(p, "<entry")) != NULL) {
        n++;
        p += 6;
    }
    return n;
}

int feed_parse_channels(const char *xml, Channel *out, int start, int max) {
    static const char entryEnd[] = "</entry>";
    int count = start;
    const char *p = xml;

    while (count < max && (p = strstr(p, "<entry")) != NULL) {
        const char *end = strstr(p, entryEnd);
        if (end == NULL) break;
        end += sizeof(entryEnd) - 1;

        size_t len = (size_t)(end - p);
        char *block = malloc(len + 1);
        if (block == NULL) break;
        memcpy(block, p, len);
        block[len] = '\0';
        p = end;

        Channel c;
        memset(&c, 0, sizeof(c));

        /* nombre de usuario: <yt:username>, o el autor si no existe */
        if (!tag_text(block, "<yt:username", "</yt:username>", c.name, sizeof(c.name))) {
            const char *auth = strstr(block, "<author");
            if (auth != NULL) tag_text(auth, "<name>", "</name>", c.name, sizeof(c.name));
        }

        /* nombre visible: <title> de la entrada */
        if (!tag_text(block, "<title", "</title>", c.title, sizeof(c.title))) {
            snprintf(c.title, sizeof(c.title), "%s", c.name);
        }

        free(block);

        if (c.name[0] == '\0') continue;

        int dup = 0;
        for (int i = 0; i < count; i++) {
            if (strcmp(out[i].name, c.name) == 0) { dup = 1; break; }
        }
        if (!dup) out[count++] = c;
    }

    return count;
}
