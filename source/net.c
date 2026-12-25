#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "net.h"

#define MAX_REDIRECTS 3
#define MAX_BODY      (512 * 1024)
#define CHUNK         (16 * 1024)

int net_init(void) {
    return (int)httpcInit(0);
}

void net_exit(void) {
    httpcExit();
}

/* Convierte una redirección en una URL completa.
   Si Location es relativa ("/videos"), usa el mismo origen que la URL actual. */
static void resolve_location(const char *base, const char *loc, char *dst, size_t size) {
    if (strncmp(loc, "http", 4) == 0) {
        snprintf(dst, size, "%s", loc);
        return;
    }
    const char *scheme = strstr(base, "://");
    const char *slash = scheme ? strchr(scheme + 3, '/') : NULL;
    int originLen = slash ? (int)(slash - base) : (int)strlen(base);
    snprintf(dst, size, "%.*s%s", originLen, base, loc);
}

int net_fetch(const char *url, char **out, size_t *outLen) {
    char current[512];
    snprintf(current, sizeof(current), "%s", url);

    for (int hop = 0; hop <= MAX_REDIRECTS; hop++) {
        httpcContext ctx;
        Result res = httpcOpenContext(&ctx, HTTPC_METHOD_GET, current, 1);
        if (R_FAILED(res)) return (int)res;

        /* La API de VidWave admite HTTP plano, pensado para dispositivos antiguos. */
        httpcAddRequestHeaderField(&ctx, "User-Agent", "VidWave3DS/0.1");

        res = httpcBeginRequest(&ctx);
        if (R_FAILED(res)) {
            httpcCloseContext(&ctx);
            return (int)res;
        }

        u32 status = 0;
        httpcGetResponseStatusCode(&ctx, &status);

        if (status >= 301 && status <= 308) {
            char location[512] = {0};
            httpcGetResponseHeader(&ctx, "Location", location, sizeof(location));
            httpcCloseContext(&ctx);
            if (location[0] == '\0') return (int)status;

            char next[512];
            resolve_location(current, location, next, sizeof(next));
            snprintf(current, sizeof(current), "%s", next);
            continue;
        }

        if (status != 200) {
            httpcCloseContext(&ctx);
            return (int)status;
        }

        size_t cap = CHUNK * 4;
        size_t len = 0;
        char *buf = malloc(cap);
        if (buf == NULL) {
            httpcCloseContext(&ctx);
            return NET_ERR_MEMORY;
        }

        s32 dres = 0;
        do {
            if (cap - len < CHUNK) {
                if (cap >= MAX_BODY) break;          /* página demasiado grande: se queda lo leído */
                size_t newCap = cap * 2;
                char *nb = realloc(buf, newCap);
                if (nb == NULL) break;
                buf = nb;
                cap = newCap;
            }
            u32 got = 0;
            dres = httpcDownloadData(&ctx, (u8 *)buf + len, (u32)(cap - len - 1), &got);
            len += got;
        } while (dres == (s32)HTTPC_RESULTCODE_DOWNLOADPENDING);

        httpcCloseContext(&ctx);

        if (dres != (s32)HTTPC_RESULTCODE_DOWNLOADPENDING && R_FAILED(dres)) {
            free(buf);
            return (int)dres;
        }

        buf[len] = '\0';
        *out = buf;
        *outLen = len;
        return 0;
    }

    return NET_ERR_REDIRECTS;
}
