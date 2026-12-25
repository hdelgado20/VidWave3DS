/* En la 3DS no hay memoria de programa separada. */
#pragma once
#include <string.h>
#define PROGMEM
#define memcpy_P memcpy
#define pgm_read_byte(p)  (*(const unsigned char *)(p))
#define pgm_read_word(p)  (*(const unsigned short *)(p))
#define pgm_read_dword(p) (*(const unsigned int *)(p))
