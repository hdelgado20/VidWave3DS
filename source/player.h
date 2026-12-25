#ifndef PLAYER_H
#define PLAYER_H
#include <stddef.h>

/* Descarga y reproduce un MP4. Usa las pantallas: llamar con la interfaz cerrada.
   Devuelve 1 si se pide el siguiente video, 0 si fue bien; si no, deja el motivo en err. */
int player_play(const char *url, char *err, size_t errSize);
#endif
