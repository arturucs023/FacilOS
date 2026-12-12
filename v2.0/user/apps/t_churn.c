void __main(void) {
}

#include "ulib.h"
#include "nsfetch.h"

/* t_churn (v2.5): estres de churn TCP (muchas conexiones cortas
   seguidas + descargas de foto) contra el stub local. Busca el
   punto en que la red del kernel deja de abrir conexiones
   (cascade TORRE/TCP observada en la bateria de netsurf tras
   /img-real). Solo diagnostico: imprime progreso y primer fallo. */

static void num(int v) {
    u_print_num(v);
}

static int fase_pagina(const char *etiqueta, int n) {
    nsfetch_res_t r;
    int i, fallos = 0;
    u_print(etiqueta);
    u_print("...\n");
    for (i = 1; i <= n; i++) {
        int e = nsfetch_get("http://10.0.2.2:18080/pagina", &r);
        if (e != NSFETCH_OK || r.codigo != 200) {
            if (fallos == 0) {
                u_print("CHURNFAIL pagina i=");
                num(i);
                u_print(" e=");
                num(e);
                u_print(" cod=");
                num(r.codigo);
                u_print(" det=");
                num(r.detalle);
                u_print("\n");
            }
            fallos++;
        } else if ((i % 20) == 0) {
            u_print("churn pagina ok ");
            num(i);
            u_print("\n");
        }
    }
    u_print("churn pagina fin fallos=");
    num(fallos);
    u_print("\n");
    return fallos;
}

static void sonda(const char *tag, int n) {
    void *p = u_malloc(n);
    u_print(tag);
    u_print(" n=");
    num(n);
    u_print(" p=");
    if (p) u_print("OK"); else u_print("FALLO");
    u_print("\n");
    if (p) u_free(p);
}

static void sonda_abrir(int i) {
    int id = u_tcp_abrir(0x0202000Au, 18080, 0);
    u_print("abrir i=");
    num(i);
    u_print(" id=");
    num(id);
    if (id > 0) {
        int rc = u_tcp_cerrar(id);
        u_print(" cerrar=");
        num(rc);
    } else {
        int id2 = u_tcp_abrir(0x0202000Au, 18080, 0);
        u_print(" reid=");
        num(id2);
        if (id2 > 0) {
            int rc = u_tcp_cerrar(id2);
            u_print(" recerrar=");
            num(rc);
        }
    }
    u_print("\n");
}

static int fase_foto(int n) {
    nsfetch_res_t r;
    int i, fallos = 0;
    u_print("t_churn: fotos...\n");
    sonda("sonda", 568361);
    sonda("sonda", 300000);
    sonda("sonda", 100000);
    for (i = 1; i <= n; i++) {
        int e;
        sonda_abrir(i);
        e = nsfetch_get_ck_dyn("http://10.0.2.2:18080/foto-grande.jpg",
                                   &r, 2097152, 12000u);
        if (e != NSFETCH_OK || !r.cuerpo) {
            if (fallos == 0) {
                u_print("CHURNFAIL foto i=");
                num(i);
                u_print(" e=");
                num(e);
                u_print(" cod=");
                num(r.codigo);
                u_print(" det=");
                num(r.detalle);
                u_print("\n");
            }
            fallos++;
        } else {
            u_print("churn foto ok ");
            num(i);
            u_print(" tam=");
            num(r.tam);
            u_print("\n");
            u_free((void *)r.cuerpo);
        }
    }
    u_print("churn foto fin fallos=");
    num(fallos);
    u_print("\n");
    return fallos;
}

int main(void) {
    int f, ff;
    u_print("t_churn: arranque\n");
    sonda("sonda-ini", 568361);
    f = fase_pagina("t_churn: pagina x120", 120);
    ff = fase_foto(12);
    if (ff) {
        u_print("t_churn: aviso fotos con fallos=");
        num(ff);
        u_print(" (transitorio de churn; debe recuperarse)\n");
    }
    f += fase_pagina("t_churn: pagina x60 (recupera?)", 60);
    if (f) {
        u_print("t_churn: FALLO total=");
        num(f);
        u_print("\n");
        return 1;
    }
    u_print("t_churn: OK sin fallos\n");
    return 0;
}
