#include "ulib.h"

void __main(void) {
}

/* visor32 v2.5: paginador de texto (ulib). Carga hasta 192 KB,
 * muestra 18 lineas por pagina: Enter/espacio siguiente, p
 * anterior, q sale. En ventana lee lineas por IPC (--gui=PID,
 * automatico desde la terminal); en consola, u_lee_linea. */

#define VIS_MAX 196608
#define PAG_LINES 18

static int GUI_PADRE = 0;

static void di(const char *s) {
    u_print(s);
    if (GUI_PADRE > 0) u_consola_out(GUI_PADRE, s);
}

static void lee_lin(char *lin, int max) {
    if (GUI_PADRE > 0) u_consola_linea(GUI_PADRE, lin, max);
    else u_lee_linea(lin, max);
}

int main(void) {
    const char *a = u_args();
    char nom[128];
    char lin[32];
    int i = 0, n, ini, nl = 0, cap = 0, *offs = 0;
    UFILE *f;
    char *buf;
    while (*a == ' ') a++;
    if (!u_strncmp(a, "--gui=", 6)) {
        int p = 0;
        a += 6;
        while (*a >= '0' && *a <= '9') {
            p = p * 10 + (*a - '0');
            a++;
        }
        GUI_PADRE = p > 0 ? p : 0;
        while (*a == ' ') a++;
    }
    while (*a && *a != ' ' && i < 120) nom[i++] = *a++;
    nom[i] = 0;
    if (!nom[0]) {
        di("uso: visor32 archivo\n");
        return 1;
    }
    f = u_fopen(nom, "r");
    if (!f) {
        di("visor32: no existe.\n");
        return 2;
    }
    buf = (char *)u_malloc(VIS_MAX + 1);
    if (!buf) {
        di("visor32: sin memoria.\n");
        u_fclose(f);
        return 3;
    }
    n = 0;
    while (n < VIS_MAX) {
        int r = u_fread(buf + n, VIS_MAX - n, f);
        if (r <= 0) break;
        n += r;
    }
    cap = u_fsize(f);
    u_fclose(f);
    buf[n] = 0;
    /* indice de lineas (`\n` delimitan; CR se tolera al mostrar) */
    offs = (int *)u_malloc(sizeof(int) * 8192);
    if (!offs) {
        di("visor32: sin memoria.\n");
        u_free(buf);
        return 3;
    }
    offs[nl++] = 0;
    for (i = 0; i < n && nl < 8192; i++)
        if (buf[i] == '\n') offs[nl++] = i + 1;
    ini = 0;
    for (;;) {
        int fin = ini + PAG_LINES, ln;
        char hdr[160];
        int t = 0;
        const char *s = "--- ";
        while (s[t]) { hdr[t] = s[t]; t++; }
        {
            int k = 0;
            char nb[12];
            u_itoa(ini + 1, nb);
            while (nb[k] && t < 30) hdr[t++] = nb[k++];
            hdr[t++] = '/';
            u_itoa(nl, nb);
            k = 0;
            while (nb[k] && t < 40) hdr[t++] = nb[k++];
        }
        {
            const char *s2 = "  ";
            int k = 0;
            while (s2[k]) hdr[t++] = s2[k++];
        }
        {
            int k = 0;
            while (nom[k] && t < 70) hdr[t++] = nom[k++];
        }
        if (cap > n) {
            const char *s3 = " (truncado)";
            int k = 0;
            while (s3[k] && t < 90) hdr[t++] = s3[k++];
        }
        hdr[t] = 0;
        di(hdr);
        di("\n");
        for (ln = ini; ln < fin && ln < nl; ln++) {
            int e0 = offs[ln];
            int e1 = ln + 1 < nl ? offs[ln + 1] : n;
            while (e1 > e0 && buf[e1 - 1] == '\n') e1--;
            while (e1 > e0 && buf[e1 - 1] == '\r') e1--;
            {
                int k;
                for (k = e0; k < e1; k++) {
                    char c[2];
                    c[0] = buf[k];
                    c[1] = 0;
                    di(c);
                }
            }
            di("\n");
        }
        if (fin >= nl) break;
        di("--- mas: Enter/espacio, p atras, q sale --- ");
        lee_lin(lin, (int)sizeof(lin));
        if (lin[0] == 'q' || lin[0] == 'Q') break;
        if (lin[0] == 'p' || lin[0] == 'P') {
            ini -= PAG_LINES;
            if (ini < 0) ini = 0;
        } else {
            ini = fin;
        }
    }
    u_free(offs);
    u_free(buf);
    return 0;
}
