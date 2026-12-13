#include "ulib.h"

void __main(void) {
}

/* adivina v2.5: numero secreto con dificultad (1-50/100/1000),
 * pistas mayor/menor, estadisticas entre partidas y rendicion
 * con revelado del numero. Desde ventana (--gui=PID) la E/S viaja
 * por IPC con la terminal (visible); desde consola, tecla cruda. */

static int GUI_PADRE = 0;

static void di(const char *s) {
    u_print(s);
    if (GUI_PADRE > 0) u_consola_out(GUI_PADRE, s);
}

static void di_num(int v) {
    char nb[12];
    u_itoa(v, nb);
    di(nb);
}

static void lee(char *lin, int max) {
    if (GUI_PADRE > 0) u_consola_linea(GUI_PADRE, lin, max);
    else u_lee_linea(lin, max);
}

static int secreto_de(int rango) {
    unsigned int t = (unsigned int)u_ticks();
    unsigned int x = t ^ (t >> 16) ^ ((unsigned int)u_mi_pid() * 2654435761u);
    x ^= x >> 13;
    x *= 1274126177u;
    x ^= x >> 16;
    return 1 + (int)(x % (unsigned int)rango);
}

int main(void) {
    const char *a = u_args();
    char lin[16];
    int rango = 100, partidas = 0, ganadas = 0, intentos_tot = 0;
    int mejor = 0;
    lin[0] = 0;
    while (*a == ' ') a++;
    if (!u_strncmp(a, "--gui=", 6)) {
        int p = 0;
        a += 6;
        while (*a >= '0' && *a <= '9') {
            p = p * 10 + (*a - '0');
            a++;
        }
        GUI_PADRE = p > 0 ? p : 0;
    }
    di("Adivina un numero. Dificultad: 1=1..50, 2=1..100, 3=1..1000\n");
    di("otra tecla = 100. q sale.\n");
    for (;;) {
        int secreto, n = 0, rendido = 0;
        di("dificultad (1/2/3): ");
        lee(lin, 16);
        if (lin[0] == 'q' || lin[0] == 'Q') break;
        rango = lin[0] == '1' ? 50 : lin[0] == '3' ? 1000 : 100;
        secreto = secreto_de(rango);
        di("Numero del 1 al ");
        di_num(rango);
        di(" (q te rindes):\n");
        for (;;) {
            int v;
            di("tu numero: ");
            lee(lin, 16);
            if (lin[0] == 'q' || lin[0] == 'Q') {
                rendido = 1;
                break;
            }
            if (!lin[0]) continue;
            v = u_atoi(lin);
            n++;
            if (v < 1 || v > rango) {
                di("del 1 al ");
                di_num(rango);
                di(".\n");
            } else if (v < secreto) {
                di("mayor...\n");
            } else if (v > secreto) {
                di("menor...\n");
            } else {
                di("HAS GANADO en ");
                di_num(n);
                di(" intentos.\n");
                break;
            }
        }
        partidas++;
        intentos_tot += n;
        if (rendido) {
            di("Era el ");
            di_num(secreto);
            di(".\n");
        } else {
            ganadas++;
            if (!mejor || n < mejor) mejor = n;
        }
        di("otra? (s/n): ");
        lee(lin, 16);
        if (lin[0] != 's' && lin[0] != 'S') break;
    }
    if (partidas) {
        di("Resumen: ");
        di_num(ganadas);
        di("/");
        di_num(partidas);
        di(" ganadas, ");
        di_num(intentos_tot);
        di(" intentos");
        if (mejor) {
            di(", mejor: ");
            di_num(mejor);
        }
        di(".\n");
    }
    return 0;
}
