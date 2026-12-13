#include "ugfx.h"

void __main(void) {
}

/* calculadora (v2.5): ventana ugfx con teclado en pantalla (raton)
 * y teclas. Tamano libre (esquina del servidor): el teclado se
 * adapta a v.w/v.h en cada DRAW. Cerrar con la X, minimizar con _.
 * Digitos, + - * /, Enter(=), %, sqrt (v), +/- (n), CE, C, <-, q. */

static char ent[18];
static int nent = 0;
static int acc = 0, pendiente = 0, nuevo = 1, error = 0;
static int hover = -1;

static const char *teclas[20] = {
    "7", "8", "9", "CE", "C",
    "4", "5", "6", "*", "/",
    "1", "2", "3", "+", "-",
    "0", "+/-", "sqrt", "%", "="
};
#define TEC_COLS 5
#define TEC_Y0 96

static void aplica(void) {
    if (error || pendiente == 0) return;
    if (pendiente == '+') acc = acc + u_atoi(ent);
    else if (pendiente == '-') acc = acc - u_atoi(ent);
    else if (pendiente == '*') acc = acc * u_atoi(ent);
    else if (pendiente == '/') {
        int d = u_atoi(ent);
        if (!d) { error = 1; return; }
        acc = acc / d;
    }
    pendiente = 0;
}

static char *pon_ent(int v) {
    char nb[16];
    int i = 0;
    u_itoa(v, nb);
    while (nb[i] && i < 17) { ent[i] = nb[i]; i++; }
    ent[i] = 0;
    nent = i;
    return ent;
}

static int isqrt_int(int v) {
    int lo = 0, hi = 46341;
    if (v < 0) return -1;
    while (lo < hi) {
        int mid = lo + (hi - lo + 1) / 2;
        if ((unsigned)mid * (unsigned)mid <= (unsigned)v) lo = mid;
        else hi = mid - 1;
    }
    return lo;
}

static void tecla_pulsa(int idx) {
    const char *t = teclas[idx];
    if (error) {
        if (!u_strcmp(t, "C")) {
            error = 0; acc = 0; pendiente = 0; nent = 0; ent[0] = 0;
            nuevo = 1;
        }
        return;
    }
    if (t[0] >= '0' && t[0] <= '9' && !t[1]) {
        if (nuevo) { nent = 0; nuevo = 0; }
        if (nent < 16) ent[nent++] = t[0];
        ent[nent] = 0;
    } else if (!u_strcmp(t, "C")) {
        acc = 0; pendiente = 0; nent = 0; ent[0] = 0; nuevo = 1;
    } else if (!u_strcmp(t, "CE")) {
        nent = 0; ent[0] = 0; nuevo = 1;
    } else if (!u_strcmp(t, "+/-")) {
        if (nent && ent[0] == '-') {
            int i;
            for (i = 1; i <= nent; i++) ent[i - 1] = ent[i];
            nent--;
        } else if (nent && nent < 17) {
            int i;
            for (i = nent; i >= 0; i--) ent[i + 1] = ent[i];
            ent[0] = '-';
            nent++;
        } else if (nuevo) {
            acc = -acc;
        }
    } else if (!u_strcmp(t, "sqrt")) {
        int v = nent ? u_atoi(ent) : acc;
        int r = isqrt_int(v);
        if (r < 0) { error = 1; return; }
        pon_ent(r);
        nuevo = 0;
    } else if (!u_strcmp(t, "%")) {
        if (pendiente && nent && !nuevo)
            pon_ent(acc * u_atoi(ent) / 100);
    } else if (t[0] == '+' || t[0] == '-' || t[0] == '*' || t[0] == '/') {
        if (!nuevo && nent) {
            if (pendiente) aplica();
            else acc = u_atoi(ent);
            if (error) return;
        }
        pendiente = t[0];
        nuevo = 1;
    } else if (!u_strcmp(t, "=")) {
        if (pendiente && nent && !nuevo) {
            aplica();
            nent = 0;
            ent[0] = 0;
            nuevo = 1;
        }
    }
}

/* Celda del teclado segun el tamano actual de la ventana. */
static void celda(ug_win_t *v, int *cw, int *ch) {
    *cw = (v->w - 20) / TEC_COLS;
    *ch = (v->h - TEC_Y0 - 12) / 4;
    if (*cw < 28) *cw = 28;
    if (*ch < 24) *ch = 24;
}

static int tecla_en(ug_win_t *v, int x, int y) {
    int cw, ch, c, r;
    celda(v, &cw, &ch);
    if (x < 10 || y < TEC_Y0) return -1;
    c = (x - 10) / cw;
    r = (y - TEC_Y0) / ch;
    if (c < 0 || c >= TEC_COLS || r < 0 || r >= 4) return -1;
    if ((x - 10) % cw < 3 || (y - TEC_Y0) % ch < 3) return -1;
    return r * TEC_COLS + c;
}

static void dibuja(ug_win_t *v) {
    char vis[32];
    int i, cw, ch;
    celda(v, &cw, &ch);
    ug_comienza(v);
    ug_limpia(v, T_VENT_FONDO);
    ug_relleno(v, 10, 8, v->w - 20, 58, C_NEGRO);
    if (error) u_strcpy(vis, "Error");
    else if (nent) {
        for (i = 0; i < nent && i < 30; i++) vis[i] = ent[i];
        vis[i] = 0;
    } else u_itoa(acc, vis);
    ug_texto(v, v->w - 18 - u_strlen(vis) * 8, 28, vis, C_VERDE_CLARO);
    ug_texto(v, 12, 72,
             pendiente == '+' ? "+  (operando...)" :
             pendiente == '-' ? "-  (operando...)" :
             pendiente == '*' ? "*  (operando...)" :
             pendiente == '/' ? "/  (operando...)" : "lista", C_GRIS);
    for (i = 0; i < 20; i++) {
        int x = 10 + (i % TEC_COLS) * cw;
        int y = TEC_Y0 + (i / TEC_COLS) * ch;
        int es_op = !u_strcmp(teclas[i], "=") || !u_strcmp(teclas[i], "C");
        ug_relleno(v, x + 2, y + 2, cw - 4, ch - 4,
                   i == hover ? C_GRIS_OSCURO :
                   es_op ? C_AZUL_CLARO : C_GRIS);
        ug_texto(v, x + (cw - u_strlen(teclas[i]) * 8) / 2,
                 y + (ch - 16) / 2, teclas[i], C_BLANCO);
    }
    ug_fin(v);
}

int main(void) {
    const char *a = u_args();
    ug_win_t v;
    ug_ev_t ev;
    int srv = 0, antes = 0;
    while (*a == ' ') a++;
    srv = u_atoi(a);
    if (srv <= 0) return 99;
    ent[0] = 0;
    if (ug_abre(&v, srv, 340, 440, "calculadora")) return 98;
    ug_edit(&v, 1);   /* ESC y TAB llegan a la app */
    dibuja(&v);
    for (;;) {
        int t = ug_evento(&v, &ev, 1);
        if (t == UG_EV_SALIR) return 0;
        if (t == UG_EV_DRAW) {
            dibuja(&v);
        } else if (t == UG_EV_TECLA) {
            int k = ev.tecla;
            if (k == 'q' || k == 'Q' || k == 27) return 0;
            if (error) {
                if (k == 'c' || k == 'C') {
                    tecla_pulsa(4);
                    dibuja(&v);
                }
                continue;
            }
            if (k >= '0' && k <= '9') {
                char s[2];
                int idx = -1, i;
                s[0] = (char)k;
                s[1] = 0;
                for (i = 0; i < 20; i++)
                    if (!u_strcmp(teclas[i], s)) idx = i;
                if (idx >= 0) tecla_pulsa(idx);
            } else if (k == '+') tecla_pulsa(13);
            else if (k == '-') tecla_pulsa(14);
            else if (k == '*') tecla_pulsa(8);
            else if (k == '/') tecla_pulsa(9);
            else if (k == '%') tecla_pulsa(18);
            else if (k == 'v' || k == 'V') tecla_pulsa(17);
            else if (k == 'n' || k == 'N') tecla_pulsa(16);
            else if (k == 'e' || k == 'E') tecla_pulsa(3);
            else if (k == 'c' || k == 'C') tecla_pulsa(4);
            else if (k == 13 || k == '=') tecla_pulsa(19);
            else if (k == 8) {
                if (nent) {
                    nent--;
                    ent[nent] = 0;
                }
            } else
                continue;
            dibuja(&v);
        } else if (t == UG_EV_RATON) {
            int lx = ev.rx - v.x, ly = ev.ry - (v.y + UG_CHROME);
            int hov = tecla_en(&v, lx, ly);
            if (hov != hover) {
                hover = hov;
                dibuja(&v);
            }
            if (hov >= 0 && ug_clic(antes, ev.rbot)) {
                tecla_pulsa(hov);
                dibuja(&v);
            }
            antes = ev.rbot;
        }
    }
}
