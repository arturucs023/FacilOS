#include "ulib.h"

void __main(void) {
}

/* Calculadora entera v2.5: teclado en pantalla (raton) y teclas.
 * Digitos, + - * /, Enter(=), %, sqrt (v), +/- (n), CE, C, <-, q/ESC.
 * Division entera (trunca). Desborde envuelve (como el nucleo). */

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
#define TEC_X0 190
#define TEC_Y0 176
#define TEC_W 84
#define TEC_H 46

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

static int tecla_en(int x, int y) {
    int c, r;
    if (x < TEC_X0 || y < TEC_Y0) return -1;
    c = (x - TEC_X0) / TEC_W;
    r = (y - TEC_Y0) / TEC_H;
    if (c < 0 || c >= TEC_COLS || r < 0 || r >= 4) return -1;
    if ((x - TEC_X0) % TEC_W < 4 || (y - TEC_Y0) % TEC_H < 4) return -1;
    return r * TEC_COLS + c;
}

static void dibuja(void) {
    char vis[32];
    int i;
    u_destino(1);
    u_limpiar(C_NEGRO);
    u_rectangulo(170, 44, 460, 470, C_AZUL);
    u_rectangulo(180, 54, 440, 64, C_NEGRO);
    if (error) u_strcpy(vis, "Error");
    else if (nent) {
        for (i = 0; i < nent && i < 30; i++) vis[i] = ent[i];
        vis[i] = 0;
    } else u_itoa(acc, vis);
    u_texto(600 - u_strlen(vis) * 8, 72, vis, C_VERDE_CLARO);
    u_texto(190, 132,
            pendiente == '+' ? "+  (operando...)" :
            pendiente == '-' ? "-  (operando...)" :
            pendiente == '*' ? "*  (operando...)" :
            pendiente == '/' ? "/  (operando...)" : "lista", C_GRIS);
    /* teclado en pantalla */
    for (i = 0; i < 20; i++) {
        int x = TEC_X0 + (i % TEC_COLS) * TEC_W;
        int y = TEC_Y0 + (i / TEC_COLS) * TEC_H;
        int es_op = !u_strcmp(teclas[i], "=") || !u_strcmp(teclas[i], "C");
        u_rectangulo(x + 2, y + 2, TEC_W - 4, TEC_H - 4,
                     i == hover ? C_GRIS_OSCURO :
                     es_op ? C_AZUL_CLARO : C_GRIS);
        u_texto(x + (TEC_W - u_strlen(teclas[i]) * 8) / 2, y + 16,
                teclas[i], C_BLANCO);
    }
    u_texto(190, 372, "clic o teclas: 0-9 + - * / % Enter  v=sqrt n=+/-",
            C_CYAN);
    u_texto(190, 392, "Entera: la division trunca. ESC sale.", C_GRIS_OSCURO);
    u_presentar(170, 44, 460, 470);
}

int main(void) {
    ent[0] = 0;
    dibuja();
    {
        int prev_bot = 0;
        for (;;) {
            if (u_hay_tecla()) {
                int t = u_tecla();
                if (t == 'q' || t == 'Q' || t == 27) return 0;
                if (error) {
                    if (t == 'c' || t == 'C') {
                        tecla_pulsa(4);   /* C */
                        dibuja();
                    }
                    continue;
                }
                if (t >= '0' && t <= '9') {
                    char s[2];
                    int idx = -1, i;
                    s[0] = (char)t;
                    s[1] = 0;
                    for (i = 0; i < 20; i++)
                        if (!u_strcmp(teclas[i], s)) idx = i;
                    if (idx >= 0) tecla_pulsa(idx);
                } else if (t == '+' || t == '-' || t == '*' || t == '/' ||
                           t == '%') {
                    if (t == '+') tecla_pulsa(13);
                    else if (t == '-') tecla_pulsa(14);
                    else if (t == '*') tecla_pulsa(8);
                    else if (t == '/') tecla_pulsa(9);
                    else tecla_pulsa(18);
                } else if (t == 'v' || t == 'V') {
                    tecla_pulsa(17);
                } else if (t == 'n' || t == 'N') {
                    tecla_pulsa(16);
                } else if (t == 'e' || t == 'E') {
                    tecla_pulsa(3);   /* CE */
                } else if (t == 'c' || t == 'C') {
                    tecla_pulsa(4);
                } else if (t == 13 || t == '=') {
                    tecla_pulsa(19);
                } else if (t == 8) {
                    if (nent) {
                        nent--;
                        ent[nent] = 0;
                    }
                } else
                    continue;
                dibuja();
            } else if (u_hay_raton()) {
                unsigned int v[4];
                int hov, bot;
                u_raton(v);
                bot = (int)v[2];
                hov = tecla_en((int)v[0], (int)v[1]);
                if (hov != hover) {
                    hover = hov;
                    dibuja();
                }
                if ((bot & 1) && !prev_bot && hov >= 0) {
                    tecla_pulsa(hov);
                    dibuja();
                }
                prev_bot = bot;
            } else {
                u_dormir(8);
            }
        }
    }
}
