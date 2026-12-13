#include "ulib.h"

void __main(void) {
}

/* menu grafico v2.5: lanzador a pantalla completa (camino de la
 * shell de texto / F1 y recuperacion sin escritorio). Flechas +
 * Enter, o raton: pasar por encima selecciona y clic abre. Las
 * apps de ventana reciben el pid del servidor (lo busca en la
 * lista de procesos); las de texto van sin argumento. */

#define NENT 10

static const char *nombres[NENT] = {
    "Terminal", "Explorador", "NetSurf", "Editor", "Calculadora",
    "Reloj", "Paint", "Configura", "Sysinfo", "Salir"
};

static const char *ayudas[NENT] = {
    "shell grafica de texto", "archivos con iconos",
    "webs con el motor propio", "edita archivos",
    "cuentas con teclado", "hora del sistema",
    "dibuja con flechas", "tema y sistema",
    "estado de la maquina", "vuelve a la terminal"
};

static const char *progs[NENT] = {
    "", "explorador", "netsurf", "editor", "calculadora",
    "reloj", "paint32", "configura", "sysinfo", ""
};

/* 1 = necesita el pid del servidor de ventanas como argumento */
static int pide_srv[NENT] = { 0, 1, 1, 1, 0, 0, 0, 1, 1, 0 };

static int sel = 0;
static int ultimo_rc = -999;

static void marco(int x, int y, int w, int h, int color) {
    u_rectangulo(x, y, w, 1, color);
    u_rectangulo(x, y + h - 1, w, 1, color);
    u_rectangulo(x, y, 1, h, color);
    u_rectangulo(x + w - 1, y, 1, h, color);
}

static void dibuja(void) {
    int i;
    u_texto(0, 0, "", C_NEGRO);   /* toma propiedad (si no, destino falla) */
    u_destino(1);
    u_limpiar(C_NEGRO);
    u_rectangulo(0, 0, 800, 56, C_AZUL);
    u_texto(280, 20, "FacilOS - menu", C_BLANCO);
    for (i = 0; i < NENT; i++) {
        int y = 100 + i * 44;
        if (i == sel) {
            u_rectangulo(180, y - 6, 440, 32, C_GRIS_OSCURO);
            u_texto(200, y, nombres[i], C_AMARILLO);
        } else {
            u_texto(200, y, nombres[i], C_GRIS);
        }
        u_texto(430, y, ayudas[i], C_GRIS_OSCURO);
    }
    marco(170, 86, 460, NENT * 44 + 12, C_AZUL_CLARO);
    u_texto(150, 542, "Flechas o raton: elegir  Enter o clic: abrir  ESC: salir",
            C_CYAN);
    if (ultimo_rc != -999) {
        char b[32];
        u_strcpy(b, "Ultimo: rc ");
        u_itoa(ultimo_rc, b + 11);
        u_texto(150, 564, b, C_GRIS_OSCURO);
    }
    u_presentar(0, 0, 800, 600);
}

/* Los programas hijos dibujan sobre lo que haya: deja la pantalla limpia
   (la consola de texto escribe en el frente). */
static void limpia_frente(void) {
    u_destino(0);
    u_limpiar(C_NEGRO);
}

/* Al salir del menu, limpia el frente: la consola de texto dibuja ahi. */
static int salir_limpio(void) {
    limpia_frente();
    return 0;
}

/* pid del servidor de ventanas (para lanzar apps con ventana) */
static int srv_pid(void) {
    uproc_t buf[16];
    int n = u_listar(buf, 16), i;
    for (i = 0; i < n; i++)
        if (!u_strcmp(buf[i].nombre, "servidor")) return buf[i].pid;
    return 0;
}

static void lanza_sel(void) {
    char arg[16];
    if (sel == 0) {
        /* Terminal: syscall 26 (ventana propia del servidor). */
        limpia_frente();
        u_terminal();
        return;
    }
    limpia_frente();
    if (pide_srv[sel]) {
        int sp = srv_pid();
        if (sp <= 0) {
            ultimo_rc = -77;   /* sin servidor: no hay ventanas */
            return;
        }
        u_itoa(sp, arg);
        ultimo_rc = u_ejecutar(progs[sel], arg);
    } else {
        ultimo_rc = u_ejecutar(progs[sel], "");
    }
}

/* Fila bajo (x,y) o -1 (misma geometria que dibuja). */
static int fila_en(int x, int y) {
    int i;
    if (x < 180 || x >= 620) return -1;
    for (i = 0; i < NENT; i++) {
        int yy = 100 + i * 44;
        if (y >= yy - 6 && y < yy + 26) return i;
    }
    return -1;
}

int main(void) {
    int prev_bot = 0;
    dibuja();
    for (;;) {
        if (u_hay_tecla()) {
            int t = u_tecla();
            if (t == TEC_ARRIBA_U) {
                sel = (sel + NENT - 1) % NENT;
                dibuja();
            } else if (t == TEC_ABAJO_U) {
                sel = (sel + 1) % NENT;
                dibuja();
            } else if (t == 13) {
                if (sel == NENT - 1) return salir_limpio();
                lanza_sel();
                dibuja();
            } else if (t == 27) {
                return salir_limpio();
            }
        } else if (u_hay_raton()) {
            unsigned int v[4];
            int hov, bot;
            u_raton(v);
            bot = (int)v[2];
            hov = fila_en((int)v[0], (int)v[1]);
            if (hov >= 0 && hov != sel) {
                sel = hov;
                dibuja();
            }
            if ((bot & 1) && !prev_bot && hov >= 0) {
                sel = hov;
                if (sel == NENT - 1) return salir_limpio();
                lanza_sel();
                dibuja();
            }
            prev_bot = bot;
        } else {
            u_dormir(8);
        }
    }
}
