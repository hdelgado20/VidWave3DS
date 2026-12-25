#ifndef NET_H
#define NET_H

#include <stddef.h>

/* Códigos propios de error (negativos) para casos que no son de libctru */
#define NET_ERR_REDIRECTS (-100)
#define NET_ERR_MEMORY    (-101)

int  net_init(void);
void net_exit(void);

/* Descarga una URL con GET y sigue hasta 3 redirecciones.
   Devuelve:
     0    -> correcto; *out contiene el cuerpo terminado en '\0' (liberar con free)
     > 0  -> código HTTP de error (por ejemplo 404)
     < 0  -> error de libctru o uno de los NET_ERR_* */
int net_fetch(const char *url, char **out, size_t *outLen);

#endif
