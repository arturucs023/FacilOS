#include "ulib.h"

void __main(void) {
}

/* reloj (v2.5): hora CMOS (syscall 44) con fecha, tiempo desde el
 * arranque y cronometro (espacio/raton: marcha-paro, r: reinicia).
 * Modos con 1/2 o clic en las pestanas. q/ESC sale. */

static int modo = 0;              /* 0 hora, 1 cronometro */
static int crono_ini = 0, crono_sum = 0, crono_marcha = 0;
static int hover = -1;

static void dos(char *b, unsigned int v) {
    b[0] = (char)('0' + (v / 10) % 10);
    b[1] = (char)('0' + v % 10);
    b[2] = 0;
}

static void fmt_hms(char *dst, unsigned int t) {
    char hh[3], mm[3], ss[3];
    unsigned int h = (t / 3600) % 100, m = (t / 60) % 60, s = t % 60;
    dos(hh, h);
    dos(mm, m);
    dos(ss, s);
    dst[0] = hh[0]; dst[1] = hh[1]; dst[2] = ':';
    dst[3] = mm[0]; dst[4] = mm[1]; dst[5] = ':';
    dst[6] = ss[0]; dst[7] = ss[1]; dst[8] = 0;
}

static void dibuja(void) {
    unsigned int v[6];
    char grande[16], chico[48];
    int i = 0, k;
    u_destino(1);
    u_limpiar(C_NEGRO);
    u_rectangulo(230, 180, 340, 240, C_AZUL);
    /* pestanas */
    u_rectangulo(246, 196, 150, 28, modo == 0 ? C_GRIS_OSCURO : C_GRIS);
    u_texto(278, 204, "hora", C_BLANCO);
    u_rectangulo(404, 196, 150, 28, modo == 1 ? C_GRIS_OSCURO : C_GRIS);
    u_texto(430, 204, "cronometro", C_BLANCO);
    if (modo == 0) {
        if (!u_reloj(v)) {
            char b[64];
            int t = 0;
            const char *s = "reloj: ";
            while (s[t]) { b[t] = s[t]; t++; }
            {
                unsigned int an = v[0] < 100 ? v[0] + 2000 : v[0];
                char nb[12];
                u_itoa((int)an, nb);
                k = 0;
                while (nb[k] && t < 20) b[t++] = nb[k++];
            }
            b[t++] = '/';
            {
                char nb[3];
                dos(nb, v[1]);
                b[t++] = nb[0]; b[t++] = nb[1];
            }
            b[t++] = '/';
            {
                char nb[3];
                dos(nb, v[2]);
                b[t++] = nb[0]; b[t++] = nb[1];
            }
            b[t++] = ' ';
            fmt_hms(grande, v[3] * 3600 + v[4] * 60 + v[5]);
            for (k = 0; grande[k] && t < 40; k++) b[t++] = grande[k];
            b[t] = 0;
            u_texto(258, 250, b, C_VERDE_CLARO);
        } else {
            u_texto(258, 250, "reloj: --:--:--", C_GRIS);
        }
        fmt_hms(grande, (unsigned int)(u_ticks() / 100));
        u_texto(300, 290, grande, C_BLANCO);
        u_texto(258, 330, "desde el arranque", C_GRIS);
    } else {
        unsigned int t = (unsigned int)(u_ticks() / 100);
        unsigned int el = crono_marcha ? (t - (unsigned)crono_ini) / 100u * 100u + (unsigned)crono_sum
                                       : (unsigned)crono_sum;
        /* crono_ini guarda ticks/100 al arrancar: el = sum + (ahora-ini) */
        el = crono_marcha ? (unsigned)crono_sum + (t - (unsigned)crono_ini)
                           : (unsigned)crono_sum;
        fmt_hms(grande, el);
        u_texto(300, 265, grande, C_BLANCO);
        u_texto(258, 310, crono_marcha ? "en marcha" : "parado", C_GRIS);
        u_rectangulo(246, 350, 150, 28,
                     hover == 2 ? C_GRIS_OSCURO : C_GRIS);
        u_texto(268, 358, crono_marcha ? "parar" : "iniciar", C_BLANCO);
        u_rectangulo(404, 350, 150, 28,
                     hover == 3 ? C_GRIS_OSCURO : C_GRIS);
        u_texto(432, 358, "reiniciar", C_BLANCO);
        (void)i;
    }
    u_texto(258, 386, "1 hora  2 cronometro  q salir", C_CYAN);
    if (hover >= 0 && modo == 0) {
        u_texto(258, 330, "desde el arranque", C_GRIS);
    }
    u_presentar(230, 180, 340, 240);
}

static void crono_toggle(void) {
    int t = u_ticks() / 100;
    if (crono_marcha) {
        crono_sum += t - crono_ini;
        crono_marcha = 0;
    } else {
        crono_ini = t;
        crono_marcha = 1;
    }
}

int main(void) {
    int prev_bot = 0;
    dibuja();
    for (;;) {
        int t = u_ticks();
        (void)t;
        if (u_hay_tecla()) {
            int k = u_tecla();
            if (k == 'q' || k == 'Q' || k == 27) return 0;
            if (k == '1') modo = 0;
            else if (k == '2') modo = 1;
            else if (k == ' ' && modo == 1) crono_toggle();
            else if ((k == 'r' || k == 'R') && modo == 1) {
                crono_sum = 0;
                crono_marcha = 0;
                crono_ini = u_ticks() / 100;
            } else
                continue;
            dibuja();
        } else if (u_hay_raton()) {
            unsigned int v[4];
            int hov = -1, bot;
            u_raton(v);
            bot = (int)v[2];
            if ((int)v[0] >= 246 && (int)v[0] < 396 &&
                (int)v[1] >= 196 && (int)v[1] < 224)
                hov = 0;
            else if ((int)v[0] >= 404 && (int)v[0] < 554 &&
                     (int)v[1] >= 196 && (int)v[1] < 224)
                hov = 1;
            else if (modo == 1 && (int)v[0] >= 246 && (int)v[0] < 396 &&
                     (int)v[1] >= 350 && (int)v[1] < 378)
                hov = 2;
            else if (modo == 1 && (int)v[0] >= 404 && (int)v[0] < 554 &&
                     (int)v[1] >= 350 && (int)v[1] < 378)
                hov = 3;
            if (hov != hover) {
                hover = hov;
                dibuja();
            }
            if ((bot & 1) && !prev_bot && hov >= 0) {
                if (hov == 0) modo = 0;
                else if (hov == 1) modo = 1;
                else if (hov == 2) crono_toggle();
                else {
                    crono_sum = 0;
                    crono_marcha = 0;
                    crono_ini = u_ticks() / 100;
                }
                dibuja();
            }
            prev_bot = bot;
        } else {
            u_dormir(90);
            dibuja();
        }
    }
}
