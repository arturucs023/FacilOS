/* nsfetch.h: fetch HTTP/HTTPS para NetSurf (Hito 2).
 * Sobre u_http/u_tcp + BearSSL. Sin red propia nueva.
 * Cuerpo devuelto en estatico interno: valido hasta la proxima
 * llamada (no liberar). Sin hilos: un fetch cada vez. */
#ifndef NSFETCH_H
#define NSFETCH_H

#define NSFETCH_OK 0
#define NSFETCH_E_RED 1     /* sin red/TCP/TLS/timeout */
#define NSFETCH_E_URL 2     /* URL invalida o esquema no soportado */
#define NSFETCH_E_DNS 3
#define NSFETCH_E_REDIR 4   /* demasiadas redirecciones (max 3) */
#define NSFETCH_E_CUERPO 5  /* cuerpo > tope (ya casi no se usa: se trunca) */
#define NSFETCH_E_HTTP 6    /* respuesta no-2xx (codigo en *pcodigo) */
#define NSFETCH_E_TIPO 7    /* Content-Type no es HTML (usar fetch buffered) */

typedef struct {
    const char *cuerpo;     /* cuerpo HTTP (NUL tras tam) */
    int tam;                /* bytes de cuerpo */
    int codigo;             /* 100..599 (0 si no hubo respuesta) */
    unsigned suite;         /* suite TLS (0 si http o sin handshake) */
    int detalle;            /* codigo BearSSL/u_http en fallos */
} nsfetch_res_t;

int nsfetch_get(const char *url, nsfetch_res_t *r);

/* GET con galletas (v2.8): manda Cookie del tarro (por host) y guarda
   los Set-Cookie de cada respuesta (incluidas redirecciones).
   Mismos codigos que nsfetch_get. */
int nsfetch_get_ck(const char *url, nsfetch_res_t *r);

/* v2.4.3-browser: igual que nsfetch_get_ck con espera maxima en ms
   (0 = 10 s http / 30 s https). Para imagenes: 12000 ms. */
int nsfetch_get_ck_to(const char *url, nsfetch_res_t *r,
                      unsigned espera);

/* POST con galletas (v2.8): igual, una sola peticion sin seguir
   redirecciones. extra son cabeceras "N: v\r\n" (p. ej.
   Content-Type) que viajan tras la Cookie. Mismos codigos que
   nsfetch_get. */
int nsfetch_post_ck(const char *url, const unsigned char *post,
                    int npost, const char *extra, nsfetch_res_t *r);

/* Trae http/https en el buffer del llamador (una peticion, sin
   redirecciones: como u_http_trae_x). Mismos codigos que
   u_http_trae_x. suite/detalle solo en https (pueden ser 0). */
int nsfetch_trae_x(const char *url, const char *metodo, const char *extra,
                   const unsigned char *post, int npost, u_http_res_t *r,
                   unsigned char *cuerpo, int cap, unsigned espera,
                   unsigned *psuite, int *pdetalle);

/* v2.5: GET en streaming con galletas y redirecciones (max 3). El
   cuerpo se entrega por trozos a cb (sin acumular: paginas de
   cualquier tamano). cb devuelve 0 ok; !=0 aborta (E_RED).
   Devuelve NSFETCH_OK solo con respuesta 2xx ya entregada;
   E_HTTP si no-2xx (codigo en *pcodigo), E_TIPO si el Content-Type
   no anuncia HTML, E_REDIR tras >3 saltos. pcodigo/pdetalle pueden
   ser 0. final/capfinal (opcionales): URL tras las redirecciones
   (para resolver relativas; durante el cuerpo vale la pedida). */
typedef int (*nsfetch_rx_cb)(const unsigned char *d, int n, void *pw);
int nsfetch_get_stream(const char *url, nsfetch_rx_cb cb, void *pw,
                       int *pcodigo, int *pdetalle,
                       char *final, int capfinal);

/* v2.5: GET buffered en bufer dinamico (imagenes reales >512K):
   sigue redirecciones y galletas como nsfetch_get_ck pero acumula el
   cuerpo en un bufer u_malloc'd de hasta maxcuerpo bytes (crece por
   duplicado). En NSFETCH_OK, r->cuerpo apunta a ese bufer y el
   llamador lo libera con u_free; en error se libera aqui y
   r->cuerpo=0. E_CUERPO si el cuerpo supera maxcuerpo. un solo uso
   en cada llamada (sin anidamiento entre si). */
int nsfetch_get_ck_dyn(const char *url, nsfetch_res_t *r, int maxcuerpo,
                       unsigned espera);
/* v2.5: como nsfetch_get_ck_dyn pero con arena opcional del llamador
   para el bufer codificado (reserva hecha al arrancar, cuando el heap
   esta vacio: no depende de un hueco grande tras horas de sesion).
   Uso secuencial: un fetch cada vez y se consume antes del siguiente.
   En OK, r->cuerpo esta en la arena (NO liberar con u_free; la arena
   se reutiliza en el siguiente fetch) o en heap (liberar con u_free);
   se distingue comparando el puntero con la arena pasada. */
int nsfetch_get_ck_dyn2(const char *url, nsfetch_res_t *r, int maxcuerpo,
                        unsigned espera, unsigned char *arena,
                        int caparena);

#endif
