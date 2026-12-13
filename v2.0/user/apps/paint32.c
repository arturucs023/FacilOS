#include "ugfx.h"

void __main(void) {
}

/* paint (v2.5): lienzo con raton en ventana ugfx. Herramientas:
 * lapiz, linea, rectangulo, relleno y borrador; paleta de 12
 * colores y guardado BMP 24 bits en /paint.bmp. El lienzo vive en
 * un bufer propio: cada DRAW lo repinta entero (el servidor solo
 * garantiza el contenido tras un DRAW). */

#define ANCHO 616
#define ALTO 330
#define Y0 64
#define X0 12

static unsigned char *lienzo = 0;
static int color_act = 0;
static int herr_act = 0;          /* 0 lapiz 1 linea 2 rect 3 relleno 4 borrador */
static int pintando = 0, ax = 0, ay = 0, lx = -1, ly = -1;
static char msg[64];

/* paleta (indices de tema): sale de la misma tabla del editor */
static const unsigned int paleta[12] = {
    RGB24(0, 0, 0), RGB24(255, 255, 255), RGB24(220, 40, 40),
    RGB24(70, 110, 230), RGB24(70, 180, 90), RGB24(240, 210, 70),
    RGB24(240, 150, 60), RGB24(170, 110, 220), RGB24(150, 160, 175),
    RGB24(140, 90, 40), RGB24(30, 200, 200), RGB24(240, 120, 170)
};
static const char *herr_nom[5] = { "lapiz", "linea", "rect", "relleno",
                                   "borrador" };

static void px_pon(int x, int y, unsigned int col) {
    unsigned char *p;
    if (!lienzo || x < 0 || y < 0 || x >= ANCHO || y >= ALTO) return;
    p = lienzo + (y * ANCHO + x) * 3;
    p[0] = (unsigned char)(col & 0xFFu);
    p[1] = (unsigned char)((col >> 8) & 0xFFu);
    p[2] = (unsigned char)((col >> 16) & 0xFFu);
}

static unsigned int px_lee(int x, int y) {
    unsigned char *p = lienzo + (y * ANCHO + x) * 3;
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8) |
           ((unsigned int)p[2] << 16);
}

static void linea_px(int x0, int y0, int x1, int y1, unsigned int col) {
    int dx = x1 >= x0 ? x1 - x0 : x0 - x1;
    int dy = y1 >= y0 ? y1 - y0 : y0 - y1;
    int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, err = dx - dy;
    for (;;) {
        px_pon(x0, y0, col);
        if (x0 == x1 && y0 == y1) break;
        {
            int e2 = 2 * err;
            if (e2 > -dy) { err -= dy; x0 += sx; }
            if (e2 < dx) { err += dx; y0 += sy; }
        }
    }
}

static void rect_px(int x0, int y0, int x1, int y1, unsigned int col) {
    int x, y;
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    for (x = x0; x <= x1; x++) {
        px_pon(x, y0, col);
        px_pon(x, y1, col);
    }
    for (y = y0; y <= y1; y++) {
        px_pon(x0, y, col);
        px_pon(x1, y, col);
    }
}

/* Relleno por inundacion con pila explicita (sin recursion). */
static void rellena(int x, int y, unsigned int col) {
    static int pila[8192][2];
    int sp = 0, ancestro;
    unsigned int viejo;
    if (!lienzo || x < 0 || y < 0 || x >= ANCHO || y >= ALTO) return;
    viejo = px_lee(x, y);
    if (viejo == col) return;
    pila[sp][0] = x;
    pila[sp++][1] = y;
    while (sp > 0) {
        int cx = pila[--sp][0], cy = pila[sp][1];
        int x1, x2;
        if (cx < 0 || cy < 0 || cx >= ANCHO || cy >= ALTO) continue;
        if (px_lee(cx, cy) != viejo) continue;
        x1 = cx;
        while (x1 >= 0 && px_lee(x1, cy) == viejo) x1--;
        x1++;
        x2 = cx;
        while (x2 < ANCHO && px_lee(x2, cy) == viejo) x2++;
        ancestro = 0;
        while (--x2 >= x1) {
            int arriba = 0, abajo = 0;
            px_pon(x2, cy, col);
            if (cy > 0 && px_lee(x2, cy - 1) == viejo) arriba = 1;
            if (cy + 1 < ALTO && px_lee(x2, cy + 1) == viejo) abajo = 1;
            if (arriba && ancestro == 0) {
                if (sp < 8192) { pila[sp][0] = x2; pila[sp++][1] = cy - 1; }
                ancestro = 1;
            }
            if (abajo) {
                if (sp < 8192) { pila[sp][0] = x2; pila[sp++][1] = cy + 1; }
            }
            if (!arriba) ancestro = 0;
        }
    }
}

static void limpia_todo(void) {
    int i;
    unsigned int fondo = RGB24(255, 255, 255);
    for (i = 0; i < ANCHO * ALTO; i++)
        px_pon(i % ANCHO, i / ANCHO, fondo);
}

static void dibuja(ug_win_t *v) {
    int i;
    ug_comienza(v);
    ug_limpia(v, T_VENT_FONDO);
    /* barra de herramientas */
    for (i = 0; i < 5; i++) {
        int x = 8 + i * 74;
        ug_boton(v, x, 6, 68, 20, herr_nom[i],
                 herr_act == i ? UG_BOTON_PULSADO : UG_BOTON_NORMAL);
    }
    ug_boton(v, X0 + ANCHO - 148, 6, 68, 20, "limpiar", UG_BOTON_NORMAL);
    ug_boton(v, X0 + ANCHO - 76, 6, 68, 20, "guardar", UG_BOTON_NORMAL);
    /* paleta */
    for (i = 0; i < 12; i++) {
        int x = 8 + i * 22;
        ug_relleno(v, x, 32, 18, 18, (int)paleta[i]);
        ug_rect(v, x, 32, 18, 18,
                i == color_act ? C_AMARILLO : C_GRIS_OSCURO);
    }
    ug_texto(v, 280, 36, msg, C_BLANCO);
    /* lienzo */
    {
        int yy;
        for (yy = 0; yy < ALTO; yy++) {
            const unsigned char *pp = lienzo + yy * ANCHO * 3;
            int xx;
            for (xx = 0; xx < ANCHO; xx++) {
                unsigned c = (unsigned)pp[xx * 3] |
                             ((unsigned)pp[xx * 3 + 1] << 8) |
                             ((unsigned)pp[xx * 3 + 2] << 16);
                ug_pixel(v, X0 + xx, Y0 + yy, (int)c);
            }
        }
    }
    ug_rect(v, X0 - 1, Y0 - 1, ANCHO + 2, ALTO + 2, C_GRIS_OSCURO);
    ug_fin(v);
}

/* BMP 24 bits (filas de abajo arriba, relleno a multiplo de 4). */
static int guarda_bmp(void) {
    UFILE *f;
    unsigned char cab[54];
    int i, y, x, fila, pad;
    unsigned int tamimg;
    for (i = 0; i < 54; i++) cab[i] = 0;
    fila = ANCHO * 3;
    pad = (4 - (fila % 4)) % 4;
    tamimg = (unsigned)((fila + pad) * ALTO);
    cab[0] = 'B';
    cab[1] = 'M';
    cab[2] = (unsigned char)(tamimg + 54);
    cab[3] = (unsigned char)((tamimg + 54) >> 8);
    cab[4] = (unsigned char)((tamimg + 54) >> 16);
    cab[5] = (unsigned char)((tamimg + 54) >> 24);
    cab[10] = 54;
    cab[14] = 40;
    cab[18] = (unsigned char)ANCHO;
    cab[19] = (unsigned char)(ANCHO >> 8);
    cab[20] = (unsigned char)(ANCHO >> 16);
    cab[21] = (unsigned char)(ANCHO >> 24);
    cab[22] = (unsigned char)ALTO;
    cab[23] = (unsigned char)(ALTO >> 8);
    cab[24] = (unsigned char)(ALTO >> 16);
    cab[25] = (unsigned char)(ALTO >> 24);
    cab[26] = 1;
    cab[28] = 24;
    cab[34] = (unsigned char)tamimg;
    cab[35] = (unsigned char)(tamimg >> 8);
    cab[36] = (unsigned char)(tamimg >> 16);
    cab[37] = (unsigned char)(tamimg >> 24);
    f = u_fopen("/paint.bmp", "w");
    if (!f) return -1;
    if (u_fwrite(cab, 54, f) != 54) { u_fclose(f); return -1; }
    for (y = ALTO - 1; y >= 0; y--) {
        const unsigned char *pp = lienzo + y * ANCHO * 3;
        /* BMP es BGR: el lienzo guarda RGB empaquetado en u32 bajo */
        static unsigned char fila_bgr[ANCHO * 3 + 4];
        for (x = 0; x < ANCHO; x++) {
            fila_bgr[x * 3] = pp[x * 3 + 2];
            fila_bgr[x * 3 + 1] = pp[x * 3 + 1];
            fila_bgr[x * 3 + 2] = pp[x * 3];
        }
        for (i = 0; i < pad; i++) fila_bgr[ANCHO * 3 + i] = 0;
        if (u_fwrite(fila_bgr, fila + pad, f) != fila + pad) {
            u_fclose(f);
            return -1;
        }
    }
    u_fclose(f);
    return 0;
}

int main(void) {
    const char *a = u_args();
    ug_win_t v;
    ug_ev_t ev;
    int srv = 0, antes = 0;
    while (*a == ' ') a++;
    srv = u_atoi(a);
    if (srv <= 0) return 99;
    lienzo = (unsigned char *)u_malloc((unsigned)(ANCHO * ALTO * 3));
    if (!lienzo) return 98;
    limpia_todo();
    msg[0] = 0;
    if (ug_abre(&v, srv, 640, 460, "paint")) return 98;
    dibuja(&v);
    for (;;) {
        int t = ug_evento(&v, &ev, 1);
        if (t == UG_EV_SALIR) return 0;
        if (t == UG_EV_DRAW) {
            dibuja(&v);
        } else if (t == UG_EV_TECLA) {
            int k = ev.tecla, i;
            if (k == 'q' || k == 'Q' || k == 27) return 0;
            if (k >= '1' && k <= '9') {
                color_act = k - '1';
                dibuja(&v);
            } else if (k == '0') {
                color_act = 9;
                dibuja(&v);
            } else if (k >= 'a' && k <= 'e') {
                herr_act = k - 'a';
                dibuja(&v);
            } else if (k == 'c' || k == 'C') {
                limpia_todo();
                dibuja(&v);
            }
            (void)i;
        } else if (t == UG_EV_RATON) {
            int x = ev.rx - v.x - X0;
            int y = ev.ry - (v.y + UG_CHROME) - Y0;
            int lx = ev.rx - v.x, ly = ev.ry - (v.y + UG_CHROME);
            int i, dentro = (x >= 0 && y >= 0 && x < ANCHO && y < ALTO);
            /* herramientas */
            if (ug_clic(antes, ev.rbot)) {
                for (i = 0; i < 5; i++) {
                    if (ug_dentro(lx, ly, 8 + i * 74, 6, 68, 20)) {
                        herr_act = i;
                        dibuja(&v);
                        break;
                    }
                }
                if (ug_dentro(lx, ly, X0 + ANCHO - 148, 6, 68, 20)) {
                    limpia_todo();
                    dibuja(&v);
                } else if (ug_dentro(lx, ly, X0 + ANCHO - 76, 6, 68, 20)) {
                    if (guarda_bmp() == 0)
                        u_strcpy(msg, "guardado /paint.bmp");
                    else
                        u_strcpy(msg, "fallo al guardar");
                    dibuja(&v);
                }
                for (i = 0; i < 12; i++) {
                    if (ug_dentro(lx, ly, 8 + i * 22, 32, 18, 18)) {
                        color_act = i;
                        dibuja(&v);
                        break;
                    }
                }
            }
            /* lienzo */
            if (dentro && (ev.rbot & 1)) {
                if (!pintando) {
                    pintando = 1;
                    ax = x;
                    ay = y;
                    lx = x;
                    ly = y;
                    if (herr_act == 3) {
                        rellena(x, y, paleta[color_act]);
                        pintando = 0;
                    } else if (herr_act == 0 || herr_act == 4) {
                        px_pon(x, y, herr_act == 4 ? paleta[1] : paleta[color_act]);
                    }
                } else if (herr_act == 0 || herr_act == 4) {
                    linea_px(lx, ly, x, y,
                             herr_act == 4 ? paleta[1] : paleta[color_act]);
                    lx = x;
                    ly = y;
                }
                dibuja(&v);
            } else if (pintando && !(ev.rbot & 1)) {
                if (herr_act == 1)
                    linea_px(ax, ay, x < 0 ? 0 : x >= ANCHO ? ANCHO - 1 : x,
                             y < 0 ? 0 : y >= ALTO ? ALTO - 1 : y,
                             paleta[color_act]);
                else if (herr_act == 2)
                    rect_px(ax, ay, x < 0 ? 0 : x >= ANCHO ? ANCHO - 1 : x,
                            y < 0 ? 0 : y >= ALTO ? ALTO - 1 : y,
                            paleta[color_act]);
                pintando = 0;
                lx = ly = -1;
                dibuja(&v);
            }
            antes = ev.rbot;
        }
    }
}
