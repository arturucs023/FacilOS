/* imgdec: PNG + JPEG (baseline) propios, freestanding.
 *
 * Sin UNIX/BSD/Linux/Windows: aritmetica entera, sin libc, sin FPU.
 * PNG: firma, IHDR, PLTE, tRNS, IDAT (concatena), IEND; tipos 0/2/3/4/6
 * (prof. 1/2/4/8, y 16 con truncado al byte alto); sin entrelazado.
 * JPEG: baseline 8 bits (SOF0), 1 o 3 componentes, muestreos 1x1/2x2/2x1
 * (y generico 1..4), tablas 8/16 bits, reinicios DRI, YCbCr->RGB.
 * v2.5: la salida JPEG se reduce en el decodificador (factor potencia
 * de dos, promedio por bloques) a <=640 px de ancho y <=400k px, para
 * que fotos grandes quepan en el heap de usuario (~1.9MB).
 * Progresivo (SOF2) con barridos multiples y refinamiento sucesivo;
 * con reduccion se guardan solo los primeros K coeficientes en
 * zigzag (baja frecuencia) y tope de almacenamiento ~1.5 MB.
 *
 * Limites duros en todos los bucles (datos web hostiles).
 */

#ifdef IMGDEC_HOST
#include <stdlib.h>
#define IMALLOC(n) malloc((n))
#define IFREE(p) free((p))
#else
void *u_malloc(int n);
void u_free(void *p);
#define IMALLOC(n) u_malloc((n))
#define IFREE(p) u_free((p))
#endif

/* ---------- utilidades ---------- */

static unsigned im_u32(const unsigned char *p) {
    return ((unsigned)p[0] << 24) | ((unsigned)p[1] << 16) |
           ((unsigned)p[2] << 8) | (unsigned)p[3];
}

static unsigned im_u16(const unsigned char *p) {
    return ((unsigned)p[0] << 8) | (unsigned)p[1];
}

/* ---------- lector de bits LSB (deflate) ---------- */

typedef struct {
    const unsigned char *d;
    int n, pos;
    unsigned bits;   /* acumulador */
    int nbits;       /* validos en bits */
    int mal;         /* 1 si se leyo mas alla */
} IMBR;

static void imbr_ini(IMBR *b, const unsigned char *d, int n) {
    b->d = d;
    b->n = n;
    b->pos = 0;
    b->bits = 0;
    b->nbits = 0;
    b->mal = 0;
}

static void imbr_mas(IMBR *b) {
    while (b->nbits <= 24) {
        if (b->pos >= b->n) {
            b->mal = 1;
            return;
        }
        b->bits |= (unsigned)b->d[b->pos++] << b->nbits;
        b->nbits += 8;
    }
}

/* asegura k bits (k<=15); 0 ok */
static int imbr_ver(IMBR *b, int k) {
    if (b->nbits < k) {
        imbr_mas(b);
        if (b->mal && b->nbits < k) return -1;
    }
    return 0;
}

static unsigned imbr_verbits(IMBR *b, int k) {
    return b->bits & (k >= 32 ? 0xFFFFFFFFu : ((1u << k) - 1u));
}

static void imbr_quita(IMBR *b, int k) {
    b->bits >>= k;
    b->nbits -= k;
}

/* ---------- Huffman generico (rapido 8 bits + arbol) ---------- */

#define IMH_MAXS 288
#define IMH_TNODOS 600

typedef struct {
    int rapido[256];            /* (len<<9)|sim, o -1 */
    int arbol[IMH_TNODOS * 2];  /* hijo0,hijo1; hoja = ~sim */
    int nodos;                  /* siguiente nodo libre (0 = raiz) */
} IMH;

/* revierte los 'len' bits bajos de c */
static unsigned im_rev(unsigned c, int len) {
    unsigned r = 0;
    int i;
    for (i = 0; i < len; i++) {
        r = (r << 1) | (c & 1u);
        c >>= 1;
    }
    return r;
}

/* lens[s] = longitud (0 = sin codigo). 0 ok. */
static int imh_construye(IMH *h, const unsigned char *lens, int ns) {
    int cuenta[16], i, len, cod = 0, prox[16], k;
    for (i = 0; i < 256; i++) h->rapido[i] = -1;
    for (i = 0; i < IMH_TNODOS * 2; i++) h->arbol[i] = -9999;
    h->nodos = 1;
    for (i = 0; i < 16; i++) cuenta[i] = 0;
    for (i = 0; i < ns; i++)
        if (lens[i] > 0 && lens[i] < 16) cuenta[lens[i]]++;
    for (len = 1; len < 16; len++) {
        prox[len] = cod;
        cod = (cod + cuenta[len]) << 1;
    }
    {   /* completez estilo puff: nunca sobre-suscrito */
        int izq = 1, ln;
        for (ln = 1; ln < 16; ln++) {
            izq <<= 1;
            izq -= cuenta[ln];
            if (izq < 0) return -1;
        }
    }
    for (i = 0; i < ns; i++) {
        int sim = i;
        unsigned c;
        len = lens[i];
        if (!len) continue;
        c = (unsigned)prox[len]++;
        c = im_rev(c, len);  /* LSB primero */
        if (len <= 8) {
            int paso = 1 << len, j;
            for (j = (int)c; j < 256; j += paso)
                h->rapido[j] = (len << 9) | sim;
        } else {
            /* inserta bit a bit (LSB primero) */
            int nodo = 0, j;
            for (j = 0; j < len; j++) {
                int bit = (int)((c >> j) & 1u), sig;
                if (j == len - 1) {
                    h->arbol[nodo * 2 + bit] = ~sim;
                    break;
                }
                sig = h->arbol[nodo * 2 + bit];
                if (sig == -9999) {
                    if (h->nodos >= IMH_TNODOS) return -1;
                    sig = h->nodos++;
                    h->arbol[nodo * 2 + bit] = sig;
                    h->arbol[sig * 2] = -9999;
                    h->arbol[sig * 2 + 1] = -9999;
                } else if (sig < 0) {
                    return -1;  /* prefijo de otro */
                }
                nodo = sig;
            }
        }
    }
    /* Sin inicializar raices ausentes: quedan -9999 y el camino
       lento las rechaza (incompleto solo vale si el flujo no
       usa esos prefijos). */
    (void)k;
    return 0;
}

/* decodifica un simbolo; -1 error */
static int imh_dec(IMBR *b, IMH *h) {
    unsigned x;
    int v;
    if (imbr_ver(b, 8)) {
        /* cola del stream: quedan <8 bits reales; se completa a 8
           con ceros (el relleno DEFLATE es a cero) y solo vale si el
           codigo cabe en los bits reales */
        int disp = b->nbits;
        if (disp <= 0) return -1;
        /* LSB primero: el padding a cero va por encima, sin desplazar */
        x = imbr_verbits(b, disp);
        v = h->rapido[x];
        if (v >= 0 && (v >> 9) <= disp) {
            imbr_quita(b, v >> 9);
            return v & 511;
        }
        return -1;
    }
    x = imbr_verbits(b, 8);
    v = h->rapido[x];
    if (v >= 0) {
        imbr_quita(b, v >> 9);
        return v & 511;
    }
    /* lento: camina el arbol */
    {
        int nodo = 0;
        for (;;) {
            int bit, sig;
            if (imbr_ver(b, 1)) return -1;
            bit = (int)imbr_verbits(b, 1);
            imbr_quita(b, 1);
            if (nodo < 0 || nodo >= IMH_TNODOS) return -1;
            sig = h->arbol[nodo * 2 + bit];
            if (sig == -9999) return -1;
            if (sig < 0) {
                int s = ~sig;
                if (s < 0 || s >= IMH_MAXS) return -1;
                return s;
            }
            nodo = sig;
        }
    }
}

/* ---------- inflate con callback (streaming) ----------
 * Ventana LZ de 32 KB: la salida se emite por trozos al callback sin
 * materializar el bufer completo (PNG desfiltra por filas). */
typedef int (*im_emite_fn)(void *ctx, const unsigned char *p, int n);
static unsigned char im_ventana[32768];
#define IM_EMITE(byte) do { \
        unsigned char _byv = (unsigned char)(byte); \
        if (o >= cap) return -1; \
        im_ventana[o & 32767] = _byv; \
        tampo[ntampo++] = _byv; \
        o++; \
        if (ntampo == (int)sizeof(tampo)) { \
            if (emite(ctx, tampo, ntampo) != 0) return -1; \
            ntampo = 0; \
        } \
    } while (0)


static const short IM_LBASE[29] = {
    3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
    35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
};
static const unsigned char IM_LEXT[29] = {
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
    3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
};
static const short IM_DBASE[30] = {
    1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
    257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145,
    8193, 12289, 16385, 24577
};
static const unsigned char IM_DEXT[30] = {
    0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
    7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
};

static int im_inflate_cb(const unsigned char *d, int n, int cap,
                         im_emite_fn emite, void *ctx) {
    IMBR b;
    int fin = 0, o = 0;
    IMH fijo_l = { { 0 } }, fijo_d = { { 0 } };
    unsigned char lf[288], df[32];
    int i;
    unsigned char tampo[2048];
    int ntampo = 0;
    /* tablas fijas (una vez) */
    for (i = 0; i < 288; i++)
        lf[i] = (unsigned char)(i < 144 ? 8 : i < 256 ? 9 :
                               i < 280 ? 7 : 8);
    for (i = 0; i < 32; i++) df[i] = 5;
    if (imh_construye(&fijo_l, lf, 288) ||
        imh_construye(&fijo_d, df, 32))
        return -1;
    imbr_ini(&b, d, n);
    while (!fin) {
        int tipo, ultimo;
        IMH *hl = 0, *hd = 0;
        IMH din_l = { { 0 } }, din_d = { { 0 } };
        if (imbr_ver(&b, 3)) return -1;
        ultimo = (int)imbr_verbits(&b, 1);
        imbr_quita(&b, 1);
        tipo = (int)imbr_verbits(&b, 2);
        imbr_quita(&b, 2);
        fin = ultimo;
        if (tipo == 0) {
            /* almacenado: alinea a byte (el lector pudo precargar
               bytes en el buffer de bits: retroceder) */
            int len, nlen;
            b.pos -= (b.nbits + 7) / 8;
            if (b.nbits % 8) b.pos++;
            b.bits = 0;
            b.nbits = 0;
            b.mal = 0;
            if (b.pos + 4 > b.n) return -1;
            len = b.d[b.pos] | (b.d[b.pos + 1] << 8);
            nlen = b.d[b.pos + 2] | (b.d[b.pos + 3] << 8);
            b.pos += 4;
            if ((len ^ nlen) != 0xFFFF) return -1;
            if (b.pos + len > b.n) return -1;
            for (i = 0; i < len; i++) IM_EMITE(b.d[b.pos++]);
            continue;
        }
        if (tipo == 1) {
            hl = &fijo_l;
            hd = &fijo_d;
        } else if (tipo == 2) {
            static const unsigned char ORD[19] = {
                16, 17, 18, 0, 8, 7, 9, 6, 10, 5,
                11, 4, 12, 3, 13, 2, 14, 1, 15
            };
            unsigned char lc[19], ll[288], dd[32], tmp[320];
            int hlit, hdist, hclen, k = 0;
            if (imbr_ver(&b, 14)) return -1;
            hlit = (int)imbr_verbits(&b, 5) + 257;
            imbr_quita(&b, 5);
            hdist = (int)imbr_verbits(&b, 5) + 1;
            imbr_quita(&b, 5);
            hclen = (int)imbr_verbits(&b, 4) + 4;
            imbr_quita(&b, 4);
            if (hlit > 288 || hdist > 32) return -1;
            for (i = 0; i < 19; i++) lc[i] = 0;
            for (i = 0; i < hclen; i++) {
                if (imbr_ver(&b, 3)) return -1;
                lc[ORD[i]] = (unsigned char)imbr_verbits(&b, 3);
                imbr_quita(&b, 3);
            }
            {
                IMH hc = { { 0 } };
                if (imh_construye(&hc, lc, 19)) return -1;
                while (k < hlit + hdist) {
                    int s = imh_dec(&b, &hc);
                    if (s < 0 || s > 18) return -1;
                    if (s < 16) {
                        if (k >= hlit + hdist) return -1;
                        tmp[k++] = (unsigned char)s;
                    } else {
                        int rep = 0, val = 0;
                        if (s == 16) {
                            if (!k || imbr_ver(&b, 2)) return -1;
                            rep = (int)imbr_verbits(&b, 2) + 3;
                            imbr_quita(&b, 2);
                            val = tmp[k - 1];
                        } else if (s == 17) {
                            if (imbr_ver(&b, 3)) return -1;
                            rep = (int)imbr_verbits(&b, 3) + 3;
                            imbr_quita(&b, 3);
                        } else {
                            if (imbr_ver(&b, 7)) return -1;
                            rep = (int)imbr_verbits(&b, 7) + 11;
                            imbr_quita(&b, 7);
                        }
                        if (k + rep > hlit + hdist) return -1;
                        while (rep--) tmp[k++] = (unsigned char)val;
                    }
                }
            }
            for (i = 0; i < hlit; i++) ll[i] = tmp[i];
            for (i = 0; i < hdist; i++) dd[i] = tmp[hlit + i];
            if (imh_construye(&din_l, ll, hlit) ||
                imh_construye(&din_d, dd, hdist))
                return -1;
            hl = &din_l;
            hd = &din_d;
        } else {
            return -1;
        }
        for (;;) {
            int s = imh_dec(&b, hl);
            if (s < 0) return -1;
            if (s < 256) {
                IM_EMITE(s);
            } else if (s == 256) {
                break;
            } else {
                int li = s - 257, di, lon, dis, k2;
                unsigned e;
                if (li < 0 || li > 28) return -1;
                lon = IM_LBASE[li];
                if (IM_LEXT[li]) {
                    if (imbr_ver(&b, IM_LEXT[li])) return -1;
                    e = imbr_verbits(&b, IM_LEXT[li]);
                    imbr_quita(&b, IM_LEXT[li]);
                    lon += (int)e;
                }
                di = imh_dec(&b, hd);
                if (di < 0 || di > 29) return -1;
                dis = IM_DBASE[di];
                if (IM_DEXT[di]) {
                    if (imbr_ver(&b, IM_DEXT[di])) return -1;
                    e = imbr_verbits(&b, IM_DEXT[di]);
                    imbr_quita(&b, IM_DEXT[di]);
                    dis += (int)e;
                }
                if (dis <= 0 || dis > o) return -1;
                for (k2 = 0; k2 < lon; k2++) {
                    unsigned char _by = im_ventana[(o - dis) & 32767];
                    IM_EMITE(_by);
                }
            }
        }
    }
    if (ntampo && emite(ctx, tampo, ntampo) != 0) return -1;
    return o;
}
#undef IM_EMITE

/* ---------- PNG ---------- */

static int im_paeth(int a, int b, int c) {
    int p = a + b - c, pa = p - a, pb = p - b, pc = p - c;
    if (pa < 0) pa = -pa;
    if (pb < 0) pb = -pb;
    if (pc < 0) pc = -pc;
    return pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
}

/* v2.5: PNG en streaming por filas: el inflate emite trozos y cada
 * fila (filtro + stride) se desfiltra y convierte al completarse,
 * sin bufer crudo fil*alto. El adler32 se acumula incremental. */
typedef struct {
    unsigned char *dst;
    unsigned char *prev;
    unsigned char *fila;
    int ancho, alto, stride, fil, tipo, prof, npal, ntrns, bppb;
    const unsigned char *pal, *trns;
    int y, en_fila, cont;
    unsigned ad_a, ad_m;
} IPNGF;

static int im_png_conv_fila(IPNGF *s, int y) {
    unsigned char *cur = s->fila + 1;
    int x;
    for (x = 0; x < s->ancho; x++) {
        int r = 0, g = 0, bb = 0, al = 255;
        if (s->tipo == 0) {
            if (s->prof == 16)
                r = g = bb = cur[x * 2];
            else if (s->prof == 8)
                r = g = bb = cur[x];
            else {
                int m = (1 << s->prof) - 1, v2;
                v2 = (cur[x * s->prof / 8] >>
                      (8 - s->prof - (x % (8 / s->prof)) * s->prof)) & m;
                r = g = bb = (v2 * 255) / m;
            }
        } else if (s->tipo == 2) {
            if (s->prof == 16) {
                r = cur[x * 6];
                g = cur[x * 6 + 2];
                bb = cur[x * 6 + 4];
            } else {
                r = cur[x * 3];
                g = cur[x * 3 + 1];
                bb = cur[x * 3 + 2];
            }
        } else if (s->tipo == 3) {
            int idx;
            if (s->prof == 8)
                idx = cur[x];
            else {
                int m = (1 << s->prof) - 1;
                idx = (cur[x * s->prof / 8] >>
                       (8 - s->prof -
                        (x % (8 / s->prof)) * s->prof)) & m;
            }
            if (idx >= s->npal) return -1;
            r = s->pal[idx * 3];
            g = s->pal[idx * 3 + 1];
            bb = s->pal[idx * 3 + 2];
            if (idx < s->ntrns) al = s->trns[idx];
        } else if (s->tipo == 4) {
            r = g = bb = cur[x * 2];
            al = cur[x * 2 + 1];
        } else {
            if (s->prof == 16) {
                r = cur[x * 8];
                g = cur[x * 8 + 2];
                bb = cur[x * 8 + 4];
                al = cur[x * 8 + 6];
            } else {
                r = cur[x * 4];
                g = cur[x * 4 + 1];
                bb = cur[x * 4 + 2];
                al = cur[x * 4 + 3];
            }
        }
        if (al != 255) {
            r = (al * r + (255 - al) * 255) / 255;
            g = (al * g + (255 - al) * 255) / 255;
            bb = (al * bb + (255 - al) * 255) / 255;
        }
        s->dst[(y * s->ancho + x) * 3] = (unsigned char)r;
        s->dst[(y * s->ancho + x) * 3 + 1] = (unsigned char)g;
        s->dst[(y * s->ancho + x) * 3 + 2] = (unsigned char)bb;
    }
    return 0;
}

static int im_png_emite(void *ctx, const unsigned char *p, int n) {
    IPNGF *s = (IPNGF *)ctx;
    int i;
    for (i = 0; i < n; i++) {
        s->ad_a += p[i];
        s->ad_m += s->ad_a;
        if ((++s->cont & 1023) == 1023) {
            s->ad_a %= 65521u;
            s->ad_m %= 65521u;
        }
        s->fila[s->en_fila++] = p[i];
        if (s->en_fila == s->fil) {
            unsigned char *cur = s->fila + 1;
            int ft = s->fila[0], xx;
            if (ft > 4) return -1;
            for (xx = 0; xx < s->stride; xx++) {
                int a = xx >= s->bppb ? cur[xx - s->bppb] : 0;
                int b2 = s->prev[xx];
                int c = xx >= s->bppb ? s->prev[xx - s->bppb] : 0;
                int v = cur[xx];
                if (ft == 1) v += a;
                else if (ft == 2) v += b2;
                else if (ft == 3) v += (a + b2) >> 1;
                else if (ft == 4) v += im_paeth(a, b2, c);
                cur[xx] = (unsigned char)(v & 0xFF);
            }
            for (xx = 0; xx < s->stride; xx++) s->prev[xx] = cur[xx];
            if (im_png_conv_fila(s, s->y) != 0) return -1;
            s->y++;
            s->en_fila = 0;
        }
    }
    return 0;
}

int imgdec_png(const unsigned char *d, int n, int maxpx,
               int *w, int *h, unsigned char **rgb) {
    static const unsigned char firma[8] = {
        137, 80, 78, 71, 13, 10, 26, 10
    };
    int i, pos = 8, ancho = 0, alto = 0, prof = 0, tipo = -1;
    int entrel = -1, idlen = 0, idcap = 0;
    unsigned char *idat = 0;
    unsigned char pal[256 * 3];
    unsigned char trns[256];
    int npal = 0, ntrns = 0;
    int stride, fil;
    *w = 0;
    *h = 0;
    *rgb = 0;
    if (!d || n < 8) return -1;
    for (i = 0; i < 8; i++)
        if (d[i] != firma[i]) return -1;
    for (i = 0; i < 256; i++) trns[i] = 255;
    while (pos + 8 <= n) {
        unsigned len = im_u32(d + pos);
        unsigned tp = im_u32(d + pos + 4);
        if (len > (unsigned)(n - pos - 12)) return -1;
        if (tp == 0x49484452u) {           /* IHDR */
            if (len != 13) return -1;
            ancho = (int)im_u32(d + pos + 8);
            alto = (int)im_u32(d + pos + 12);
            prof = d[pos + 16];
            tipo = d[pos + 17];
            entrel = d[pos + 20];
            if (ancho <= 0 || alto <= 0 || ancho > 4096 ||
                alto > 4096)
                return -1;
            if ((long)ancho * (long)alto > (long)maxpx) return -1;
            if (d[pos + 18] != 0 || d[pos + 19] != 0) return -1;
            if (entrel != 0) return -1;    /* sin Adam7 */
            if (!((tipo == 0 && (prof == 1 || prof == 2 ||
                                 prof == 4 || prof == 8 ||
                                 prof == 16)) ||
                  (tipo == 2 && (prof == 8 || prof == 16)) ||
                  (tipo == 3 && (prof == 1 || prof == 2 ||
                                 prof == 4 || prof == 8)) ||
                  (tipo == 4 && prof == 8) ||
                  (tipo == 6 && (prof == 8 || prof == 16))))
                return -1;
        } else if (tp == 0x504C5445u) {    /* PLTE */
            if (len > 768 || (len % 3)) return -1;
            for (i = 0; i < (int)len; i++)
                pal[i] = d[pos + 8 + i];
            npal = (int)len / 3;
        } else if (tp == 0x74524E53u) {    /* tRNS */
            if (tipo == 3) {
                if (len > 256) return -1;
                for (i = 0; i < (int)len; i++)
                    trns[i] = d[pos + 8 + i];
                ntrns = (int)len;
            }
            /* tipos 0/2: se ignoran (fondo blanco) */
        } else if (tp == 0x49444154u) {    /* IDAT */
            if (!idat) {
                idcap = (int)len + 16;
                if (idcap < 1024) idcap = 1024;
                idat = (unsigned char *)IMALLOC(idcap);
                if (!idat) return -1;
            } else if (idlen + (int)len > idcap) {
                int nc = idcap * 2 + (int)len;
                unsigned char *q;
                if (nc > (1 << 20)) {
                    IFREE(idat);
                    return -1;
                }
                q = (unsigned char *)IMALLOC(nc);
                if (!q) {
                    IFREE(idat);
                    return -1;
                }
                for (i = 0; i < idlen; i++) q[i] = idat[i];
                IFREE(idat);
                idat = q;
                idcap = nc;
            }
            for (i = 0; i < (int)len; i++)
                idat[idlen++] = d[pos + 8 + i];
        } else if (tp == 0x49454E44u) {    /* IEND */
            break;
        }
        pos += 12 + (int)len;
    }
    if (!ancho || !alto || tipo < 0 || !idat || !idlen) {
        if (idat) IFREE(idat);
        return -1;
    }
    if (tipo == 3 && !npal) {
        IFREE(idat);
        return -1;
    }
    /* bytes de muestra por fila */
    {
        int bpp;  /* bits por pixel */
        if (tipo == 0) bpp = prof;
        else if (tipo == 2) bpp = prof * 3;
        else if (tipo == 3) bpp = prof;
        else if (tipo == 4) bpp = prof * 2;
        else bpp = prof * 4;
        stride = (ancho * bpp + 7) / 8;
    }
    fil = stride + 1;
    if ((long)fil * (long)alto > (1 << 24)) {
        IFREE(idat);
        return -1;
    }
    /* zlib: cabecera de 2 + datos + adler32; inflate en streaming */
    if (idlen < 6) {
        IFREE(idat);
        return -1;
    }
    {
        IPNGF st;
        int rc, bpp;
        unsigned ad;
        if (tipo == 0) bpp = prof;
        else if (tipo == 2) bpp = prof * 3;
        else if (tipo == 3) bpp = prof;
        else if (tipo == 4) bpp = prof * 2;
        else bpp = prof * 4;
        st.bppb = (bpp + 7) / 8;
        if (st.bppb < 1) st.bppb = 1;
        st.dst = (unsigned char *)IMALLOC((unsigned)(ancho * alto * 3));
        st.prev = (unsigned char *)IMALLOC(stride > 0 ? stride : 1);
        st.fila = (unsigned char *)IMALLOC((unsigned)fil);
        if (!st.dst || !st.prev || !st.fila) {
            if (st.dst) IFREE(st.dst);
            if (st.prev) IFREE(st.prev);
            if (st.fila) IFREE(st.fila);
            IFREE(idat);
            return -1;
        }
        st.ancho = ancho; st.alto = alto; st.stride = stride;
        st.fil = fil; st.tipo = tipo; st.prof = prof;
        st.npal = npal; st.ntrns = ntrns;
        st.pal = pal; st.trns = trns;
        st.y = 0; st.en_fila = 0; st.cont = 0;
        st.ad_a = 1; st.ad_m = 0;
        for (i = 0; i < stride; i++) st.prev[i] = 0;
        rc = im_inflate_cb(idat + 2, idlen - 6, fil * alto,
                           im_png_emite, &st);
        ad = ((unsigned)idat[idlen - 4] << 24) |
             ((unsigned)idat[idlen - 3] << 16) |
             ((unsigned)idat[idlen - 2] << 8) |
             (unsigned)idat[idlen - 1];
        if (rc != fil * alto || st.y != alto ||
            ad != (((st.ad_m % 65521u) << 16) | (st.ad_a % 65521u))) {
            IFREE(st.dst);
            IFREE(st.prev);
            IFREE(st.fila);
            IFREE(idat);
            return -1;
        }
        IFREE(st.prev);
        IFREE(st.fila);
        IFREE(idat);
        *w = ancho;
        *h = alto;
        *rgb = st.dst;
        return 0;
    }
}

/* ---------- JPEG baseline ---------- */

/* T[x][u] = round(a(u)*cos((2x+1)*u*pi/16)*512), a(0)=1/sqrt2 */
static const short IM_T[64] = {
    362, 502, 473, 426, 362, 284, 196, 100,
    362, 426, 196, -100, -362, -502, -473, -284,
    362, 284, -196, -502, -362, 100, 473, 426,
    362, 100, -473, -284, 362, 426, -196, -502,
    362, -100, -473, 284, 362, -426, -196, 502,
    362, -284, -196, 502, -362, -100, 473, -426,
    362, -426, 196, 100, -362, 502, -473, 284,
    362, -502, 473, -426, 362, -284, 196, -100
};

static const unsigned char IM_ZZ[64] = {
    0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5,
    12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63
};

/* lector MSB con relleno FF00 */
typedef struct {
    const unsigned char *d;
    int n, pos;
    unsigned bitbuf;
    int nbits;
    int marca;   /* -1 o byte tras FF */
} IJBR;

static void ijbr_ini(IJBR *b, const unsigned char *d, int n, int pos) {
    b->d = d;
    b->n = n;
    b->pos = pos;
    b->bitbuf = 0;
    b->nbits = 0;
    b->marca = -1;
}

static int ijbr_mas(IJBR *b) {
    while (b->nbits <= 24) {
        unsigned c;
        if (b->pos >= b->n) return -1;
        c = b->d[b->pos++];
        if (c == 0xFF) {
            unsigned e;
            if (b->pos >= b->n) {
                b->pos--;
                return -1;
            }
            e = b->d[b->pos];
            if (e == 0x00) {
                b->pos++;
            } else if (e == 0xFF) {
                continue;  /* byte de relleno */
            } else {
                b->marca = (int)e;
                b->pos--;
                return -1;
            }
        }
        b->bitbuf = (b->bitbuf << 8) | (c & 0xFFu);
        b->nbits += 8;
    }
    return 0;
}

static int ijbr_ver(IJBR *b, int k) {
    /* mas puede parar en un marcador con bits validos en el
       bufer (p. ej. 2 bytes + EOI): solo importa si hay >= k. */
    if (b->nbits < k) ijbr_mas(b);
    return b->nbits < k ? -1 : 0;
}

static unsigned ijbr_verbits(IJBR *b, int k) {
    return (b->bitbuf >> (b->nbits - k)) & (k >= 32 ? 0xFFFFFFFFu :
           ((1u << k) - 1u));
}

static void ijbr_quita(IJBR *b, int k) {
    b->nbits -= k;
    if (b->nbits)
        b->bitbuf &= (b->nbits >= 32 ? 0xFFFFFFFFu :
                      ((1u << b->nbits) - 1u));
    else
        b->bitbuf = 0;
}

/* Huffman MSB: rapido 8 bits + arbol */
typedef struct {
    int rapido[256];
    int arbol[600 * 2];
    int nodos;
    int valido;
} IJH;

static int ijh_construye(IJH *h, const unsigned char *cnt,
                         const unsigned char *sim, int nsim) {
    int i, len, cod = 0, k = 0;
    for (i = 0; i < 256; i++) h->rapido[i] = -1;
    for (i = 0; i < 600 * 2; i++) h->arbol[i] = -9999;
    h->nodos = 1;
    h->valido = 0;
    {   /* nunca sobre-suscrito (incompleto vale) */
        int izq = 1, ln;
        for (ln = 0; ln < 16; ln++) {
            izq <<= 1;
            izq -= cnt[ln];
            if (izq < 0) return -1;
        }
    }
    for (len = 1; len <= 16; len++) {
        int j;
        for (j = 0; j < cnt[len - 1]; j++) {
            int s;
            if (k >= nsim) return -1;
            s = sim[k++];
            if (len <= 8) {
                int paso = 1 << (8 - len), q;
                for (q = cod << (8 - len);
                     q < (cod << (8 - len)) + paso; q++)
                    h->rapido[q] = (len << 9) | s;
            } else {
                int nodo = 0, m;
                for (m = 0; m < len; m++) {
                    int bit = (cod >> (len - 1 - m)) & 1, sig;
                    if (m == len - 1) {
                        if (h->arbol[nodo * 2 + bit] != -9999)
                            return -1;
                        h->arbol[nodo * 2 + bit] = ~s;
                        break;
                    }
                    sig = h->arbol[nodo * 2 + bit];
                    if (sig == -9999) {
                        if (h->nodos >= 600) return -1;
                        sig = h->nodos++;
                        h->arbol[nodo * 2 + bit] = sig;
                        h->arbol[sig * 2] = -9999;
                        h->arbol[sig * 2 + 1] = -9999;
                    } else if (sig < 0) {
                        return -1;
                    }
                    nodo = sig;
                }
            }
            cod++;
        }
        cod <<= 1;  /* sin tope aqui: el pre-chequeo puff ya cubre */
    }
    h->valido = 1;
    return 0;
}

static int ijh_dec(IJBR *b, IJH *h) {
    unsigned x;
    int v, disp;
    if (!h->valido) return -1;
    /* al final del barrido puede haber < 8 bits (p. ej. EOB de 4
       + relleno a 1 + EOI): JPEG rellena con 1, asi que se
       completa a 8 con unos y solo vale si el codigo cabe en
       los bits reales. */
    disp = 0;
    if (b->nbits < 8) ijbr_mas(b);
    disp = b->nbits < 8 ? b->nbits : 8;
    if (!disp) return -1;
    x = ijbr_verbits(b, disp);
    x = (x << (8 - disp)) | (disp >= 8 ? 0u : ((1u << (8 - disp)) - 1u));
    v = h->rapido[x];
    if (v >= 0 && (v >> 9) <= disp) {
        ijbr_quita(b, v >> 9);
        return v & 511;
    }
    if (disp < 8) return -1;  /* codigo partido por el final */
    {
        int nodo = 0;
        for (;;) {
            int bit, sig;
            if (ijbr_ver(b, 1)) return -1;
            bit = (int)ijbr_verbits(b, 1);
            ijbr_quita(b, 1);
            if (nodo < 0 || nodo >= 600) return -1;
            sig = h->arbol[nodo * 2 + bit];
            if (sig == -9999) return -1;
            if (sig < 0) return ~sig;
            nodo = sig;
        }
    }
}

static int ij_recibe(IJBR *b, int s) {
    unsigned v;
    if (!s) return 0;
    if (s > 16 || ijbr_ver(b, s)) return 0x80000000;
    v = ijbr_verbits(b, s);
    ijbr_quita(b, s);
    if (v < (1u << (s - 1)))
        return (int)v - (int)((1u << s) - 1u);
    return (int)v;
}

/* IDCT 1D entera: sal[x] = (sum F*IM_T)/1024 con redondeo */
static void ij_idct1(const int *ent, int *sal) {
    int x, u;
    for (x = 0; x < 8; x++) {
        long s = 0;
        for (u = 0; u < 8; u++)
            s += (long)ent[u] * (long)IM_T[x * 8 + u];
        sal[x] = (int)((s >= 0 ? (s + 512) : (s - 512)) / 1024);
    }
}

/* ---------- JPEG progresivo (SOF2): barridos multiples ----------
 * dcc: DC inicial/refinamiento, ac en espectral y refinamiento
 * sucesivo con EOBRUN. Los coeficientes cuantizados se guardan por
 * componente; con reduccion de salida (esc>1) solo la baja
 * frecuencia (primeros K en zigzag) + mapa de bits de no-cero para
 * consumir bien los bits de refinamiento de las posiciones
 * descartadas. Presupuesto de almacenamiento ~1.5 MB. */
typedef struct {
    short *coef;                 /* [bloques][K] en orden zigzag */
    unsigned long long *mapa;    /* K<64: bit k = coeficiente k != 0 */
    int bw, bh, K;
} IJC;

static int ij_cnzs(const IJC *c, int blk, int k) {
    if (k < c->K) return c->coef[blk * c->K + k] != 0;
    return (int)((c->mapa[blk] >> k) & 1ULL);
}

static void ij_setnv(IJC *c, int blk, int k, int v) {
    if (k < c->K) c->coef[blk * c->K + k] = (short)v;
    if (c->mapa && v) c->mapa[blk] |= (1ULL << k);
}

static void ij_refina1(IJC *c, int blk, int k, int bit, int p1) {
    short *cp;
    if (!bit || k >= c->K) return;
    cp = &c->coef[blk * c->K + k];
    if ((*cp & p1) == 0) *cp = (short)(*cp + (*cp >= 0 ? p1 : -p1));
}

static int ij_recibe_raw(IJBR *b, int s) {
    unsigned v;
    if (!s) return 0;
    if (s > 16 || ijbr_ver(b, s)) return (int)0x80000000;
    v = ijbr_verbits(b, s);
    ijbr_quita(b, s);
    return (int)v;
}

static int ij_bit(IJBR *b) {
    int bit;
    if (ijbr_ver(b, 1)) return -1;
    bit = (int)ijbr_verbits(b, 1);
    ijbr_quita(b, 1);
    return bit;
}

/* posicion del FF de la proxima marca tras un barrido */
static int ij_pos_marca(IJBR *br) {
    int p;
    if (br->marca >= 0) return br->pos;
    p = br->pos - br->nbits / 8;
    if (p < 0) p = 0;
    while (p + 1 < br->n) {
        if (br->d[p] == 0xFF && br->d[p + 1] != 0x00 &&
            br->d[p + 1] != 0xFF)
            return p;
        p++;
    }
    return -1;
}

static int ij_rst_sinc(IJBR *br, int esp) {
    int p = ij_pos_marca(br), q;
    if (p < 0) return -1;
    q = p + 1;
    while (q < br->n && br->d[q] == 0xFF) q++;
    if (q >= br->n || br->d[q] != esp) return -1;
    br->pos = q + 1;
    br->nbits = 0;
    br->bitbuf = 0;
    br->marca = -1;
    return 0;
}

static int ij_dc_primero(IJBR *br, IJH *hd, IJC *c, int blk, int Al,
                         int *pred) {
    int s = ijh_dec(br, hd), v = 0;
    if (s < 0 || s > 11) {
        return -1;
    }
    if (s) {
        v = ij_recibe(br, s);
        if (v == (int)0x80000000) return -1;
    }
    *pred += v << Al;
    c->coef[blk * c->K] =
        (short)(*pred > 32767 ? 32767 : *pred < -32767 ? -32767 : *pred);
    if (c->mapa && *pred) c->mapa[blk] |= 1ULL;
    return 0;
}

static int ij_dc_refino(IJBR *br, IJC *c, int blk, int Al) {
    int bit = ij_bit(br);
    if (bit < 0) return -1;
    if (bit) c->coef[blk * c->K] |= (short)(1 << Al);
    return 0;
}

static int ij_ac_primero(IJBR *br, IJH *ha, IJC *c, int blk, int Ss,
                         int Se, int Al, int *eobrun) {
    int k = Ss;
    if (*eobrun > 0) { (*eobrun)--; return 0; }
    while (k <= Se) {
        int rs = ijh_dec(br, ha), r, s, v;
        if (rs < 0) return -1;
        r = (rs >> 4) & 15;
        s = rs & 15;
        if (s == 0) {
            if (r < 15) {
                *eobrun = 1 << r;
                if (r) {
                    v = ij_recibe_raw(br, r);
                    if (v == (int)0x80000000) return -1;
                    *eobrun += v;
                }
                (*eobrun)--;
                return 0;
            }
            k += 16;
            continue;
        }
        if (s > 10) return -1;
        k += r;
        if (k > Se) return -1;
        v = ij_recibe(br, s);
        if (v == (int)0x80000000) return -1;
        ij_setnv(c, blk, k, v << Al);
        k++;
    }
    return 0;
}

static int ij_ac_refino(IJBR *br, IJH *ha, IJC *c, int blk, int Ss,
                        int Se, int Al, int *eobrun) {
    int p1 = 1 << Al, k = Ss;
    if (*eobrun == 0) {
        while (k <= Se) {
            int rs = ijh_dec(br, ha), r, s, quedan, nuevo = 0, nval = 0;
            if (rs < 0) return -1;
            r = (rs >> 4) & 15;
            s = rs & 15;
            if (s == 0) {
                if (r < 15) {
                    *eobrun = 1 << r;
                    if (r) {
                        int v = ij_recibe_raw(br, r);
                        if (v == (int)0x80000000) return -1;
                        *eobrun += v;
                    }
                    break;
                }
                quedan = 16;
            } else if (s == 1) {
                int bit = ij_bit(br);
                if (bit < 0) return -1;
                nval = bit ? p1 : -p1;
                nuevo = 1;
                quedan = r;
            } else
                return -1;
            while (k <= Se) {
                if (quedan == 0 && !nuevo)
                    break;   /* ZRL completo: sigue el proximo RS */
                if (ij_cnzs(c, blk, k)) {
                    int bit = ij_bit(br);
                    if (bit < 0) return -1;
                    ij_refina1(c, blk, k, bit, p1);
                    k++;
                } else if (quedan > 0) {
                    quedan--;
                    k++;
                } else {
                    if (nuevo) {
                        ij_setnv(c, blk, k, nval);
                        k++;
                    }
                    break;
                }
            }
        }
    }
    if (*eobrun > 0) (*eobrun)--;
    while (k <= Se) {
        if (ij_cnzs(c, blk, k)) {
            int bit = ij_bit(br);
            if (bit < 0) return -1;
            ij_refina1(c, blk, k, bit, p1);
        }
        k++;
    }
    return 0;
}

/* IDCT de un bloque ya des-cuantizado (raster) a px[64] */
static void ij_idct_bloque(const short *q, unsigned char *pxo, int *f1) {
    int kk, kk2, solo = 1;
    for (kk2 = 1; kk2 < 64; kk2++)
        if (q[kk2]) { solo = 0; break; }
    if (solo) {
        int v = (q[0] >= 0 ? (q[0] + 4) : (q[0] - 4)) / 8 + 128;
        if (v < 0) v = 0;
        if (v > 255) v = 255;
        for (kk2 = 0; kk2 < 64; kk2++) pxo[kk2] = (unsigned char)v;
        return;
    }
    for (kk2 = 0; kk2 < 8; kk2++) {
        int e2[8], s2[8], t;
        for (t = 0; t < 8; t++)
            e2[t] = q[kk2 * 8 + t];
        ij_idct1(e2, s2);
        for (t = 0; t < 8; t++)
            f1[kk2 * 8 + t] = s2[t];
    }
    for (kk2 = 0; kk2 < 8; kk2++) {
        int e2[8], s2[8], t;
        for (t = 0; t < 8; t++)
            e2[t] = f1[t * 8 + kk2];
        ij_idct1(e2, s2);
        for (t = 0; t < 8; t++) {
            int w2 = s2[t] + 128;
            if (w2 < 0) w2 = 0;
            if (w2 > 255) w2 = 255;
            pxo[t * 8 + kk2] = (unsigned char)w2;
        }
    }
    (void)kk;
}

static int imgdec_jpg_prog(const unsigned char *d, int n, int maxpx,
                           int *w, int *h, unsigned char **rgb) {
    int pos = 2, ancho = 0, alto = 0, ncomp = 0;
    int maxH = 0, maxV = 0, ri = 0;
    int qtab[4][64], qok[4] = { 0, 0, 0, 0 };
    static IJH hdc[4], hac[4];
    int dcok[4] = { 0, 0, 0, 0 }, acok[4] = { 0, 0, 0, 0 };
    int cid[3], cH[3], cV[3], cTq[3], i, k;
    IJC comp[3];
    int esc = 1, outw = 0, outh = 0, K = 64, totb = 0;
    unsigned char *sal = 0, *px = 0;
    int *f1 = 0;
    short *qr = 0;
    int nmcu_w = 0, nmcu_h = 0, mx, my;
    int nbarr = 0;
    for (i = 0; i < 4; i++) { hdc[i].valido = 0; hac[i].valido = 0; }
    for (i = 0; i < 3; i++) {
        comp[i].coef = 0; comp[i].mapa = 0;
        comp[i].bw = comp[i].bh = comp[i].K = 0;
    }
    *w = 0; *h = 0; *rgb = 0;
    if (!d || n < 4 || d[0] != 0xFF || d[1] != 0xD8) return -1;
    while (pos + 2 <= n) {
        unsigned m, len;
        if (d[pos] != 0xFF) goto mal;
        m = d[pos + 1];
        pos += 2;
        while (m == 0xFF) {
            if (pos >= n) goto mal;
            m = d[pos++];
        }
        if (m == 0xD9) break;            /* EOI */
        if (m == 0xDA) {                 /* SOS */
            int nscan, sc_comp[3], sc_td[3], sc_ta[3];
            int Ss, Se, Ah, Al, sos_pos, ci;
            IJBR br;
            if (pos + 2 > n) goto mal;
            len = im_u16(d + pos);
            if (len < 8 || pos + (int)len > n) goto mal;
            nscan = d[pos + 2];
            if (nscan < 1 || nscan > 3 ||
                len != (unsigned)(6 + 2 * nscan))
                goto mal;
            Ss = d[pos + 3 + 2 * nscan];
            Se = d[pos + 4 + 2 * nscan];
            Ah = (d[pos + 5 + 2 * nscan] >> 4) & 15;
            Al = d[pos + 5 + 2 * nscan] & 15;
            for (i = 0; i < nscan; i++) {
                int cs = d[pos + 3 + 2 * i], ta = d[pos + 4 + 2 * i];
                sc_comp[i] = -1;
                for (k = 0; k < ncomp; k++)
                    if (cid[k] == cs) sc_comp[i] = k;
                if (sc_comp[i] < 0) goto mal;
                sc_td[i] = (ta >> 4) & 15;
                sc_ta[i] = ta & 15;
                if (sc_td[i] > 3 || sc_ta[i] > 3)
                    goto mal;
                /* la tabla solo hace falta si el barrido la usa:
                   DC inicial usa Td; AC (inicial o refinado) usa Ta */
                if (Ss == 0) {
                    if (!(d[pos + 5 + 2 * nscan] >> 4) &&
                        !dcok[sc_td[i]])
                        goto mal;
                } else if (!acok[sc_ta[i]])
                    goto mal;
            }
            if (Ss > Se || Se > 63 || Ah > 13 || Al > 13) goto mal;
            if (Ss == 0 && Se != 0) goto mal;
            if (nscan > 1 && !(Ss == 0 && Se == 0)) goto mal;
            if (ncomp == 1 && nscan > 1) goto mal;
            sos_pos = pos + (int)len;
            if (sos_pos < 0 || sos_pos > n) goto mal;
            if (!comp[0].coef) {
                /* primera pasada: rejilla, K y almacenamiento */
                long bytes;
                if (!ancho || !alto || !ncomp) goto mal;
                esc = 1;
                while (esc < 8 && (ancho + esc - 1) / esc > 640) esc *= 2;
                while (esc < 8 &&
                       (long)((ancho + esc - 1) / esc) *
                       ((alto + esc - 1) / esc) > 400000L)
                    esc *= 2;
                outw = (ancho + esc - 1) / esc;
                outh = (alto + esc - 1) / esc;
                K = esc == 1 ? 64 : esc == 2 ? 21 : esc == 4 ? 10 : 6;
                totb = 0;
                for (i = 0; i < ncomp; i++) {
                    int cw = (ancho * cH[i] + maxH - 1) / maxH;
                    int chh = (alto * cV[i] + maxV - 1) / maxV;
                    comp[i].bw = (cw + 7) / 8;
                    comp[i].bh = (chh + 7) / 8;
                    comp[i].K = K;
                    totb += comp[i].bw * comp[i].bh;
                }
                for (;;) {
                    bytes = (long)totb * (K * 2 + (K < 64 ? 8 : 0));
                    if (bytes <= 1500000L || K <= 4) break;
                    K = K == 64 ? 21 : K == 21 ? 16 : K == 16 ? 10 :
                        K == 10 ? 6 : 4;
                }
                if (bytes > 1500000L) goto mal;
                for (i = 0; i < ncomp; i++) {
                    int nb = comp[i].bw * comp[i].bh, q;
                    comp[i].K = K;
                    comp[i].coef = (short *)IMALLOC((unsigned)(nb * K * 2));
                    if (K < 64)
                        comp[i].mapa = (unsigned long long *)
                            IMALLOC((unsigned)(nb * 8));
                    if (!comp[i].coef || (K < 64 && !comp[i].mapa))
                        goto mal;
                    for (q = 0; q < nb * K; q++) comp[i].coef[q] = 0;
                    if (comp[i].mapa)
                        for (q = 0; q < nb; q++) comp[i].mapa[q] = 0;
                }
                nmcu_w = (ancho + 8 * maxH - 1) / (8 * maxH);
                nmcu_h = (alto + 8 * maxV - 1) / (8 * maxV);
            }
            ijbr_ini(&br, d, n, sos_pos);
            if (nscan == 1) {
                int c = sc_comp[0];
                int total = comp[c].bw * comp[c].bh, blk, pred = 0;
                int eobrun = 0, cnt = 0, esp = 0xD0;
                IJH *hd = &hdc[sc_td[0]], *ha = &hac[sc_ta[0]];
                for (blk = 0; blk < total; blk++) {
                    int rc2;
                    if (Ss == 0) {
                        if (Ah == 0)
                            rc2 = ij_dc_primero(&br, hd, &comp[c], blk,
                                                Al, &pred);
                        else
                            rc2 = ij_dc_refino(&br, &comp[c], blk, Al);
                    } else if (Ah == 0)
                        rc2 = ij_ac_primero(&br, ha, &comp[c], blk, Ss,
                                            Se, Al, &eobrun);
                    else
                        rc2 = ij_ac_refino(&br, ha, &comp[c], blk, Ss,
                                           Se, Al, &eobrun);
                    if (rc2) {
                        goto mal;
                    }
                    cnt++;
                    if (ri > 0 && (cnt % ri) == 0 && blk + 1 < total) {
                        if (ij_rst_sinc(&br, esp)) goto mal;
                        esp = 0xD0 + ((esp - 0xD0 + 1) & 7);
                        pred = 0;
                        eobrun = 0;
                    }
                }
            } else {
                int pred[3] = { 0, 0, 0 };
                int cnt = 0, esp = 0xD0;
                for (my = 0; my < nmcu_h; my++) {
                    for (mx = 0; mx < nmcu_w; mx++) {
                        for (ci = 0; ci < nscan; ci++) {
                            int c = sc_comp[ci], by, bx;
                            IJH *hd = &hdc[sc_td[ci]];
                            for (by = 0; by < cV[c]; by++)
                                for (bx = 0; bx < cH[c]; bx++) {
                                    int gx2 = mx * cH[c] + bx;
                                    int gy2 = my * cV[c] + by;
                                    int rc2;
                                    /* fuera de la rejilla propia:
                                       bloque de padding, se decodifica
                                       a un scratch y se descarta */
                                    static short ijs_scratch[64];
                                    IJC descartada;
                                    IJC *dest = &comp[c];
                                    int blk = gy2 * comp[c].bw + gx2;
                                    if (gx2 >= comp[c].bw ||
                                        gy2 >= comp[c].bh) {
                                        descartada.coef = ijs_scratch;
                                        descartada.mapa = 0;
                                        descartada.bw = 1;
                                        descartada.bh = 1;
                                        descartada.K = comp[c].K;
                                        dest = &descartada;
                                        blk = 0;
                                    }
                                    if (Ah == 0)
                                        rc2 = ij_dc_primero(&br, hd,
                                                            dest,
                                                            blk, Al,
                                                            &pred[c]);
                                    else
                                        rc2 = ij_dc_refino(&br,
                                                           dest,
                                                           blk, Al);
                                    if (rc2) {
                        goto mal;
                    }
                                }
                        }
                        cnt++;
                        if (ri > 0 && (cnt % ri) == 0 &&
                            (mx + 1 < nmcu_w || my + 1 < nmcu_h)) {
                            if (ij_rst_sinc(&br, esp)) goto mal;
                            esp = 0xD0 + ((esp - 0xD0 + 1) & 7);
                            pred[0] = pred[1] = pred[2] = 0;
                        }
                    }
                }
            }
            nbarr++;
            pos = ij_pos_marca(&br);
            if (pos < 0) break;   /* fin sin EOI: se rinde lo decodificado */
            continue;
        }
        if (m == 0xD0 || m == 0xD1 || m == 0xD2 || m == 0xD3 ||
            m == 0xD4 || m == 0xD5 || m == 0xD6 || m == 0xD7 ||
            m == 0x01)
            continue;  /* sin longitud */
        if (pos + 2 > n) goto mal;
        len = im_u16(d + pos);
        if (len < 2 || pos + (int)len > n) goto mal;
        if (m == 0xC2) {         /* SOF2 */
            int p = d[pos + 2];
            if (p != 8) goto mal;
            alto = (d[pos + 3] << 8) | d[pos + 4];
            ancho = (d[pos + 5] << 8) | d[pos + 6];
            ncomp = d[pos + 7];
            if (!ancho || !alto || ancho > 4096 || alto > 4096)
                goto mal;
            if ((long)ancho * (long)alto > (long)maxpx) goto mal;
            if (ncomp != 1 && ncomp != 3) goto mal;
            if (len != (unsigned)(8 + 3 * ncomp)) goto mal;
            maxH = maxV = 0;
            for (i = 0; i < ncomp; i++) {
                cid[i] = d[pos + 8 + 3 * i];
                cH[i] = (d[pos + 9 + 3 * i] >> 4) & 15;
                cV[i] = d[pos + 9 + 3 * i] & 15;
                cTq[i] = d[pos + 10 + 3 * i];
                if (cH[i] < 1 || cH[i] > 4 || cV[i] < 1 ||
                    cV[i] > 4 || cTq[i] > 3)
                    goto mal;
                if (!qok[cTq[i]]) goto mal;
                if (cH[i] > maxH) maxH = cH[i];
                if (cV[i] > maxV) maxV = cV[i];
            }
        } else if (m == 0xC4) {         /* DHT */
            int q = pos + 2, fin = pos + (int)len;
            while (q + 17 <= fin) {
                int tc = (d[q] >> 4) & 15, th = d[q] & 15;
                unsigned char cnt[16], sim[256];
                int ns2 = 0, t;
                if (tc > 1 || th > 3) goto mal;
                for (t = 0; t < 16; t++) {
                    cnt[t] = d[q + 1 + t];
                    ns2 += cnt[t];
                }
                if (ns2 > 256 || q + 17 + ns2 > fin) goto mal;
                for (t = 0; t < ns2; t++)
                    sim[t] = d[q + 17 + t];
                if (tc == 0) {
                    if (ijh_construye(&hdc[th], cnt, sim, ns2)) goto mal;
                    dcok[th] = 1;
                } else {
                    if (ijh_construye(&hac[th], cnt, sim, ns2)) goto mal;
                    acok[th] = 1;
                }
                q += 17 + ns2;
            }
        } else if (m == 0xDB) {        /* DQT */
            int q = pos + 2, fin = pos + (int)len;
            while (q + 65 <= fin) {
                int prec = (d[q] >> 4) & 15, tq = d[q] & 15;
                if (tq > 3) goto mal;
                if (prec == 0) {
                    for (k = 0; k < 64; k++)
                        qtab[tq][IM_ZZ[k]] = d[q + 1 + k];
                    q += 65;
                } else if (prec == 1) {
                    if (q + 129 > fin) goto mal;
                    for (k = 0; k < 64; k++)
                        qtab[tq][IM_ZZ[k]] = (d[q + 1 + 2 * k] << 8) |
                                            d[q + 2 + 2 * k];
                    q += 129;
                } else
                    goto mal;
                qok[tq] = 1;
            }
        } else if (m == 0xDD) {        /* DRI */
            if (len != 4) goto mal;
            ri = im_u16(d + pos + 2);
        }
        pos += (int)len;
    }
    if (!ancho || !alto || !ncomp || !nbarr || !comp[0].coef) goto mal;
    sal = (unsigned char *)IMALLOC((unsigned)(outw * outh * 3));
    px = (unsigned char *)IMALLOC(16 * 64);
    qr = (short *)IMALLOC(64 * 2);
    f1 = (int *)IMALLOC(64 * 4);
    if (!sal || !px || !qr || !f1) goto mal;
    /* salida: misma conversion que baseline, desde los coeficientes */
    for (my = 0; my < nmcu_h; my++) {
        for (mx = 0; mx < nmcu_w; mx++) {
            int boff = 0, ci;
            unsigned char tpx[16 * 16 * 3];
            int tw = 8 * maxH, th = 8 * maxV;
            for (ci = 0; ci < ncomp; ci++) {
                int by, bx;
                for (by = 0; by < cV[ci]; by++)
                    for (bx = 0; bx < cH[ci]; bx++) {
                        int blk = (my * cV[ci] + by) * comp[ci].bw +
                                  (mx * cH[ci] + bx);
                        int kk;
                        int en_rango = (mx * cH[ci] + bx < comp[ci].bw &&
                                        my * cV[ci] + by < comp[ci].bh);
                        for (kk = 0; kk < 64; kk++) {
                            int zz = IM_ZZ[kk], v = 0;
                            if (en_rango && kk < K) {
                                v = comp[ci].coef[blk * K + kk] *
                                    qtab[cTq[ci]][zz];
                                if (v > 32767) v = 32767;
                                if (v < -32767) v = -32767;
                            }
                            qr[zz] = (short)v;
                        }
                        ij_idct_bloque(qr, px + boff * 64, f1);
                        boff++;
                    }
            }
            {
                int yy, xx;
                for (yy = 0; yy < 8 * maxV; yy++) {
                    for (xx = 0; xx < 8 * maxH; xx++) {
                        int gx = mx * 8 * maxH + xx;
                        int gy = my * 8 * maxV + yy;
                        int yv, cb, cr, r2, g2, b2;
                        if (gx >= ancho || gy >= alto)
                            continue;
                        if (ncomp == 1) {
                            int cc = 0;
                            int bl = (yy / 8) * cH[cc] + (xx / 8);
                            int v = px[bl * 64 + (yy % 8) * 8 +
                                       (xx % 8)];
                            tpx[(yy * tw + xx) * 3] = (unsigned char)v;
                            tpx[(yy * tw + xx) * 3 + 1] =
                                (unsigned char)v;
                            tpx[(yy * tw + xx) * 3 + 2] =
                                (unsigned char)v;
                        } else {
                            int c0 = 0, c1 = 1, c2 = 2;
                            int cx0 = xx * cH[c0] / maxH;
                            int cy0 = yy * cV[c0] / maxV;
                            int cx1 = xx * cH[c1] / maxH;
                            int cy1 = yy * cV[c1] / maxV;
                            int cx2 = xx * cH[c2] / maxH;
                            int cy2 = yy * cV[c2] / maxV;
                            int nbx0 = cH[c0] * cV[c0];
                            int base1 = nbx0, base2;
                            int bb0, bb1, bb2;
                            bb0 = (cy0 / 8) * cH[c0] + (cx0 / 8);
                            base2 = base1 + cH[c1] * cV[c1];
                            bb1 = (cy1 / 8) * cH[c1] + (cx1 / 8);
                            bb2 = (cy2 / 8) * cH[c2] + (cx2 / 8);
                            yv = px[(bb0) * 64 + (cy0 % 8) * 8 +
                                    (cx0 % 8)];
                            cb = px[(base1 + bb1) * 64 +
                                    (cy1 % 8) * 8 + (cx1 % 8)];
                            cr = px[(base2 + bb2) * 64 +
                                    (cy2 % 8) * 8 + (cx2 % 8)];
                            {
                                int tcb = cb - 128;
                                int tcr = cr - 128;
                                r2 = yv + (1436 * tcr +
                                           (tcr >= 0 ? 512 : -512)) / 1024;
                                g2 = yv - (352 * tcb +
                                           (tcb >= 0 ? 512 : -512)) / 1024 -
                                      (731 * tcr +
                                       (tcr >= 0 ? 512 : -512)) / 1024;
                                b2 = yv + (1814 * tcb +
                                           (tcb >= 0 ? 512 : -512)) / 1024;
                                if (r2 < 0) r2 = 0;
                                if (r2 > 255) r2 = 255;
                                if (g2 < 0) g2 = 0;
                                if (g2 > 255) g2 = 255;
                                if (b2 < 0) b2 = 0;
                                if (b2 > 255) b2 = 255;
                                tpx[(yy * tw + xx) * 3] =
                                    (unsigned char)r2;
                                tpx[(yy * tw + xx) * 3 + 1] =
                                    (unsigned char)g2;
                                tpx[(yy * tw + xx) * 3 + 2] =
                                    (unsigned char)b2;
                            }
                        }
                    }
                }
                {
                    int ox0 = (mx * tw) / esc;
                    int oy0 = (my * th) / esc;
                    int ox1 = (mx * tw + tw) / esc;
                    int oy1 = (my * th + th) / esc;
                    int ox, oy, dx, dy;
                    if (ox1 > outw) ox1 = outw;
                    if (oy1 > outh) oy1 = outh;
                    for (oy = oy0; oy < oy1; oy++) {
                        for (ox = ox0; ox < ox1; ox++) {
                            long sr = 0, sg = 0, sb = 0;
                            int cnt = 0;
                            unsigned char *q =
                                sal + (oy * outw + ox) * 3;
                            for (dy = 0; dy < esc; dy++) {
                                int sy = oy * esc + dy;
                                int tyy = sy - my * th;
                                if (sy >= alto || tyy < 0 ||
                                    tyy >= th)
                                    continue;
                                for (dx = 0; dx < esc; dx++) {
                                    int sx = ox * esc + dx;
                                    int txx = sx - mx * tw;
                                    const unsigned char *pp;
                                    if (sx >= ancho || txx < 0 ||
                                        txx >= tw)
                                        continue;
                                    pp = tpx + (tyy * tw + txx) * 3;
                                    sr += pp[0];
                                    sg += pp[1];
                                    sb += pp[2];
                                    cnt++;
                                }
                            }
                            if (cnt > 0) {
                                q[0] = (unsigned char)(sr / cnt);
                                q[1] = (unsigned char)(sg / cnt);
                                q[2] = (unsigned char)(sb / cnt);
                            }
                        }
                    }
                }
            }
        }
    }
    for (i = 0; i < ncomp; i++) {
        if (comp[i].coef) IFREE(comp[i].coef);
        if (comp[i].mapa) IFREE(comp[i].mapa);
    }
    IFREE(px);
    IFREE(qr);
    IFREE(f1);
    *w = outw;
    *h = outh;
    *rgb = sal;
    return 0;
mal:
    for (i = 0; i < ncomp; i++) {
        if (comp[i].coef) IFREE(comp[i].coef);
        if (comp[i].mapa) IFREE(comp[i].mapa);
    }
    if (sal) IFREE(sal);
    if (px) IFREE(px);
    if (qr) IFREE(qr);
    if (f1) IFREE(f1);
    return -1;
}

int imgdec_jpg(const unsigned char *d, int n, int maxpx,
               int *w, int *h, unsigned char **rgb) {
    int pos = 0, ancho = 0, alto = 0, ncomp = 0;
    int maxH = 0, maxV = 0, ri = 0;
    int qtab[4][64], qok[4] = { 0, 0, 0, 0 };
    /* ~46 KB de tablas: a estatico (la pila de usuario son 128 KB
       y el layout ya anida hondo). Se reconstruyen por llamada. */
    static IJH hdc[4], hac[4];
    int dcok[4] = { 0, 0, 0, 0 }, acok[4] = { 0, 0, 0, 0 };
    int cid[3], cH[3], cV[3], cTq[3], i, k;
    int nscan = 0, sc_comp[3], sc_td[3], sc_ta[3];
    int sos_pos = -1;
    unsigned char *sal = 0;
    IJBR br;
    short *qb = 0;
    unsigned char *px = 0;
    int *f1 = 0, *f2 = 0;
    int nmcu_w, nmcu_h, mx, my, nmcu = 0;
    int pred[3] = { 0, 0, 0 };
    int esc = 1, outw = 0, outh = 0;   /* v2.5: reduccion de salida */
    for (i = 0; i < 4; i++) {
        hdc[i].valido = 0;
        hac[i].valido = 0;
    }
    *w = 0;
    *h = 0;
    *rgb = 0;
    if (!d || n < 4 || d[0] != 0xFF || d[1] != 0xD8) return -1;
    pos = 2;
    /* cabeceras */
    while (pos + 4 <= n) {
        unsigned m, len;
        if (d[pos] != 0xFF) return -1;
        m = d[pos + 1];
        pos += 2;
        while (m == 0xFF) {  /* relleno */
            if (pos >= n) return -1;
            m = d[pos++];
        }
        if (m == 0xD9) break;            /* EOI */
        if (m == 0xDA) {                 /* SOS */
            if (pos + 2 > n) return -1;
            len = im_u16(d + pos);
            if (len < 8 || pos + (int)len > n) return -1;
            nscan = d[pos + 2];
            if (nscan < 1 || nscan > 3 ||
                len != (unsigned)(6 + 2 * nscan)) return -1;
            for (i = 0; i < nscan; i++) {
                int cs = d[pos + 3 + 2 * i], ta = d[pos + 4 + 2 * i];
                int f;
                sc_comp[i] = -1;
                for (f = 0; f < ncomp; f++)
                    if (cid[f] == cs) sc_comp[i] = f;
                if (sc_comp[i] < 0) return -1;
                sc_td[i] = (ta >> 4) & 15;
                sc_ta[i] = ta & 15;
                if (sc_td[i] > 3 || sc_ta[i] > 3 ||
                    !dcok[sc_td[i]] || !acok[sc_ta[i]])
                    return -1;
            }
            if (d[pos + 3 + 2 * nscan] != 0 ||
                d[pos + 4 + 2 * nscan] != 63 ||
                d[pos + 5 + 2 * nscan] != 0)
                return -1;  /* solo espectral completo */
            sos_pos = pos + (int)len;
            if (sos_pos < 0 || sos_pos > n) return -1;
            break;  /* un solo barrido (documentado) */
        }
        if (m == 0xD0 || m == 0xD1 || m == 0xD2 || m == 0xD3 ||
            m == 0xD4 || m == 0xD5 || m == 0xD6 || m == 0xD7 ||
            m == 0x01)
            continue;  /* sin longitud */
        if (pos + 2 > n) return -1;
        len = im_u16(d + pos);
        if (len < 2 || pos + (int)len > n) return -1;
        if (m == 0xC0 || m == 0xC1) {    /* SOF0/C1 8 bits */
            int p = d[pos + 2];
            if (p != 8) return -1;
            alto = (d[pos + 3] << 8) | d[pos + 4];
            ancho = (d[pos + 5] << 8) | d[pos + 6];
            ncomp = d[pos + 7];
            if (!ancho || !alto || ancho > 4096 || alto > 4096)
                return -1;
            if ((long)ancho * (long)alto > (long)maxpx) return -1;
            if (ncomp != 1 && ncomp != 3) return -1;
            if (len != (unsigned)(8 + 3 * ncomp)) return -1;
            maxH = maxV = 0;
            for (i = 0; i < ncomp; i++) {
                cid[i] = d[pos + 8 + 3 * i];
                cH[i] = (d[pos + 9 + 3 * i] >> 4) & 15;
                cV[i] = d[pos + 9 + 3 * i] & 15;
                cTq[i] = d[pos + 10 + 3 * i];
                if (cH[i] < 1 || cH[i] > 4 || cV[i] < 1 ||
                    cV[i] > 4 || cTq[i] > 3)
                    return -1;
                if (!qok[cTq[i]]) return -1;
                if (cH[i] > maxH) maxH = cH[i];
                if (cV[i] > maxV) maxV = cV[i];
            }
        } else if (m == 0xC2) {
            /* v2.5: progresivo (SOF2) con decodificador propio */
            return imgdec_jpg_prog(d, n, maxpx, w, h, rgb);
        } else if (m == 0xC4) {         /* DHT */
            int q = pos + 2, fin = pos + (int)len;
            while (q + 17 <= fin) {
                int tc = (d[q] >> 4) & 15, th = d[q] & 15;
                unsigned char cnt[16], sim[256];
                int ns2 = 0, t;
                if (tc > 1 || th > 3) return -1;
                for (t = 0; t < 16; t++) {
                    cnt[t] = d[q + 1 + t];
                    ns2 += cnt[t];
                }
                if (ns2 > 256 || q + 17 + ns2 > fin) return -1;
                for (t = 0; t < ns2; t++)
                    sim[t] = d[q + 17 + t];
                if (tc == 0) {
                    if (ijh_construye(&hdc[th], cnt, sim, ns2))
                        return -1;
                    dcok[th] = 1;
                } else {
                    if (ijh_construye(&hac[th], cnt, sim, ns2))
                        return -1;
                    acok[th] = 1;
                }
                q += 17 + ns2;
            }
        } else if (m == 0xDB) {        /* DQT */
            int q = pos + 2, fin = pos + (int)len;
            while (q + 65 <= fin) {
                int prec = (d[q] >> 4) & 15, tq = d[q] & 15;
                if (tq > 3) return -1;
                if (prec == 0) {
                    for (k = 0; k < 64; k++)
                        qtab[tq][IM_ZZ[k]] = d[q + 1 + k];
                    q += 65;
                } else if (prec == 1) {
                    if (q + 129 > fin) return -1;
                    for (k = 0; k < 64; k++)
                        qtab[tq][IM_ZZ[k]] = (d[q + 1 + 2 * k] << 8) |
                                            d[q + 2 + 2 * k];
                    q += 129;
                } else {
                    return -1;
                }
                qok[tq] = 1;
            }
        } else if (m == 0xDD) {        /* DRI */
            if (len != 4) return -1;
            ri = im_u16(d + pos + 2);
        }
        /* APPn/COM/DNL/otros: se saltan */
        pos += (int)len;
    }
    if (!ancho || !alto || !ncomp || sos_pos < 0 || !nscan)
        return -1;
    /* v2.5: salida reducida (factor potencia de dos) para que una
       foto real quepa en el heap de usuario (~1.9MB): ancho<=640 y
       <=400k px de salida; la entrada llega a maxpx del llamador. */
    esc = 1;
    while (esc < 8 && (ancho + esc - 1) / esc > 640) esc *= 2;
    while (esc < 8 &&
           (long)((ancho + esc - 1) / esc) *
           ((alto + esc - 1) / esc) > 400000L)
        esc *= 2;
    outw = (ancho + esc - 1) / esc;
    outh = (alto + esc - 1) / esc;
    /* solo un barrido: tras los datos debe venir EOI (u otra
       marca que no sea SOS) */
    nmcu_w = (ancho + 8 * maxH - 1) / (8 * maxH);
    nmcu_h = (alto + 8 * maxV - 1) / (8 * maxV);
    sal = (unsigned char *)IMALLOC((unsigned)(outw * outh * 3));
    qb = (short *)IMALLOC(16 * 64 * 2);
    px = (unsigned char *)IMALLOC(16 * 64);
    f1 = (int *)IMALLOC(64 * 4);
    f2 = (int *)IMALLOC(64 * 4);
    if (!sal || !qb || !px || !f1 || !f2) {
        if (sal) IFREE(sal);
        if (qb) IFREE(qb);
        if (px) IFREE(px);
        if (f1) IFREE(f1);
        if (f2) IFREE(f2);
        return -1;
    }
    ijbr_ini(&br, d, n, sos_pos);
    for (i = 0; i < 3; i++) pred[i] = 0;
    for (my = 0; my < nmcu_h; my++) {
        for (mx = 0; mx < nmcu_w; mx++) {
            /* decodifica los bloques de esta MCU */
            {
                int boff = 0, tot = 0, ci;
                for (ci = 0; ci < nscan; ci++)
                    tot += cH[sc_comp[ci]] * cV[sc_comp[ci]];
                if (tot > 16) goto mal;  /* muestreo extremo */
                for (i = 0; i < nscan; i++) {
                    int c = sc_comp[i], nb, bq;
                    IJH *hd = &hdc[sc_td[i]], *ha = &hac[sc_ta[i]];
                    nb = cH[c] * cV[c];
                for (bq = 0; bq < nb; bq++) {
                    short *q = qb + ((boff + bq) * 64);
                    int s, kk, kk2;
                    unsigned char *o;
                    for (kk = 0; kk < 64; kk++) q[kk] = 0;
                    /* DC */
                    s = ijh_dec(&br, hd);
                    if (s < 0 || s > 11) goto mal;
                    if (s) {
                        int v = ij_recibe(&br, s);
                        if (v == (int)0x80000000) goto mal;
                        pred[c] += v;
                    }
                    {
                        int dc = (int)pred[c] * qtab[cTq[c]][0];
                        if (dc > 32767) dc = 32767;
                        if (dc < -32767) dc = -32767;
                        q[0] = (short)dc;
                    }
                    /* AC */
                    kk = 1;
                    while (kk < 64) {
                        int rs = ijh_dec(&br, ha);
                        int r, sz, v;
                        if (rs < 0) goto mal;
                        if (rs == 0) break;       /* EOB */
                        r = (rs >> 4) & 15;
                        sz = rs & 15;
                        if (sz > 10) goto mal;
                        if (r == 15 && sz == 0) { /* ZRL */
                            kk += 16;
                            continue;
                        }
                        kk += r;
                        if (kk >= 64) goto mal;
                        v = ij_recibe(&br, sz);
                        if (v == (int)0x80000000) goto mal;
                        {
                            int vv = v * qtab[cTq[c]][IM_ZZ[kk]];
                            if (vv > 32767) vv = 32767;
                            if (vv < -32767) vv = -32767;
                            q[IM_ZZ[kk]] = (short)vv;
                        }
                        kk++;
                    }
                    /* IDCT 2D separable (o atajo DC) */
                    {
                        int solo = 1;
                        for (kk2 = 1; kk2 < 64; kk2++)
                            if (q[kk2]) {
                                solo = 0;
                                break;
                            }
                        if (solo) {
                            int v = (q[0] >= 0 ? (q[0] + 4) :
                                     (q[0] - 4)) / 8 + 128;
                            if (v < 0) v = 0;
                            if (v > 255) v = 255;
                            for (kk2 = 0; kk2 < 64; kk2++)
                                px[(boff + bq) * 64 + kk2] =
                                    (unsigned char)v;
                        } else {
                            /* filas */
                            for (kk2 = 0; kk2 < 8; kk2++) {
                                int e2[8], s2[8], t;
                                for (t = 0; t < 8; t++) {
                                    e2[t] = q[kk2 * 8 + t];
                                    if (e2[t] > 32767)
                                        e2[t] = 32767;
                                    if (e2[t] < -32767)
                                        e2[t] = -32767;
                                }
                                ij_idct1(e2, s2);
                                for (t = 0; t < 8; t++) {
                                    int w2 = s2[t];
                                    if (w2 > 32767) w2 = 32767;
                                    if (w2 < -32767) w2 = -32767;
                                    f1[kk2 * 8 + t] = w2;
                                }
                            }
                            /* columnas */
                            for (kk2 = 0; kk2 < 8; kk2++) {
                                int e2[8], s2[8], t;
                                for (t = 0; t < 8; t++)
                                    e2[t] = f1[t * 8 + kk2];
                                ij_idct1(e2, s2);
                                for (t = 0; t < 8; t++) {
                                    int w2 = s2[t] + 128;
                                    if (w2 < 0) w2 = 0;
                                    if (w2 > 255) w2 = 255;
                                    o = px + (boff + bq) * 64;
                                    o[t * 8 + kk2] =
                                        (unsigned char)w2;
                                }
                            }
                        }
                    }
                }
                boff += nb;
            }
            /* vuelca la MCU: primero a un tile RGB y luego promedia
               por bloques esc x esc a la salida reducida. */
                {
                    int yy, xx;
                    unsigned char tpx[16 * 16 * 3];
                    int tw = 8 * maxH, th = 8 * maxV;
                    for (yy = 0; yy < 8 * maxV; yy++) {
                        for (xx = 0; xx < 8 * maxH; xx++) {
                            int gx = mx * 8 * maxH + xx;
                            int gy = my * 8 * maxV + yy;
                            int yv, cb, cr, r2, g2, b2;
                            if (gx >= ancho || gy >= alto)
                                continue;
                            if (ncomp == 1) {
                                int cc = sc_comp[0];
                                int bl = (yy / 8) * cH[cc] +
                                         (xx / 8);
                                int v = px[bl * 64 +
                                           (yy % 8) * 8 +
                                           (xx % 8)];
                                tpx[(yy * tw + xx) * 3] =
                                    (unsigned char)v;
                                tpx[(yy * tw + xx) * 3 + 1] =
                                    (unsigned char)v;
                                tpx[(yy * tw + xx) * 3 + 2] =
                                    (unsigned char)v;
                            } else {
                                int c0 = sc_comp[0], c1 = sc_comp[1],
                                    c2 = sc_comp[2];
                                int cx0 = xx * cH[c0] / maxH;
                                int cy0 = yy * cV[c0] / maxV;
                                int cx1 = xx * cH[c1] / maxH;
                                int cy1 = yy * cV[c1] / maxV;
                                int cx2 = xx * cH[c2] / maxH;
                                int cy2 = yy * cV[c2] / maxV;
                                /* bloques dentro de la MCU */
                                int nbx0 = cH[c0] * cV[c0];
                                int base1 = nbx0, base2;
                                int bb0, bb1, bb2;
                                (void)base2;
                                bb0 = (cy0 / 8) * cH[c0] +
                                      (cx0 / 8);
                                base2 = base1 + cH[c1] * cV[c1];
                                bb1 = (cy1 / 8) * cH[c1] +
                                      (cx1 / 8);
                                bb2 = (cy2 / 8) * cH[c2] +
                                      (cx2 / 8);
                                yv = px[(bb0) * 64 + (cy0 % 8) * 8 +
                                        (cx0 % 8)];
                                cb = px[(base1 + bb1) * 64 +
                                        (cy1 % 8) * 8 + (cx1 % 8)];
                                cr = px[(base2 + bb2) * 64 +
                                        (cy2 % 8) * 8 + (cx2 % 8)];
                                {
                                    int tcb = cb - 128;
                                    int tcr = cr - 128;
                                    r2 = yv + (1436 * tcr +
                                               (tcr >= 0 ? 512 :
                                                -512)) / 1024;
                                    g2 = yv - (352 * tcb +
                                                (tcb >= 0 ? 512 :
                                                 -512)) / 1024 -
                                         (731 * tcr +
                                          (tcr >= 0 ? 512 :
                                           -512)) / 1024;
                                    b2 = yv + (1814 * tcb +
                                               (tcb >= 0 ? 512 :
                                                -512)) / 1024;
                                    if (r2 < 0) r2 = 0;
                                    if (r2 > 255) r2 = 255;
                                    if (g2 < 0) g2 = 0;
                                    if (g2 > 255) g2 = 255;
                                    if (b2 < 0) b2 = 0;
                                    if (b2 > 255) b2 = 255;
                                    tpx[(yy * tw + xx) * 3] =
                                        (unsigned char)r2;
                                    tpx[(yy * tw + xx) * 3 + 1] =
                                        (unsigned char)g2;
                                    tpx[(yy * tw + xx) * 3 + 2] =
                                        (unsigned char)b2;
                                }
                            }
                        }
                    }
                    /* promedio esc x esc del tile a la salida */
                    {
                        int ox0 = (mx * tw) / esc;
                        int oy0 = (my * th) / esc;
                        int ox1 = (mx * tw + tw) / esc;
                        int oy1 = (my * th + th) / esc;
                        int ox, oy, dx, dy;
                        if (ox1 > outw) ox1 = outw;
                        if (oy1 > outh) oy1 = outh;
                        for (oy = oy0; oy < oy1; oy++) {
                            for (ox = ox0; ox < ox1; ox++) {
                                long sr = 0, sg = 0, sb = 0;
                                int cnt = 0;
                                unsigned char *q =
                                    sal + (oy * outw + ox) * 3;
                                for (dy = 0; dy < esc; dy++) {
                                    int sy = oy * esc + dy;
                                    int tyy = sy - my * th;
                                    if (sy >= alto || tyy < 0 ||
                                        tyy >= th)
                                        continue;
                                    for (dx = 0; dx < esc; dx++) {
                                        int sx = ox * esc + dx;
                                        int txx = sx - mx * tw;
                                        const unsigned char *pp;
                                        if (sx >= ancho || txx < 0 ||
                                            txx >= tw)
                                            continue;
                                        pp = tpx + (tyy * tw + txx) * 3;
                                        sr += pp[0];
                                        sg += pp[1];
                                        sb += pp[2];
                                        cnt++;
                                    }
                                }
                                if (cnt > 0) {
                                    q[0] = (unsigned char)(sr / cnt);
                                    q[1] = (unsigned char)(sg / cnt);
                                    q[2] = (unsigned char)(sb / cnt);
                                }
                            }
                        }
                    }
                }
            }
            nmcu++;
            /* reinicio */
            if (ri > 0 && (nmcu % ri) == 0 &&
                (mx + 1 < nmcu_w || my + 1 < nmcu_h)) {
                int esp = 0xD0 + ((nmcu / ri - 1) & 7);
                /* alinea a byte */
                br.pos -= br.nbits / 8;
                br.nbits = 0;
                br.bitbuf = 0;
                if (br.pos + 2 > br.n || br.d[br.pos] != 0xFF)
                    goto mal;
                br.pos++;
                while (br.pos < br.n && br.d[br.pos] == 0xFF)
                    br.pos++;
                if (br.pos >= br.n || br.d[br.pos] != esp)
                    goto mal;
                br.pos++;
                pred[0] = pred[1] = pred[2] = 0;
            }
        }
    }
    /* tras el barrido: debe seguir EOI u otra marca (no SOS) */
    br.pos -= br.nbits / 8;
    br.nbits = 0;
    br.bitbuf = 0;
    if (br.pos + 2 <= br.n && br.d[br.pos] == 0xFF) {
        int q = br.pos + 1;
        while (q < br.n && br.d[q] == 0xFF) q++;
        if (q < br.n && br.d[q] == 0xDA) goto mal;  /* 2o barrido */
    }
    IFREE(qb);
    IFREE(px);
    IFREE(f1);
    IFREE(f2);
    *w = outw;
    *h = outh;
    *rgb = sal;
    return 0;
mal:
    if (sal) IFREE(sal);
    if (qb) IFREE(qb);
    if (px) IFREE(px);
    if (f1) IFREE(f1);
    if (f2) IFREE(f2);
    return -1;
}
