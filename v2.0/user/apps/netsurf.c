void __main(void) {
}

#include "ulib.h"
#include "nsfetch.h"
#include "hubbub/hubbub.h"
#include "hubbub/parser.h"
#include "hubbub/errors.h"
#include "hubbub/functypes.h"
#include "hubbub/types.h"
#include <dom/dom.h>
#include <libcss/libcss.h>
#include <libcss/fpmath.h>
#include <libnsbmp.h>
#include <nsgif.h>
#include "ugfx.h"
#include "utext.h"
#include "imgdec.h"
#include "duktape.h"
#include "fuente/ttf.h"

/* netsurf (Hito 3 NetSurf): visor minimo web/local.
 * fetch (nsfetch) o fichero -> hubbub -> libdom -> select CSS
 * (color/fondo) -> layout de texto -> ventana ugfx con scroll.
 * Imagenes BMP/GIF (libnsbmp/nsgif) + PNG/JPEG propios (imgdec).
 * JS minimo con Duktape al cierre (document.write/DOM basico);
 * -p = resumen a consola. */

#define NV_MAXTEXTO (256 * 1024)
#define NV_MAXFILAS 4096
#define NV_MAXPILA 64
#define NV_MAXTITULO 128
#define NV_MAXCSS (96 * 1024)
#define NV_MAXURL 512
#define NV_W 640
#define NV_H 460

/* Tema claro profesional (fondo blanco, tinta oscura, acento azul).
   RGB24 de tema.h (bit24 = color crudo para el nucleo). */
#define NS_BLANCO RGB24(255, 255, 255)
#define NS_TINTA RGB24(24, 32, 48)
#define NS_TITULO RGB24(0, 102, 204)
#define NS_ENLACE RGB24(0, 102, 204)
#define NS_PANEL RGB24(214, 226, 245)
#define NS_BORDE RGB24(170, 180, 195)
#define NS_EST RGB24(230, 233, 238)
#define NS_GRIS RGB24(100, 110, 125)
#define NS_CAMPO_FOCO RGB24(255, 255, 255)

/* Pagina de bienvenida (sin red): se muestra al abrir sin URL.
   Etiquetas del motor (h1/p/a/ul/li/br/hr) + CSS basica. */
#define NV_BIENV_URL "netsurf:bienvenida"
static const char NV_BIENV_HTML[] =
    "<html><head><title>Bienvenido a NetSurf</title></head>"
    "<body>"
    "<h1>Welcome to NetSurf</h1>"
    "<p>NetSurf para FacilOS: navegador rapido con motor NetSurf "
    "(hubbub/dom/css). Escribe una direccion o una busqueda en la "
    "barra superior y pulsa Enter.</p>"
    "<p><a href=\"https://old-search.marginalia.nu/search?query=FacilOS\">"
    "Buscar con Marginalia</a></p>"
    "<p><a href=\"https://marginalia-search.com/search?query=FacilOS\">"
    "Marginalia (vista nueva, exige JS)</a></p>"
    "<ul>"
    "<li><a href=\"http://info.cern.ch/\">CERN (primera web)</a></li>"
    "<li><a href=\"http://example.com/\">Example</a></li>"
    "<li><a href=\"https://www.wikipedia.org/\">Wikipedia</a></li>"
    "<li><a href=\"https://old-search.marginalia.nu/\">Marginalia clasica</a></li>"
    "</ul>"
    "</body></html>";

static unsigned char NV_txt[NV_MAXTEXTO];
static int NV_ntxt = 0;

typedef struct {
    int ini, len;
    int fg;                    /* 0xRRGGBB o -1 = defecto */
    int bg;                    /* 0xRRGGBB o -1 = ninguno */
    int estilo;                /* 0 normal, 1 vacia, 2 HR, 3 IMG */
    int img;                   /* indice en NV_img o -1 */
    int sub;                   /* 1 = subrayado (enlaces) */
    int full;                  /* 1 = fondo a ancho completo */
    int al;                    /* 0 izq, 1 centro, 2 der */
    int bd;                    /* 1 = negrita (mascara dilatada) */
    int px;                    /* tamano de fuente de la fila */
    int alto;                  /* alto de la fila en px */
} nv_fila_t;
static nv_fila_t NV_filas[NV_MAXFILAS];
static int NV_fy[NV_MAXFILAS + 1];   /* y acumulada por fila */
static int NV_nfilas = 0;
static int NV_nestilos = 0;

/* ---- etiquetas ---- */
enum {
    T_OTRO = 0, T_P, T_DIV, T_H1, T_H2, T_H3, T_H4, T_H5, T_H6,
    T_UL, T_OL, T_LI, T_PRE, T_BR, T_HR, T_BLOQUE, T_A,
    T_SCRIPT, T_STYLE, T_TITLE, T_HEAD, T_HTML, T_BODY, T_META,
    T_LINK, T_IMG, T_INPUT, T_FORM, T_TABLE, T_TR, T_TD, T_TH,
    T_TEXTAREA, T_SELECT, T_OPTION, T_BUTTON
};

static int nv_tag_id(const char *s, int n) {
    char b[16];
    int i;
    if (n <= 0 || n > 15) return T_OTRO;
    for (i = 0; i < n; i++) {
        char c = s[i];
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        b[i] = c;
    }
    b[n] = 0;
    if (!u_strcmp(b, "p")) return T_P;
    if (!u_strcmp(b, "div")) return T_DIV;
    if (!u_strcmp(b, "h1")) return T_H1;
    if (!u_strcmp(b, "h2")) return T_H2;
    if (!u_strcmp(b, "h3")) return T_H3;
    if (!u_strcmp(b, "h4")) return T_H4;
    if (!u_strcmp(b, "h5")) return T_H5;
    if (!u_strcmp(b, "h6")) return T_H6;
    if (!u_strcmp(b, "ul")) return T_UL;
    if (!u_strcmp(b, "ol")) return T_OL;
    if (!u_strcmp(b, "li")) return T_LI;
    if (!u_strcmp(b, "pre")) return T_PRE;
    if (!u_strcmp(b, "br")) return T_BR;
    if (!u_strcmp(b, "hr")) return T_HR;
    if (!u_strcmp(b, "blockquote")) return T_BLOQUE;
    if (!u_strcmp(b, "section") || !u_strcmp(b, "article") ||
        !u_strcmp(b, "header") || !u_strcmp(b, "footer") ||
        !u_strcmp(b, "nav") || !u_strcmp(b, "main") ||
        !u_strcmp(b, "aside") || !u_strcmp(b, "figure") ||
        !u_strcmp(b, "figcaption")) return T_DIV;
    if (!u_strcmp(b, "a")) return T_A;
    if (!u_strcmp(b, "script")) return T_SCRIPT;
    if (!u_strcmp(b, "style")) return T_STYLE;
    if (!u_strcmp(b, "title")) return T_TITLE;
    if (!u_strcmp(b, "head")) return T_HEAD;
    if (!u_strcmp(b, "html")) return T_HTML;
    if (!u_strcmp(b, "body")) return T_BODY;
    if (!u_strcmp(b, "meta")) return T_META;
    if (!u_strcmp(b, "link")) return T_LINK;
    if (!u_strcmp(b, "img")) return T_IMG;
    if (!u_strcmp(b, "input")) return T_INPUT;
    if (!u_strcmp(b, "form")) return T_FORM;
    if (!u_strcmp(b, "table")) return T_TABLE;
    if (!u_strcmp(b, "tr")) return T_TR;
    if (!u_strcmp(b, "td")) return T_TD;
    if (!u_strcmp(b, "th")) return T_TH;
    if (!u_strcmp(b, "textarea")) return T_TEXTAREA;
    if (!u_strcmp(b, "select")) return T_SELECT;
    if (!u_strcmp(b, "option")) return T_OPTION;
    if (!u_strcmp(b, "button")) return T_BUTTON;
    return T_OTRO;
}

static int nv_es_vacio(int id) {
    return id == T_BR || id == T_HR || id == T_IMG ||
           id == T_META || id == T_LINK || id == T_INPUT;
}

static int nv_es_bloque(int id) {
    return id == T_P || id == T_DIV || id == T_H1 || id == T_H2 ||
           id == T_H3 || id == T_H4 || id == T_H5 || id == T_H6 ||
           id == T_UL || id == T_OL || id == T_LI || id == T_PRE ||
           id == T_BLOQUE || id == T_HR || id == T_TABLE ||
           id == T_TR || id == T_TD || id == T_TH;
}

/* ---- puente hubbub -> libdom ---- */
typedef struct {
    hubbub_parser *ps;
    dom_document *doc;
    dom_node *pila[NV_MAXPILA];
    int tags[NV_MAXPILA];
    int npila;
    int salta;                 /* T_SCRIPT/T_STYLE/T_TITLE o -1 */
    char estilo[NV_MAXCSS];
    int nestilo;
    char titulo[NV_MAXTITULO];
    int ntitulo;
    /* v2.5 JS: scripts recogidos durante el parseo (orden de documento) */
    char **scripts;          /* textos inline (malloc) o 0 si solo src */
    char **script_srcs;      /* src externo paralelo o "" */
    int nscripts, capscripts;
    char *script_cur;        /* texto del script en curso (realloc) */
    int script_cur_n, script_cur_cap;
    char script_src[NV_MAXURL + 1];
    int js_auto;                 /* v2.5: ejecutar scripts al cerrar
                                    (parser-inserted); 0 en fragmentos
                                    innerHTML/buffer tardio */
    int js_prof;                 /* profundidad de ejecucion anidada */
    /* v2.4.3-browser: poda del DOM en documentos grandes (ver
       nv_poda_layout): maqueta y libera cada hijo del body/html al
       cerrarse, para que el DOM no crezca con todo el documento. */
    int poda;
    int css_pend, css_lista;
    dom_node *podar;
    dom_node *podar_padre;
    dom_node *raiz;
    dom_node *cabeza;
    int fg0c, bg0c, al0c, px0c, bgexp0c;
} nv_t;

static void nv_empuja(nv_t *e, dom_node *n, int tag) {
    if (e->npila < NV_MAXPILA) {
        e->pila[e->npila] = n;
        e->tags[e->npila] = tag;
        e->npila++;
    }
}

static dom_node *nv_cima(nv_t *e) {
    if (!e->npila) return 0;
    return e->pila[e->npila - 1];
}

static void nv_cierra_hasta(nv_t *e, int tag) {
    int k;
    for (k = e->npila - 1; k >= 0; k--) {
        if (e->tags[k] == tag) {
            e->npila = k;
            return;
        }
    }
}

static void nv_txt_nodo(nv_t *e, const unsigned char *p, int n) {
    dom_string *s = 0;
    dom_text *tx = 0;
    dom_node *hijo = 0, *padre;
    if (n <= 0) return;
    padre = nv_cima(e);
    if (!padre) return;
    if (dom_string_create(p, (unsigned)n, &s) != DOM_NO_ERR || !s)
        return;
    if (dom_document_create_text_node(e->doc, s,
            (struct dom_text **)&tx) == DOM_NO_ERR && tx) {
        if (dom_node_append_child(padre, (dom_node *)tx, &hijo) ==
            DOM_NO_ERR && hijo)
            dom_node_unref(hijo);
        dom_node_unref((dom_node *)tx);
    }
    dom_string_unref(s);
}

/* v2.5 JS: cierra el script en curso y lo anade a la lista (en orden
 * de documento). Sin texto ni src no se guarda nada. */
static void nv_script_libera(nv_t *e) {
    int i;
    for (i = 0; i < e->nscripts; i++) {
        if (e->scripts) u_free(e->scripts[i]);
        if (e->script_srcs) u_free(e->script_srcs[i]);
    }
    if (e->scripts) u_free(e->scripts);
    if (e->script_srcs) u_free(e->script_srcs);
    if (e->script_cur) u_free(e->script_cur);
    e->scripts = 0;
    e->script_srcs = 0;
    e->script_cur = 0;
    e->nscripts = 0;
    e->capscripts = 0;
    e->script_cur_n = 0;
    e->script_cur_cap = 0;
    e->script_src[0] = 0;
}

static char *nv_strdup_local(const char *s) {
    int n = 0, i;
    char *d;
    while (s[n]) n++;
    d = (char *)u_malloc((unsigned)(n + 1));
    if (!d) return 0;
    for (i = 0; i < n; i++) d[i] = s[i];
    d[n] = 0;
    return d;
}

static void nv_script_guarda(nv_t *e) {
    char **ns, **nz, *sc;
    if (!e->script_cur_n && !e->script_src[0]) return;
    if (e->nscripts >= e->capscripts) {
        int nc = e->capscripts ? e->capscripts * 2 : 8;
        ns = (char **)u_realloc(e->scripts, (unsigned)(nc * (int)sizeof(char *)));
        nz = (char **)u_realloc(e->script_srcs,
                                (unsigned)(nc * (int)sizeof(char *)));
        if (!ns || !nz) {
            if (e->script_cur) {
                u_free(e->script_cur);
                e->script_cur = 0;
            }
            e->script_cur_n = 0;
            e->script_cur_cap = 0;
            e->script_src[0] = 0;
            return;
        }
        e->scripts = ns;
        e->script_srcs = nz;
        e->capscripts = nc;
    }
    if (!e->script_cur) {
        e->script_cur = (char *)u_malloc(1);
        if (e->script_cur) {
            e->script_cur[0] = 0;
            e->script_cur_cap = 1;
        }
    }
    sc = nv_strdup_local(e->script_src);
    e->scripts[e->nscripts] = e->script_cur;
    e->script_srcs[e->nscripts] = sc ? sc : nv_strdup_local("");
    e->nscripts++;
    e->script_cur = 0;
    e->script_cur_n = 0;
    e->script_cur_cap = 0;
    e->script_src[0] = 0;
}

static void nv_js_script_parser(nv_t *e);  /* definida en la seccion JS */

static hubbub_error nv_tok(const hubbub_token *tk, void *pw) {
    nv_t *e = (nv_t *)pw;
    hubbub_parser_optparams prm;
    char nb[16];
    int i, nn, id;
    if (!tk) return HUBBUB_OK;
    if (tk->type == HUBBUB_TOKEN_DOCTYPE ||
        tk->type == HUBBUB_TOKEN_COMMENT ||
        tk->type == HUBBUB_TOKEN_EOF)
        return HUBBUB_OK;
    if (tk->type == HUBBUB_TOKEN_CHARACTER) {
        const unsigned char *p = tk->data.character.ptr;
        int n = (int)tk->data.character.len;
        if (e->salta == T_SCRIPT) {
            /* v2.5 JS: recoger el texto para ejecutarlo al cierre */
            int k9;
            if (e->script_cur_n + n < 262144) {
                if (e->script_cur_n + n + 1 > e->script_cur_cap) {
                    int nc = e->script_cur_cap ? e->script_cur_cap * 2 : 4096;
                    char *nb;
                    while (nc < e->script_cur_n + n + 1) nc *= 2;
                    nb = (char *)u_realloc(e->script_cur, (unsigned)nc);
                    if (!nb) return HUBBUB_OK;
                    e->script_cur = nb;
                    e->script_cur_cap = nc;
                }
                for (k9 = 0; k9 < n; k9++)
                    e->script_cur[e->script_cur_n + k9] = (char)p[k9];
                e->script_cur_n += n;
                e->script_cur[e->script_cur_n] = 0;
            }
            return HUBBUB_OK;
        }
        if (e->salta == T_STYLE) {
            int k;
            for (k = 0; k < n && e->nestilo < NV_MAXCSS - 1; k++)
                e->estilo[e->nestilo++] = (char)p[k];
            e->estilo[e->nestilo] = 0;
            return HUBBUB_OK;
        }
        if (e->salta == T_TITLE) {
            int k;
            for (k = 0; k < n && e->ntitulo < NV_MAXTITULO - 1; k++)
                e->titulo[e->ntitulo++] = (char)p[k];
            e->titulo[e->ntitulo] = 0;
            return HUBBUB_OK;
        }
        nv_txt_nodo(e, p, n);
        return HUBBUB_OK;
    }
    nn = (int)tk->data.tag.name.len;
    if (nn > 15) nn = 15;
    for (i = 0; i < nn; i++) nb[i] = (char)tk->data.tag.name.ptr[i];
    nb[nn] = 0;
    id = nv_tag_id(nb, (int)tk->data.tag.name.len);
    if (tk->type == HUBBUB_TOKEN_END_TAG) {
        if (e->salta >= 0) {
            if (id == e->salta) {
                if (id == T_SCRIPT) {
                    /* v2.5: parser-inserted: ejecutar ya (el DOM es el
                       parcial hasta aqui y document.write se inserta
                       en este punto); fragmentos no-auto solo guardan. */
                    if (e->js_auto)
                        nv_js_script_parser(e);
                    else
                        nv_script_guarda(e);
                }
                e->salta = -1;
                prm.content_model.model =
                    HUBBUB_CONTENT_MODEL_PCDATA;
                hubbub_parser_setopt(e->ps,
                    HUBBUB_PARSER_CONTENT_MODEL, &prm);
            }
            return HUBBUB_OK;
        }
        /* v2.4.3-browser (poda): si este cierre cierra un elemento a
           profundidad raiz+1 o mas, marcarlo (y a su padre) para
           maquetar+liberar entre trozos (fuera de este callback).
           v2.5: sin limite de profundidad (envolturas profundas o
           repetidas en documentos de 100MB). */
        if (e->poda && e->css_lista && !e->podar) {
            int ri = -1, k2, kk;
            for (k2 = e->npila - 1; k2 >= 0; k2--)
                if (e->tags[k2] == T_BODY) { ri = k2; break; }
            if (ri < 0)
                for (k2 = e->npila - 1; k2 >= 0; k2--)
                    if (e->tags[k2] == T_HTML) { ri = k2; break; }
            if (ri >= 0 && e->npila > ri + 1) {
                kk = -1;
                for (k2 = e->npila - 1; k2 >= 0; k2--)
                    if (e->tags[k2] == id) { kk = k2; break; }
                if (kk > ri) {
                    e->podar = e->pila[kk];
                    e->podar_padre = e->pila[kk - 1];
                }
            }
        }
        nv_cierra_hasta(e, id);
        return HUBBUB_OK;
    }
    if (e->salta >= 0) return HUBBUB_OK;
    if (id == T_SCRIPT || id == T_STYLE || id == T_TITLE) {
        if (id == T_SCRIPT) {
            /* v2.5 JS: empezar captura y leer src si lo hay */
            uint32_t ai9;
            e->script_cur_n = 0;
            if (e->script_cur) e->script_cur[0] = 0;
            e->script_src[0] = 0;
            for (ai9 = 0; ai9 < tk->data.tag.n_attributes; ai9++) {
                const hubbub_attribute *at =
                    &tk->data.tag.attributes[ai9];
                if (at->name.len == 3 &&
                    (at->name.ptr[0] == 's' || at->name.ptr[0] == 'S') &&
                    (at->name.ptr[1] == 'r' || at->name.ptr[1] == 'R') &&
                    (at->name.ptr[2] == 'c' || at->name.ptr[2] == 'C')) {
                    size_t vl = at->value.len;
                    size_t q9;
                    if (vl > (size_t)NV_MAXURL) vl = NV_MAXURL;
                    for (q9 = 0; q9 < vl; q9++)
                        e->script_src[q9] = (char)at->value.ptr[q9];
                    e->script_src[vl] = 0;
                }
            }
        }
        e->salta = id;
        prm.content_model.model = id == T_TITLE ?
            HUBBUB_CONTENT_MODEL_RCDATA : HUBBUB_CONTENT_MODEL_CDATA;
        hubbub_parser_setopt(e->ps, HUBBUB_PARSER_CONTENT_MODEL, &prm);
        return HUBBUB_OK;
    }
    if (nv_es_vacio(id)) {
        /* BR/HR dejan marca en el DOM; IMG tambien (Hito 5:
           el layout lee src/alt); LINK tambien (v2.5: el
           layout lee rel/href para hojas externas); INPUT
           tambien (v2.7: el layout lee type/name/value para
           formularios); el resto se ignora */
        if (id != T_BR && id != T_HR && id != T_IMG &&
            id != T_LINK && id != T_INPUT && id != T_META)
            return HUBBUB_OK;
    }
    {
        dom_string *tag = 0;
        dom_element *el = 0;
        dom_node *hijo = 0, *padre = nv_cima(e);
        int tl = 0;
        if (!padre) return HUBBUB_OK;
        while (nb[tl]) tl++;
        if (dom_string_create((const unsigned char *)nb,
                              (unsigned)tl, &tag) != DOM_NO_ERR ||
            !tag)
            return HUBBUB_OK;
        if (dom_document_create_element(e->doc, tag,
                (struct dom_element **)&el) != DOM_NO_ERR || !el) {
            dom_string_unref(tag);
            return HUBBUB_OK;
        }
        dom_string_unref(tag);
        if (dom_node_append_child(padre, (dom_node *)el, &hijo) ==
            DOM_NO_ERR) {
            if (hijo) dom_node_unref(hijo);
            /* Hito 4/5: href en <a>, src/alt en <img>,
               style en linea en cualquier elemento */
            {
                uint32_t ai;
                for (ai = 0; ai < tk->data.tag.n_attributes; ai++) {
                    const hubbub_attribute *at =
                        &tk->data.tag.attributes[ai];
                    const char *want = 0;
                    size_t cap = 255;
                    if (at->name.len == 5 &&
                        (at->name.ptr[0] == 's' ||
                         at->name.ptr[0] == 'S') &&
                        (at->name.ptr[1] == 't' ||
                         at->name.ptr[1] == 'T') &&
                        (at->name.ptr[2] == 'y' ||
                         at->name.ptr[2] == 'Y') &&
                        (at->name.ptr[3] == 'l' ||
                         at->name.ptr[3] == 'L') &&
                        (at->name.ptr[4] == 'e' ||
                         at->name.ptr[4] == 'E')) {
                        want = "style";
                        cap = 511;
                    } else if (at->name.len == 4 &&
                        (at->name.ptr[0] == 'h' ||
                         at->name.ptr[0] == 'H') &&
                        (at->name.ptr[1] == 'r' ||
                         at->name.ptr[1] == 'R') &&
                        (at->name.ptr[2] == 'e' ||
                         at->name.ptr[2] == 'E') &&
                        (at->name.ptr[3] == 'f' ||
                         at->name.ptr[3] == 'F')) {
                        int es_base = (nb[0] == 'b' || nb[0] == 'B') &&
                            (nb[1] == 'a' || nb[1] == 'A') &&
                            (nb[2] == 's' || nb[2] == 'S') &&
                            (nb[3] == 'e' || nb[3] == 'E') && !nb[4];
                        if (id != T_A && id != T_LINK && !es_base)
                            continue;
                        want = "href";
                    } else if (at->name.len == 3 &&
                               (at->name.ptr[0] == 's' ||
                                at->name.ptr[0] == 'S') &&
                               (at->name.ptr[1] == 'r' ||
                                at->name.ptr[1] == 'R') &&
                               (at->name.ptr[2] == 'c' ||
                                at->name.ptr[2] == 'C')) {
                        if (id != T_IMG) continue;
                        want = "src";
                    } else if (at->name.len == 3 &&
                               (at->name.ptr[0] == 'a' ||
                                at->name.ptr[0] == 'A') &&
                               (at->name.ptr[1] == 'l' ||
                                at->name.ptr[1] == 'L') &&
                               (at->name.ptr[2] == 't' ||
                                at->name.ptr[2] == 'T')) {
                        if (id != T_IMG) continue;
                        want = "alt";
                        cap = 127;
                    } else if (at->name.len >= 1 &&
                               at->name.len <= 31) {
                        /* Hito 6: resto (class, id, title...):
                           se guardan tal cual para el select */
                        static char gen[32];
                        uint32_t gl;
                        for (gl = 0; gl < at->name.len; gl++) {
                            unsigned char cc =
                                at->name.ptr[gl];
                            gen[gl] = (char)(cc >= 'A' &&
                                             cc <= 'Z' ?
                                             cc + ('a' - 'A') :
                                             cc);
                        }
                        gen[gl] = 0;
                        want = gen;
                    } else {
                        continue;
                    }
                    {
                        dom_string *nm = 0, *v = 0;
                        size_t vl = at->value.len;
                        int wl = 0;
                        if (vl > cap) vl = cap;
                        while (want[wl]) wl++;
                        if (dom_string_create(
                                (const unsigned char *)want,
                                (unsigned)wl,
                                &nm) == DOM_NO_ERR && nm &&
                            dom_string_create(at->value.ptr, vl,
                                              &v) == DOM_NO_ERR &&
                            v) {
                            dom_element_set_attribute(el, nm, v);
                            dom_string_unref(v);
                        }
                        if (nm) dom_string_unref(nm);
                    }
                }
            }
            if (!nv_es_vacio(id) &&
                !tk->data.tag.self_closing)
                nv_empuja(e, (dom_node *)el, id);
            /* v2.4.3-browser (poda): raiz/cabeza y aviso de CSS lista
               para inicializar en cuanto empiece el body. */
            if (e->poda) {
                if (id == T_HTML)
                    e->raiz = (dom_node *)el;
                else if (id == T_HEAD)
                    e->cabeza = (dom_node *)el;
                else if (id == T_BODY) {
                    e->raiz = (dom_node *)el;
                    e->css_pend = 1;
                } else if (!e->css_lista && !e->css_pend &&
                           padre == e->raiz &&
                           id != T_TITLE && id != T_META &&
                           id != T_LINK && id != T_STYLE &&
                           id != T_SCRIPT && id != T_HEAD &&
                           u_strcmp(nb, "base"))
                    e->css_pend = 1;   /* body implicito (sin <body>) */
                if (e->css_lista && tk->data.tag.self_closing) {
                    e->podar = (dom_node *)el;
                    e->podar_padre = padre;
                }
            }
        }
        dom_node_unref((dom_node *)el);
    }
    return HUBBUB_OK;
}

/* ---- select CSS propio sobre libdom (sin codigo GPL) ---- */
typedef struct {
    void *nodo;
    void *dato;
} nv_nd_t;
static nv_nd_t NV_tabla[512];
static int NV_ntab = 0;

/* Hito 6: libcss libera (unref) cada cadena que le entregamos, y
   lwc_interna las mismas entre llamadas. Guardamos NUESTRA ref en
   un registro por documento para que nunca se liberen antes de
   tiempo (se sueltan al empezar el siguiente documento). */
#define NV_MAXREF 2048
static lwc_string *NV_refs[NV_MAXREF];
static int NV_nref = 0;

static void nv_ref_guarda(lwc_string *s) {
    if (!s) return;
    if (NV_nref < NV_MAXREF)
        NV_refs[NV_nref++] = s;
    else
        lwc_string_unref(s);
}

/* tablas de clases (una por llamada: libcss compara la del nodo
   con la del candidato en la misma seleccion; un estatico comun
   se aliasa y todo comparte estilo). Se liberan con el documento. */
#define NV_MAXTAB 256
static lwc_string **NV_tabs[NV_MAXTAB];
static int NV_ntab2 = 0;

static void nv_ref_libera(void) {
    int i;
    for (i = 0; i < NV_nref; i++) {
        if (NV_refs[i]) lwc_string_unref(NV_refs[i]);
        NV_refs[i] = 0;
    }
    NV_nref = 0;
    for (i = 0; i < NV_ntab2; i++) {
        if (NV_tabs[i]) u_free(NV_tabs[i]);
        NV_tabs[i] = 0;
    }
    NV_ntab2 = 0;
}

static css_error nv_set_dato(void *pw, void *nodo, void *dato) {
    int i;
    (void)pw;
    for (i = 0; i < NV_ntab; i++) {
        if (NV_tabla[i].nodo == nodo) {
            NV_tabla[i].dato = dato;
            return CSS_OK;
        }
    }
    /* v2.4.3-browser: reutilizar huecos (la poda los deja al liberar
       subarboles; sin esto, tras 512 nodos todo era CSS_NOMEM). */
    for (i = 0; i < NV_ntab; i++) {
        if (!NV_tabla[i].dato) {
            NV_tabla[i].nodo = nodo;
            NV_tabla[i].dato = dato;
            return CSS_OK;
        }
    }
    if (NV_ntab >= 512) return CSS_NOMEM;
    NV_tabla[NV_ntab].nodo = nodo;
    NV_tabla[NV_ntab].dato = dato;
    NV_ntab++;
    return CSS_OK;
}

static css_error nv_get_dato(void *pw, void *nodo, void **dato) {
    int i;
    (void)pw;
    for (i = 0; i < NV_ntab; i++) {
        if (NV_tabla[i].nodo == nodo) {
            *dato = NV_tabla[i].dato;
            return CSS_OK;
        }
    }
    *dato = 0;
    return CSS_OK;
}

/* nombre del elemento en minusculas (hasta 15 + NUL), -1 si no */
static int nv_nom_el(void *nodo, char *sal) {
    dom_node *n = (dom_node *)nodo;
    dom_string *nm = 0;
    const uint8_t *p;
    uint32_t m, i;
    dom_node_type t;
    if (!n || !sal) return -1;
    if (dom_node_get_node_type(n, &t) != DOM_NO_ERR) return -1;
    if (t != DOM_ELEMENT_NODE) return -1;
    if (dom_node_get_node_name(n, &nm) != DOM_NO_ERR || !nm)
        return -1;
    p = dom_string_data(nm);
    m = dom_string_byte_length(nm);
    if (m > 15) m = 15;
    for (i = 0; i < m; i++) {
        unsigned char c = p[i];
        sal[i] = (char)(c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c);
    }
    sal[m] = 0;
    dom_string_unref(nm);
    return 0;
}

static int nv_atributo(dom_node *n, const char *at, char *sal,
                       int max)
{
    dom_string *nm = 0, *v = 0;
    const uint8_t *p;
    uint32_t m, i;
    int k = 0;
    char nb[64], tmp[16];
    if (!n || !at || !sal || max < 1) return -1;
    /* dom_element_get_attribute solo vale en elementos */
    if (nv_nom_el(n, tmp)) return -1;
    while (at[k] && k < 63) {
        nb[k] = at[k];
        k++;
    }
    nb[k] = 0;
    if (dom_string_create((const unsigned char *)nb, (unsigned)k,
                          &nm) != DOM_NO_ERR || !nm)
        return -1;
    if (dom_element_get_attribute((dom_element *)n, nm,
                                  (dom_string **)&v) != DOM_NO_ERR ||
        !v) {
        dom_string_unref(nm);
        return -1;
    }
    dom_string_unref(nm);
    p = dom_string_data(v);
    m = dom_string_byte_length(v);
    if ((int)m > max - 1) m = (uint32_t)(max - 1);
    for (i = 0; i < m; i++) sal[i] = (char)p[i];
    sal[m] = 0;
    dom_string_unref(v);
    return 0;
}

static css_error nv_qname(void *pw, void *nodo, css_qname *qn) {
    char nb[16];
    (void)pw;
    if (!qn) return CSS_BADPARM;
    qn->ns = 0;
    qn->name = 0;
    if (!nodo || nv_nom_el(nodo, nb)) return CSS_OK;
    if (lwc_intern_string(nb, u_strlen(nb), &qn->name) != lwc_error_ok)
        return CSS_NOMEM;
    return CSS_OK;
}

static int nv_mismo_nom(void *a, const char *b) {
    char nb[16];
    if (nv_nom_el(a, nb)) return 0;
    return !u_strcmp(nb, b);
}

/* antecesor con ese nombre (o 0) */
static css_error nv_ante(void *pw, void *nodo, const css_qname *qn,
                         void **res) {
    dom_node *h = 0;
    char nb[16];
    const uint8_t *p;
    uint32_t m, i;
    (void)pw;
    *res = 0;
    if (!nodo || !qn || !qn->name) return CSS_OK;
    p = lwc_string_data(qn->name);
    m = lwc_string_length(qn->name);
    if (m > 15 || !m) return CSS_OK;
    for (i = 0; i < m; i++) nb[i] = (char)p[i];
    nb[m] = 0;
    if (dom_node_get_parent_node((dom_node *)nodo, &h) != DOM_NO_ERR ||
        !h)
        return CSS_OK;
    for (;;) {
        if (nv_mismo_nom(h, nb)) {
            *res = h;
            return CSS_OK;
        }
        {
            dom_node *s = 0;
            if (dom_node_get_parent_node(h, &s) != DOM_NO_ERR ||
                !s) {
                dom_node_unref(h);
                return CSS_OK;
            }
            dom_node_unref(h);
            h = s;
        }
    }
}

static css_error nv_padre(void *pw, void *nodo, const css_qname *qn,
                          void **res) {
    dom_node *h = 0, *p = 0;
    char nb[16];
    const uint8_t *q;
    uint32_t m, i;
    (void)pw;
    *res = 0;
    if (!nodo || !qn || !qn->name) return CSS_OK;
    q = lwc_string_data(qn->name);
    m = lwc_string_length(qn->name);
    if (m > 15 || !m) return CSS_OK;
    for (i = 0; i < m; i++) nb[i] = (char)q[i];
    nb[m] = 0;
    if (dom_node_get_parent_node((dom_node *)nodo, &p) != DOM_NO_ERR ||
        !p)
        return CSS_OK;
    if (nv_mismo_nom(p, nb))
        h = p;
    else
        dom_node_unref(p);
    *res = h;
    return CSS_OK;
}

static css_error nv_hermano(void *pw, void *nodo, const css_qname *qn,
                            void **res) {
    dom_node *h = 0, *ant = 0;
    char nb[16];
    const uint8_t *p;
    uint32_t m, i;
    (void)pw;
    *res = 0;
    if (!nodo || !qn || !qn->name) return CSS_OK;
    p = lwc_string_data(qn->name);
    m = lwc_string_length(qn->name);
    if (m > 15 || !m) return CSS_OK;
    for (i = 0; i < m; i++) nb[i] = (char)p[i];
    nb[m] = 0;
    if (dom_node_get_previous_sibling((dom_node *)nodo, &ant) !=
        DOM_NO_ERR || !ant)
        return CSS_OK;
    if (nv_mismo_nom(ant, nb))
        h = ant;
    else
        dom_node_unref(ant);
    *res = h;
    return CSS_OK;
}

static css_error nv_hermano_gen(void *pw, void *nodo,
                               const css_qname *qn, void **res) {
    dom_node *h = 0;
    char nb[16];
    const uint8_t *p;
    uint32_t m, i;
    (void)pw;
    *res = 0;
    if (!nodo || !qn || !qn->name) return CSS_OK;
    p = lwc_string_data(qn->name);
    m = lwc_string_length(qn->name);
    if (m > 15 || !m) return CSS_OK;
    for (i = 0; i < m; i++) nb[i] = (char)p[i];
    nb[m] = 0;
    if (dom_node_get_previous_sibling((dom_node *)nodo, &h) !=
        DOM_NO_ERR || !h)
        return CSS_OK;
    for (;;) {
        if (nv_mismo_nom(h, nb)) {
            *res = h;
            return CSS_OK;
        }
        {
            dom_node *s = 0;
            if (dom_node_get_previous_sibling(h, &s) != DOM_NO_ERR ||
                !s) {
                dom_node_unref(h);
                return CSS_OK;
            }
            dom_node_unref(h);
            h = s;
        }
    }
}

static css_error nv_padre_cual(void *pw, void *nodo, void **res) {
    dom_node *h = 0;
    (void)pw;
    *res = 0;
    if (!nodo) return CSS_OK;
    if (dom_node_get_parent_node((dom_node *)nodo, &h) != DOM_NO_ERR ||
        !h)
        return CSS_OK;
    *res = h;
    return CSS_OK;
}

static css_error nv_hermano_cual(void *pw, void *nodo, void **res) {
    dom_node *h = 0;
    (void)pw;
    *res = 0;
    if (!nodo) return CSS_OK;
    if (dom_node_get_previous_sibling((dom_node *)nodo, &h) !=
        DOM_NO_ERR || !h)
        return CSS_OK;
    *res = h;
    return CSS_OK;
}

static css_error nv_tiene_nom(void *pw, void *nodo,
                              const css_qname *qn, bool *ok) {
    char me[16], el[16];
    const uint8_t *p;
    uint32_t m, i;
    (void)pw;
    *ok = false;
    if (!nodo || !qn || !qn->name) return CSS_OK;
    if (nv_nom_el(nodo, me)) return CSS_OK;
    p = lwc_string_data(qn->name);
    m = lwc_string_length(qn->name);
    if (m > 15) return CSS_OK;
    for (i = 0; i < m; i++) el[i] = (char)p[i];
    el[m] = 0;
    *ok = !u_strcmp(me, el);
    return CSS_OK;
}

static css_error nv_tiene_clase(void *pw, void *nodo,
                                lwc_string *nom, bool *ok) {
    char cls[256], want[64];
    const uint8_t *p;
    uint32_t m, i;
    int j;
    (void)pw;
    *ok = false;
    if (!nodo || !nom) return CSS_OK;
    if (nv_atributo((dom_node *)nodo, "class", cls,
                    (int)sizeof(cls)))
        return CSS_OK;
    p = lwc_string_data(nom);
    m = lwc_string_length(nom);
    if (m > 63 || !m) return CSS_OK;
    for (i = 0; i < m; i++) want[i] = (char)p[i];
    want[m] = 0;
    j = 0;
    while (cls[j]) {
        char tok[64];
        int t = 0;
        while (cls[j] == ' ' || cls[j] == '\t') j++;
        if (!cls[j]) break;
        while (cls[j] && cls[j] != ' ' && cls[j] != '\t' && t < 63)
            tok[t++] = cls[j++];
        tok[t] = 0;
        if (t && !u_strcmp(tok, want)) {
            *ok = true;
            return CSS_OK;
        }
    }
    return CSS_OK;
}

static css_error nv_tiene_id(void *pw, void *nodo, lwc_string *nom,
                             bool *ok) {
    char buf[128], want[128];
    const uint8_t *p;
    uint32_t m, i;
    (void)pw;
    *ok = false;
    if (!nodo || !nom) return CSS_OK;
    if (nv_atributo((dom_node *)nodo, "id", buf,
                    (int)sizeof(buf)))
        return CSS_OK;
    p = lwc_string_data(nom);
    m = lwc_string_length(nom);
    if (m > 127) return CSS_OK;
    for (i = 0; i < m; i++) want[i] = (char)p[i];
    want[m] = 0;
    *ok = !u_strcmp(buf, want);
    return CSS_OK;
}

static int nv_compara_atr(dom_node *n, const css_qname *qn,
                          const char *op, lwc_string *val) {
    char buf[256], want[256];
    const uint8_t *p;
    uint32_t m, i, qm;
    const uint8_t *q;
    char nm[16];
    if (!n || !qn || !qn->name || !val || !op) return 0;
    q = lwc_string_data(qn->name);
    qm = lwc_string_length(qn->name);
    if (qm > 15 || !qm) return 0;
    for (i = 0; i < qm; i++) nm[i] = (char)q[i];
    nm[qm] = 0;
    p = lwc_string_data(val);
    m = lwc_string_length(val);
    if (m > 255) return 0;
    for (i = 0; i < m; i++) want[i] = (char)p[i];
    want[m] = 0;
    if (nv_atributo(n, nm, buf, (int)sizeof(buf))) return 0;
    if (!u_strcmp(op, "=")) return !u_strcmp(buf, want);
    if (!u_strcmp(op, "~=")) {
        int j = 0;
        while (buf[j]) {
            char tok[256];
            int t = 0;
            while (buf[j] == ' ' || buf[j] == '\t') j++;
            if (!buf[j]) break;
            while (buf[j] && buf[j] != ' ' && buf[j] != '\t' &&
                   t < 255)
                tok[t++] = buf[j++];
            tok[t] = 0;
            if (t && !u_strcmp(tok, want)) return 1;
        }
        return 0;
    }
    if (!u_strcmp(op, "|=")) {
        int j = 0;
        while (want[j] && buf[j] && want[j] == buf[j]) j++;
        return want[j] == 0 && (buf[j] == 0 || buf[j] == '-');
    }
    if (!u_strcmp(op, "^=")) {
        int j = 0;
        while (want[j] && buf[j] && want[j] == buf[j]) j++;
        return want[j] == 0;
    }
    if (!u_strcmp(op, "$=")) {
        int lb = 0, lw = 0, j;
        while (buf[lb]) lb++;
        while (want[lw]) lw++;
        if (!lw || lw > lb) return 0;
        for (j = 0; j < lw; j++) {
            if (buf[lb - lw + j] != want[j]) return 0;
        }
        return 1;
    }
    if (!u_strcmp(op, "*=")) {
        int lb = 0, lw = 0, j;
        while (buf[lb]) lb++;
        while (want[lw]) lw++;
        if (!lw || lw > lb) return 0;
        for (j = 0; j + lw <= lb; j++) {
            if (!u_memcmp(buf + j, want, (int)lw)) return 1;
        }
        return 0;
    }
    return 0;
}

static css_error nv_atr(void *pw, void *nodo, const css_qname *qn,
                        bool *ok) {
    const uint8_t *p;
    uint32_t m, i;
    char nm[16], probe[2];
    (void)pw;
    *ok = false;
    if (!nodo || !qn || !qn->name) return CSS_OK;
    p = lwc_string_data(qn->name);
    m = lwc_string_length(qn->name);
    if (m > 15 || !m) return CSS_OK;
    for (i = 0; i < m; i++) nm[i] = (char)p[i];
    nm[m] = 0;
    probe[0] = 0;
    *ok = !nv_atributo((dom_node *)nodo, nm, probe, 2);
    return CSS_OK;
}

#define NV_ATR_OP(nom, ops)                                            \
static css_error nv_atr_##nom(void *pw, void *nodo,                    \
                              const css_qname *qn,                    \
                              lwc_string *val, bool *ok) {            \
    (void)pw;                                                         \
    *ok = nv_compara_atr((dom_node *)nodo, qn, ops, val) ?            \
        true : false;                                                 \
    return CSS_OK;                                                    \
}
NV_ATR_OP(eq, "=")
NV_ATR_OP(incl, "~=")
NV_ATR_OP(dash, "|=")
NV_ATR_OP(pref, "^=")
NV_ATR_OP(suf, "$=")
NV_ATR_OP(sub, "*=")

static css_error nv_es_raiz(void *pw, void *nodo, bool *ok) {
    dom_node *h = 0;
    (void)pw;
    *ok = false;
    if (!nodo) return CSS_OK;
    if (dom_node_get_parent_node((dom_node *)nodo, &h) != DOM_NO_ERR)
        return CSS_OK;
    *ok = h == 0 ? true : false;
    if (h) dom_node_unref(h);
    return CSS_OK;
}

static css_error nv_n_hermanos(void *pw, void *nodo, bool mismo,
                               bool despues, int32_t *n) {
    dom_node *padre = 0, *k = 0;
    char me[16];
    int c = 0, pasado = 0;
    (void)pw;
    *n = 0;
    if (!nodo) return CSS_OK;
    if (mismo && nv_nom_el(nodo, me)) return CSS_OK;
    if (dom_node_get_parent_node((dom_node *)nodo, &padre) !=
        DOM_NO_ERR || !padre)
        return CSS_OK;
    if (dom_node_get_first_child(padre, &k) != DOM_NO_ERR || !k) {
        dom_node_unref(padre);
        return CSS_OK;
    }
    for (;;) {
        if (k == (dom_node *)nodo) {
            pasado = 1;
        } else {
            int cuenta = despues ? pasado : !pasado;
            if (cuenta) {
                dom_node_type t;
                if (dom_node_get_node_type(k, &t) == DOM_NO_ERR &&
                    t == DOM_ELEMENT_NODE &&
                    (!mismo || nv_mismo_nom(k, me)))
                    c++;
            }
        }
        {
            dom_node *s = 0;
            if (dom_node_get_next_sibling(k, &s) != DOM_NO_ERR ||
                !s) {
                dom_node_unref(k);
                break;
            }
            dom_node_unref(k);
            k = s;
        }
    }
    dom_node_unref(padre);
    *n = (int32_t)c;
    return CSS_OK;
}

static css_error nv_es_vacio_css(void *pw, void *nodo, bool *ok) {
    dom_node *h = 0;
    (void)pw;
    *ok = false;
    if (!nodo) return CSS_OK;
    if (dom_node_get_first_child((dom_node *)nodo, &h) != DOM_NO_ERR)
        return CSS_OK;
    *ok = h == 0 ? true : false;
    if (h) dom_node_unref(h);
    return CSS_OK;
}

static css_error nv_es_enlace(void *pw, void *nodo, bool *ok) {
    char buf[2];
    (void)pw;
    *ok = false;
    if (!nodo || !nv_mismo_nom(nodo, "a")) return CSS_OK;
    *ok = !nv_atributo((dom_node *)nodo, "href", buf, 2);
    return CSS_OK;
}

static css_error nv_falso(void *pw, void *nodo, bool *ok) {
    (void)pw;
    (void)nodo;
    *ok = false;
    return CSS_OK;
}

static css_error nv_lang(void *pw, void *nodo, lwc_string *lang,
                         bool *ok) {
    (void)pw;
    (void)nodo;
    (void)lang;
    *ok = false;
    return CSS_OK;
}

static css_error nv_sin_hints(void *pw, void *nodo, uint32_t *n,
                              css_hint **h) {
    (void)pw;
    (void)nodo;
    *n = 0;
    *h = 0;
    return CSS_OK;
}

static css_error nv_sin_defecto(void *pw, uint32_t prop,
                                css_hint *hint) {
    (void)pw;
    (void)prop;
    (void)hint;
    return CSS_INVALID;
}

static css_error nv_clases(void *pw, void *nodo,
                           lwc_string ***clases, uint32_t *n) {
    char buf[256];
    int j = 0;
    uint32_t c = 0;
    lwc_string **tab;
    (void)pw;
    *clases = 0;
    *n = 0;
    if (!nodo) return CSS_OK;
    /* solo elementos (nv_atributo ya lo exige, pero el scratch
       buf se reutiliza: filtra antes) */
    if (nv_nom_el(nodo, buf)) return CSS_OK;
    if (nv_atributo((dom_node *)nodo, "class", buf,
                    (int)sizeof(buf)))
        return CSS_OK;
    tab = (lwc_string **)u_malloc(16 * (int)sizeof(lwc_string *));
    if (!tab) return CSS_NOMEM;
    j = 0;
    while (buf[j] && c < 16) {
        char tok[64];
        int t = 0;
        while (buf[j] == ' ' || buf[j] == '\t') j++;
        if (!buf[j]) break;
        while (buf[j] && buf[j] != ' ' && buf[j] != '\t' &&
               t < 63)
            tok[t++] = buf[j++];
        tok[t] = 0;
        if (t) {
            lwc_string *s = 0;
            if (lwc_intern_string(tok, (size_t)t, &s) !=
                lwc_error_ok || !s) {
                u_free(tab);
                return CSS_NOMEM;
            }
            /* ref propia en el registro (libcss libera la suya) */
            nv_ref_guarda(lwc_string_ref(s));
            tab[c++] = s;
        }
    }
    if (c) {
        *clases = tab;
        *n = c;
        if (NV_ntab2 < NV_MAXTAB)
            NV_tabs[NV_ntab2++] = tab;
        /* si el registro esta lleno, la tabla se pierde (fuga
           acotada) pero libcss sigue viendo memoria valida */
    } else {
        u_free(tab);
    }
    return CSS_OK;
}

static css_error nv_id(void *pw, void *nodo, lwc_string **id) {
    char buf[128];
    int i = 0;
    (void)pw;
    *id = 0;
    if (!nodo) return CSS_OK;
    if (nv_atributo((dom_node *)nodo, "id", buf,
                    (int)sizeof(buf)))
        return CSS_OK;
    while (buf[i]) i++;
    if (!i) return CSS_OK;
    if (lwc_intern_string(buf, (size_t)i, id) != lwc_error_ok)
        return CSS_NOMEM;
    /* ref propia en el registro (libcss libera la suya) */
    nv_ref_guarda(lwc_string_ref(*id));
    return CSS_OK;
}

static css_select_handler NV_sel;
static int NV_sel_ok = 0;

static void nv_sel_init(void) {
    if (NV_sel_ok) return;
    NV_sel.handler_version = CSS_SELECT_HANDLER_VERSION_1;
    NV_sel.node_name = nv_qname;
    NV_sel.node_classes = nv_clases;
    NV_sel.node_id = nv_id;
    NV_sel.named_ancestor_node = nv_ante;
    NV_sel.named_parent_node = nv_padre;
    NV_sel.named_sibling_node = nv_hermano;
    NV_sel.named_generic_sibling_node = nv_hermano_gen;
    NV_sel.parent_node = nv_padre_cual;
    NV_sel.sibling_node = nv_hermano_cual;
    NV_sel.node_has_name = nv_tiene_nom;
    NV_sel.node_has_class = nv_tiene_clase;
    NV_sel.node_has_id = nv_tiene_id;
    NV_sel.node_has_attribute = nv_atr;
    NV_sel.node_has_attribute_equal = nv_atr_eq;
    NV_sel.node_has_attribute_dashmatch = nv_atr_dash;
    NV_sel.node_has_attribute_includes = nv_atr_incl;
    NV_sel.node_has_attribute_prefix = nv_atr_pref;
    NV_sel.node_has_attribute_suffix = nv_atr_suf;
    NV_sel.node_has_attribute_substring = nv_atr_sub;
    NV_sel.node_is_root = nv_es_raiz;
    NV_sel.node_count_siblings = nv_n_hermanos;
    NV_sel.node_is_empty = nv_es_vacio_css;
    NV_sel.node_is_link = nv_es_enlace;
    NV_sel.node_is_visited = nv_falso;
    NV_sel.node_is_hover = nv_falso;
    NV_sel.node_is_active = nv_falso;
    NV_sel.node_is_focus = nv_falso;
    NV_sel.node_is_enabled = nv_falso;
    NV_sel.node_is_disabled = nv_falso;
    NV_sel.node_is_checked = nv_falso;
    NV_sel.node_is_target = nv_falso;
    NV_sel.node_is_lang = nv_lang;
    NV_sel.node_presentational_hint = nv_sin_hints;
    NV_sel.ua_default_for_property = nv_sin_defecto;
    NV_sel.set_libcss_node_data = nv_set_dato;
    NV_sel.get_libcss_node_data = nv_get_dato;
    NV_sel_ok = 1;
}

/* ---- contexto CSS global ---- */
static css_select_ctx *NV_ctx = 0;
static css_stylesheet *NV_hoja = 0;
static css_unit_ctx NV_uctx;
static css_media NV_media;
static int NV_css_ok = 0;

/* Hito 6: reglas de agente de usuario (enlaces azules subrayados,
   negrita de titulares, como NetSurf). Se fusionan DELANTE de la
   hoja <style> en una sola stylesheet: el autor gana por orden y
   por especificidad; la cascada multi-hoja queda fuera. */
static const char NV_UA_CSS[] =
    "a:link{color:#0000ee;text-decoration:underline}"
    "b,strong,h1,h2,h3,h4,h5,h6{font-weight:bold}"
    "h1{font-size:28px;margin-bottom:12px}"
    "h2{font-size:22px;margin-bottom:10px}"
    "h3{font-size:19px;margin-bottom:8px}"
    "h4{font-size:17px;margin-bottom:6px}"
    "h5{font-size:15px;margin-bottom:4px}"
    "h6{font-size:14px;margin-bottom:4px}"
    "p{margin-bottom:10px}"
    "ul,ol,dl,blockquote,pre,table{margin-bottom:10px}"
    "small{font-size:13px}"
    "big{font-size:19px}";

static css_error nv_css_res(void *pw, const char *base,
                            lwc_string *rel, lwc_string **abs) {
    (void)pw;
    (void)base;
    *abs = lwc_string_ref(rel);
    return CSS_OK;
}

static void nv_css_fin(void) {
    if (NV_ctx) {
        css_select_ctx_destroy(NV_ctx);
        NV_ctx = 0;
    }
    if (NV_hoja) {
        css_stylesheet_destroy(NV_hoja);
        NV_hoja = 0;
    }
    NV_css_ok = 0;
}

/* crea ctx + hoja unica (UA delante + <style> capturado).
   Hito 6: se probo ctx separado para la UA (ORIGIN_UA) pero la
   cascada multi-hoja no aplicaba bien el inline; con una sola
   hoja todo casa. Se documenta como limite. */
static int nv_css_ini(const char *css, int n) {
    css_stylesheet_params p;
    css_error e;
    nv_css_fin();
    if (css_select_ctx_create(&NV_ctx) != CSS_OK || !NV_ctx)
        return -1;
    p.params_version = CSS_STYLESHEET_PARAMS_VERSION_1;
    p.level = CSS_LEVEL_21;
    p.charset = "UTF-8";
    p.url = "http://netsurf/";
    p.title = 0;
    p.allow_quirks = false;
    p.inline_style = false;
    p.resolve = nv_css_res;
    p.resolve_pw = 0;
    p.import = 0;
    p.import_pw = 0;
    p.color = 0;
    p.color_pw = 0;
    p.font = 0;
    p.font_pw = 0;
    if (css_stylesheet_create(&p, &NV_hoja) != CSS_OK || !NV_hoja) {
        nv_css_fin();
        return -1;
    }
    e = css_stylesheet_append_data(NV_hoja,
                                   (const uint8_t *)NV_UA_CSS,
                                   (size_t)(sizeof(NV_UA_CSS) - 1));
    if (e != CSS_OK && e != CSS_NEEDDATA) {
        nv_css_fin();
        return -1;
    }
    if (n > 0 && css) {
        e = css_stylesheet_append_data(NV_hoja,
                                       (const uint8_t *)css,
                                       (size_t)n);
        if (e != CSS_OK && e != CSS_NEEDDATA) {
            nv_css_fin();
            return -1;
        }
    }
    if (css_stylesheet_data_done(NV_hoja) != CSS_OK) {
        nv_css_fin();
        return -1;
    }
    if (css_select_ctx_append_sheet(NV_ctx, NV_hoja,
                                    CSS_ORIGIN_AUTHOR,
                                    "screen") != CSS_OK) {
        nv_css_fin();
        return -1;
    }
    {
        int i;
        uint8_t *b = (uint8_t *)&NV_uctx;
        for (i = 0; i < (int)sizeof(NV_uctx); i++) b[i] = 0;
        b = (uint8_t *)&NV_media;
        for (i = 0; i < (int)sizeof(NV_media); i++) b[i] = 0;
    }
    NV_uctx.viewport_width = INTTOFIX(640);
    NV_uctx.viewport_height = INTTOFIX(460);
    NV_uctx.font_size_default = INTTOFIX(16);
    NV_uctx.font_size_minimum = 0;
    NV_uctx.device_dpi = INTTOFIX(96);
    NV_uctx.root_style = 0;
    NV_uctx.pw = 0;
    /* measure es const: ya quedo a 0 con el bucle de arriba */
    NV_media.type = CSS_MEDIA_SCREEN;
    NV_media.width = INTTOFIX(640);
    NV_media.height = INTTOFIX(460);
    NV_css_ok = 1;
    return 0;
}

/* lee color/fondo del estilo calculado; -1 si no fijado.
   Hito 6: un fondo con alfa 0 es transparente -> se hereda (-1);
   asi el color inicial no pinta bandas negras. */
static void nv_colores(css_computed_style *st, int *fg, int *bg) {
    css_color c;
    *fg = -1;
    *bg = -1;
    if (!st) return;
    if (css_computed_color(st, &c) == CSS_COLOR_COLOR)
        *fg = (int)(c & 0xFFFFFF);
    if (css_computed_background_color(st, &c) ==
        CSS_BACKGROUND_COLOR_COLOR &&
        (c & 0xFF000000u) != 0)
        *bg = (int)(c & 0xFFFFFF);
}

/* ---- layout de texto ---- */
/* v2.4.3-browser: tamano de fuente vigente (CSS font-size) y metrica
   de la fila. Las filas miden distinto segun su tamano. */
static int NV_px = 16;
static char NV_titulo[NV_MAXTITULO];
static int NV_fg = -1, NV_bg = -1;
extern char fuente_datos[];
extern char fuente_fin[];

/* v2.8: texto proporcional propio. El contenido se envuelve por
   ancho medido (NV_MAXW px) y las filas miden NV_FH px (metrica de
   la fuente a NV_PX). Los campos siguen en celdas de 8 px para su
   valor en mapa de bits; solo su posicion X se mide. */
#define NV_PX 16
#define NV_MAXW 600
static int NV_FH = 16;
static int NV_asc = 12;
static int NV_CELDA = 8;   /* avance medio para estimar cajas */
/* v2.9-flex: tope de wrap vigente (NV_MAXW fuera de flex; fin de
   columna dentro de un item). Entero, sin FPU. */
static int NV_wrap = NV_MAXW;

/* Abre la fuente enlazada; fija fila y ascenso. Sin video tambien
   vale (solo tablas en memoria): el KAT -p envuelve con lo mismo. */
static void nv_fuente_ini(void) {
    int tam = (int)(fuente_fin - fuente_datos);
    NV_FH = 16;
    NV_asc = 12;
    if (tam > 100000 &&
        !ttf_abre((const unsigned char *)fuente_datos, tam)) {
        int fh = ttf_alto_linea(NV_PX);
        int asc = ttf_ascenso(NV_PX);
        if (fh >= 8 && fh <= 64) NV_FH = fh;
        if (asc >= 6 && asc <= NV_FH) NV_asc = asc;
        {
            int cm = ttf_ancho("abcdefghijklmnopqrstuvwxyz",
                               26, NV_PX);
            if (cm > 26) NV_CELDA = cm / 26;
        }
    }
}
static int NV_pend_esp = 0;
/* Hito 6: subrayado (contador: <a> anidados), fondo de bloque
   explicito (contador) y alineacion (0 izq, 1 centro, 2 der) */
static int NV_sub = 0, NV_bgexp = 0, NV_al = 0, NV_b = 0;
/* ultimo estilo calculado: decoracion, bg explicito, alineacion */
static int NV_last_dec = 0, NV_last_bgexp = 0, NV_last_al = -1;
static int NV_last_bold = 0, NV_last_fgset = 0;
/* v2.4.3-browser: margen inferior/tamano de fuente del nodo (px). */
static int NV_last_mb = 0, NV_last_px = 0;
/* v2.9-flex/grid: display del ultimo nodo (1 = flex en fila,
   2 = cuadricula) y hueco entre items (-1 = sin fijar). */
static int NV_last_disp = 0;
static int NV_last_gap = -1;
/* Hueco vigente en el contenedor (16 si el CSS no lo fija). */
static int NV_gap = 16;

/* enlaces (Hito 4): filas [f0,f1] -> URL navegable.
   Hito 6: columnas [c0,c1] del subrayado (celdas de texto). */
#define NV_MAXENL 128
typedef struct {
    int f0, f1, c0, c1;
    char url[256];
} nv_enl_t;
static nv_enl_t NV_enl[NV_MAXENL];
static int NV_nenl = 0, NV_foco_enl = -1;

/* formularios (v2.7): GET/POST sin JS. Los campos se pintan en linea
   como cajas ([____], [Enviar], [X]) y comparten el anillo de foco
   con los enlaces. textarea/select se reconocen pero aun no se
   editan (fase 2). */
#define NV_MAXFORM 8
#define NV_MAXCAMP 48
#define NV_CAMPO_TAM 120
#define NV_CAMPO_ANCHO 24
typedef struct {
    char accion[NV_MAXURL + 1];
    int metodo;                 /* 0 get, 1 post */
} nv_form_t;
typedef struct {
    int form;                   /* indice en NV_forms o -1 */
    char nombre[64];
    int tipo;                   /* 0 texto, 1 clave, 2 oculto,
                                   3 enviar, 4 caja, 5 area,
                                   6 lista, 7 radio, 8 reponer,
                                   9 nada (boton inerte) */
    char valor[NV_CAMPO_TAM + 1];
    int pos;                    /* cursor en valor (o seleccion) */
    int marca;                  /* caja marcada */
    int fila, col;              /* caja en el texto */
    int ancho;                  /* ancho caja en celdas */
    int alto;                   /* filas que ocupa (area) */
    char ini[NV_CAMPO_TAM + 1]; /* valor inicial (reset) */
    int mini;                   /* marca inicial */
    int pini;                   /* pos/seleccion inicial */
    char ops[6][32];            /* opciones de la lista */
    int nopc;                   /* opciones */
} nv_campo_t;
static nv_form_t NV_forms[NV_MAXFORM];
static int NV_nforms = 0;
static nv_campo_t NV_campos[NV_MAXCAMP];
static int NV_ncampos = 0, NV_foco_campo = -1;
/* pila de formularios abiertos durante el recorrido */
static int NV_pila_form[4];
static int NV_npila_form = 0;

/* historial (Hito 4): pila de URLs con scroll por entrada */
#define NV_MAXHIST 16
static char NV_hist[NV_MAXHIST][NV_MAXURL + 1];
static int NV_hscroll[NV_MAXHIST];
static int NV_nhist = 0, NV_ihist = -1;

/* base para resolver relativas + ultimo resultado de red */
static char NV_base[NV_MAXURL + 1];
static char NV_tmpurl[NV_MAXURL + 1];
static char NV_red[64];
static int NV_ult_cod = 0, NV_ult_tam = 0, NV_ult_det = 0;
/* v2.4.3-browser: redireccion sin JS. <meta http-equiv="refresh"> y el
   reto anti-bot de Marginalia (enlace con sst=) se siguen solos en
   nv_navegar, max 2 saltos. */
static char NV_meta_url[NV_MAXURL + 1];
static int NV_meta_seg = 0;

/* ---- imagenes (Hito 5): <img> BMP/GIF, pixeles en heap ---- */
#define NV_MAXIMG 16
#define NV_IMG_MAXPX 1000000   /* tope de decodificacion (luego se reduce) */
#define NV_IMG_MAXENC 2097152  /* tope codificado al descargar (dinamico) */
typedef struct {
    int w, h;
    unsigned char *px;         /* RGB, w*h*3 (u_malloc) o 0 */
    int fila;                  /* primera fila de texto que ocupa */
} nv_img_t;
static nv_img_t NV_img[NV_MAXIMG];
static int NV_nimg = 0;
static int NV_ninline = 0;     /* elementos con style= aplicado */
/* v2.4.3-browser: presupuesto de imagenes por pagina (10 ms ticks).
   El texto es lo primero; una pagina con CDNs lentos no se queda
   colgada segundos por cada <img>. */
static unsigned NV_img_t0 = 0;
static int NV_img_agotado = 0;

/* ---- v2.5: ventana deslizante de layout para documentos enormes ----
 * Cuando filas/texto llenan (poda en streaming), se descartan las
 * filas del medio conservando la cabecera fijada (primeros 64 KB de
 * texto: la vista inicial) y la cola reciente; el alto descartado se
 * suma como hueco en NV_fy para que el scroll conserve la altura
 * total. Enlaces/campos/imagenes se compactan y desplazan. */
#define NV_PIN_TEXTO (64 * 1024)
static int NV_y_hueco = 0;          /* alto descartado (entre pin y cola) */
static int NV_filas_soltadas = 0;   /* filas descartadas en total */
static int NV_ult_intento_filas = -1, NV_ult_intento_txt = -1;
static void nv_fy_reconstruye(void);   /* cuerpo tras NV_pu (3953) */
static int nv_ventana_desliza(void);

static void nv_linea_nueva(void) {
    if (NV_nfilas >= NV_MAXFILAS && !nv_ventana_desliza()) return;
    NV_filas[NV_nfilas].ini = NV_ntxt;
    NV_filas[NV_nfilas].len = 0;
    NV_filas[NV_nfilas].fg = NV_fg;
    NV_filas[NV_nfilas].bg = NV_bg;
    NV_filas[NV_nfilas].estilo = 0;
    NV_filas[NV_nfilas].img = -1;
    NV_filas[NV_nfilas].sub = 0;
    NV_filas[NV_nfilas].full = NV_bgexp > 0;
    NV_filas[NV_nfilas].al = NV_al;
    NV_filas[NV_nfilas].bd = NV_b > 0;
    NV_filas[NV_nfilas].px = NV_px;
    {
        int a = ttf_alto_linea(NV_px);
        if (a < 8) a = 8;
        if (a > 64) a = 64;
        NV_filas[NV_nfilas].alto = a;
    }
}

static void nv_salto(void) {
    if (NV_nfilas >= NV_MAXFILAS && !nv_ventana_desliza()) return;
    NV_pend_esp = 0;
    NV_filas[NV_nfilas].len = NV_ntxt - NV_filas[NV_nfilas].ini;
    NV_nfilas++;
    nv_linea_nueva();
}

/* bloque: si la linea actual tiene texto, la cierra */
static void nv_bloque(void) {
    if (NV_nfilas >= NV_MAXFILAS && !nv_ventana_desliza()) return;
    NV_pend_esp = 0;
    if (NV_ntxt > NV_filas[NV_nfilas].ini)
        nv_salto();
    else {
        int a;
        NV_filas[NV_nfilas].fg = NV_fg;
        NV_filas[NV_nfilas].bg = NV_bg;
        /* Hito 6: la fila vacia adopta el contexto del bloque */
        NV_filas[NV_nfilas].full = NV_bgexp > 0;
        NV_filas[NV_nfilas].al = NV_al;
        /* v2.4.3-browser: la fila vacia adopta el tamano del bloque
           (puede haber cambiado desde que se creo). */
        NV_filas[NV_nfilas].px = NV_px;
        a = ttf_alto_linea(NV_px);
        if (a < 8) a = 8;
        if (a > 64) a = 64;
        if (NV_filas[NV_nfilas].alto < a)
            NV_filas[NV_nfilas].alto = a;
    }
}

/* v2.4.3-browser: fila separadora del margen inferior de un bloque. */
static void nv_espacio(int px) {
    if (px <= 0 || NV_nfilas >= NV_MAXFILAS) {
        if (px <= 0) return;
        if (!nv_ventana_desliza()) return;
    }
    if (NV_ntxt > NV_filas[NV_nfilas].ini)
        nv_salto();
    if (NV_nfilas >= NV_MAXFILAS) return;
    NV_filas[NV_nfilas].px = NV_px;
    if (px > 64) px = 64;
    NV_filas[NV_nfilas].alto = px;
    nv_salto();
}

static int nv_ancho_linea(void) {
    return NV_ntxt - NV_filas[NV_nfilas].ini;
}

/* v2.8: ancho medido de la fila actual (bytes UTF-8). */
static int nv_ancho_px(void) {
    int ini = NV_filas[NV_nfilas].ini;
    return ttf_ancho((const char *)NV_txt + ini, NV_ntxt - ini,
                     NV_filas[NV_nfilas].px);
}

/* Ancho de los primeros n bytes de la fila f (n recortado). */
static int nv_ancho_hasta(int f, int n) {
    int len;
    if (f < 0 || f >= NV_nfilas) return 0;
    len = NV_filas[f].len;
    if (n > len) n = len;
    if (n < 0) n = 0;
    return ttf_ancho((const char *)NV_txt + NV_filas[f].ini, n,
                     NV_filas[f].px);
}

/* Bytes de la fila f que caben en maxw sin partir UTF-8 (max 159). */
static int nv_ajusta(int f, int maxw) {
    int len, ini, lo, hi, mid, w;
    if (f < 0 || f >= NV_nfilas) return 0;
    if (maxw < 0) maxw = 0;
    len = NV_filas[f].len;
    if (len > 159) len = 159;
    ini = NV_filas[f].ini;
    lo = 0;
    hi = len;
    while (lo < hi) {
        mid = (lo + hi + 1) / 2;
        w = ttf_ancho((const char *)NV_txt + ini, mid,
                      NV_filas[f].px);
        if (w <= maxw)
            lo = mid;
        else
            hi = mid - 1;
    }
    while (lo > 0 &&
           ((NV_txt[ini + lo] & 0xC0) == 0x80))
        lo--;
    return lo;
}

/* 1 si la cola de la fila actual es secuencia UTF-8 incompleta. */
static int nv_cola_incompleta(void) {
    int ini = NV_filas[NV_nfilas].ini;
    int len = NV_ntxt - ini, cont = 0;
    unsigned char c;
    if (len <= 0) return 0;
    while (len - 1 - cont >= 0 &&
           ((NV_txt[ini + len - 1 - cont] & 0xC0) == 0x80)) {
        cont++;
        if (cont >= 3) break;
    }
    if (ini + len - 1 - cont < ini) return 0;
    c = NV_txt[ini + len - 1 - cont];
    if (c < 0x80) return 0;
    if (c >= 0xC2 && c <= 0xDF) return cont < 1;
    if (c >= 0xE0 && c <= 0xEF) return cont < 2;
    if (c >= 0xF0 && c <= 0xF4) return cont < 3;
    return 0;
}

/* Bytes del ultimo caracter de la fila actual (1..4). */
static int nv_ultimo_car(void) {
    int ini = NV_filas[NV_nfilas].ini;
    int len = NV_ntxt - ini, j = 1;
    if (len <= 0) return 0;
    while (j < len && j < 4 &&
           ((NV_txt[ini + len - j] & 0xC0) == 0x80))
        j++;
    return j;
}

/* vuelca un byte al buffer (con wrap medido); devuelve 0 si no cabe */
static void nv_pon_byte(unsigned char c) {
    if (NV_nfilas >= NV_MAXFILAS && !nv_ventana_desliza()) return;
    if (c == '\n') {
        nv_salto();
        return;
    }
    if (NV_ntxt >= NV_MAXTEXTO - 1 && !nv_ventana_desliza()) return;
    if (NV_ntxt >= NV_MAXTEXTO - 1) return;
    /* v2.8: el wrap es por ancho medido, no por celdas. No parte
       UTF-8: si la cola queda incompleta y el exceso es poco, el
       caracter entero pasa a esta fila. */
    NV_txt[NV_ntxt++] = c;
    {
        int ini = NV_filas[NV_nfilas].ini;
        int w = ttf_ancho((const char *)NV_txt + ini,
                          NV_ntxt - ini, NV_filas[NV_nfilas].px);
        if (w > NV_wrap &&
            (!nv_cola_incompleta() || w > NV_wrap + 24)) {
            int j = nv_ultimo_car();
            NV_ntxt -= j;
            nv_salto();
            if (NV_nfilas >= NV_MAXFILAS) return;
            NV_ntxt += j;
            NV_filas[NV_nfilas].fg = NV_fg;
            NV_filas[NV_nfilas].bg = NV_bg;
            if (NV_sub > 0)
                NV_filas[NV_nfilas].sub = 1;
            if (NV_b > 0)
                NV_filas[NV_nfilas].bd = 1;
            return;
        }
    }
    /* Hito 6: la fila adopta el estilo vigente (los elementos en
       linea cambian fg/bg despues de crearla) */
    NV_filas[NV_nfilas].fg = NV_fg;
    NV_filas[NV_nfilas].bg = NV_bg;
    if (NV_sub > 0)
        NV_filas[NV_nfilas].sub = 1;
    if (NV_b > 0)
        NV_filas[NV_nfilas].bd = 1;
}

/* texto normal: colapsa blancos, respeta wrap.
   El espacio pendiente es global: sobrevive a los limites entre
   nodos en linea ("de "<b>"prueba" -> "de prueba"). */
static void nv_pon_texto(const unsigned char *p, int n, int pre) {
    int i;
    for (i = 0; i < n; i++) {
        unsigned char c = p[i];
        if (c == '\r') continue;
        if (pre) {
            if (c == '\t') c = ' ';
            NV_pend_esp = 0;
            nv_pon_byte(c == '\n' ? (unsigned char)'\n' : c);
            continue;
        }
        if (c == '\n' || c == '\t' || c == ' ') {
            NV_pend_esp = 1;
            continue;
        }
        if (NV_pend_esp) {
            NV_pend_esp = 0;
            if (nv_ancho_linea() > 0)
                nv_pon_byte(' ');
        }
        nv_pon_byte(c);
    }
}

/* id de etiqueta desde nombre en minusculas */
static int nv_id_nom(const char *s) {
    char b[16];
    int i = 0;
    while (s[i] && i < 15) {
        char c = s[i];
        b[i] = (char)(c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c);
        i++;
    }
    b[i] = 0;
    return nv_tag_id(b, i);
}

/* Hito 4: resuelve href contra NV_base en sal[512]. 0 ok, -1 no. */
static int nv_resuelve(const char *ref, char *sal) {
    int i;
    if (!ref || !sal || !ref[0]) return -1;
    /* https absoluta: el resolver de ulib solo acepta http */
    if ((ref[0] == 'h' || ref[0] == 'H') &&
        (ref[1] == 't' || ref[1] == 'T') &&
        (ref[2] == 't' || ref[2] == 'T') &&
        (ref[3] == 'p' || ref[3] == 'P') &&
        (ref[4] == 's' || ref[4] == 'S') &&
        ref[5] == ':' && ref[6] == '/' && ref[7] == '/') {
        i = 0;
        while (ref[i] && ref[i] != '#' && i < 511) {
            sal[i] = ref[i];
            i++;
        }
        sal[i] = 0;
        if (i <= 8) return -1;
        {
            int j = 8;
            while (sal[j] == '/') j++;
            if (!sal[j]) return -1;
        }
        return 0;
    }
    if (!NV_base[0]) return -1;
    if (u_html_resuelve_url(NV_base, ref, sal)) return -1;
    return 0;
}

/* Hito 4: indice del enlace que cubre la fila f, o -1.
   Del ultimo al primero: el mas interno gana. */
static int nv_campo_xy(int ci, int f, int *xo, int *yo);
static int nv_campo_en_px(int f, int lx);
static int nv_enlace_en(int f) {
    int i;
    for (i = NV_nenl - 1; i >= 0; i--) {
        if (f >= NV_enl[i].f0 && f <= NV_enl[i].f1)
            return i;
    }
    return -1;
}

/* v2.7: indice del campo cuya caja cubre el pixel (f, lx), o -1.
   Del ultimo al primero: el mas interno gana. */
static int nv_campo_en_px(int f, int lx) {
    int i;
    for (i = NV_ncampos - 1; i >= 0; i--) {
        if (NV_campos[i].tipo != 2 &&
            f >= NV_campos[i].fila &&
            f < NV_campos[i].fila + NV_campos[i].alto) {
            int bx, by;
            if (!nv_campo_xy(i, f, &bx, &by)) {
                int bw = NV_campos[i].ancho * UG_FW;
                if (lx >= bx && lx < bx + bw) return i;
            }
        }
    }
    return -1;
}

/* nv_es_url vive abajo (carga); avance para nv_imagen */
static int nv_es_url(const char *s);
static void nv_num(int v);

/* ---- imagenes (Hito 5): decodificacion BMP/GIF a heap ---- */
static void nv_img_libera(void) {
    int i;
    for (i = 0; i < NV_nimg; i++) {
        if (NV_img[i].px) u_free(NV_img[i].px);
        NV_img[i].px = 0;
    }
    NV_nimg = 0;
}

static void *nv_bmp_nuevo(int w, int h, unsigned int estado) {
    (void)estado;
    if (w <= 0 || h <= 0 ||
        (unsigned)w * (unsigned)h > (unsigned)NV_IMG_MAXPX)
        return 0;
    return u_malloc((unsigned)(w * h * 4));
}

static void nv_bmp_borra(void *b) {
    u_free(b);
}

static unsigned char *nv_bmp_buf(void *b) {
    return (unsigned char *)b;
}

static void *nv_gif_nuevo(int w, int h) {
    if (w <= 0 || h <= 0 ||
        (unsigned)w * (unsigned)h > (unsigned)NV_IMG_MAXPX)
        return 0;
    return u_malloc((unsigned)(w * h * 4));
}

static void nv_gif_borra(nsgif_bitmap_t *b) {
    u_free(b);
}

static uint8_t *nv_gif_buf(nsgif_bitmap_t *b) {
    return (uint8_t *)b;
}

/* BMP ("BM") o GIF ("GIF8") a RGB en heap. 0 ok. */
static int nv_img_dec_crudo(const unsigned char *d, int n,
                      int *w, int *h, unsigned char **rgb) {
    int i;
    *w = 0;
    *h = 0;
    *rgb = 0;
    if (!d || n < 6) return -1;
    if (d[0] == 'B' && d[1] == 'M') {
        bmp_image img;
        bmp_bitmap_callback_vt vt;
        uint32_t *src;
        unsigned char *dst;
        for (i = 0; i < (int)sizeof(vt); i++)
            ((char *)&vt)[i] = 0;
        vt.bitmap_create = nv_bmp_nuevo;
        vt.bitmap_destroy = nv_bmp_borra;
        vt.bitmap_get_buffer = nv_bmp_buf;
        if (bmp_create(&img, &vt) != BMP_OK) return -1;
        if (bmp_analyse(&img, (size_t)n, (uint8_t *)d) !=
            BMP_OK) {
            bmp_finalise(&img);
            return -1;
        }
        if (img.width < 1 || img.height < 1 ||
            img.width > 4096 || img.height > 4096 ||
            (unsigned)img.width * (unsigned)img.height >
            (unsigned)NV_IMG_MAXPX) {
            bmp_finalise(&img);
            return -1;
        }
        if (bmp_decode(&img) != BMP_OK || !img.decoded ||
            !img.bitmap) {
            bmp_finalise(&img);
            return -1;
        }
        dst = (unsigned char *)u_malloc(
            (unsigned)(img.width * img.height * 3));
        if (!dst) {
            bmp_finalise(&img);
            return -1;
        }
        src = (uint32_t *)img.bitmap;
        for (i = 0; i < (int)(img.width * img.height); i++) {
            uint32_t p = src[i];
            dst[i * 3] = (unsigned char)(p & 0xFF);
            dst[i * 3 + 1] = (unsigned char)((p >> 8) & 0xFF);
            dst[i * 3 + 2] = (unsigned char)((p >> 16) & 0xFF);
        }
        *w = (int)img.width;
        *h = (int)img.height;
        *rgb = dst;
        bmp_finalise(&img);
        return 0;
    }
    if (d[0] == 'G' && d[1] == 'I' && d[2] == 'F') {
        nsgif_t *g = 0;
        nsgif_bitmap_cb_vt vt;
        const nsgif_info_t *inf;
        nsgif_bitmap_t *bm = 0;
        uint8_t *src;
        unsigned char *dst;
        for (i = 0; i < (int)sizeof(vt); i++)
            ((char *)&vt)[i] = 0;
        vt.create = nv_gif_nuevo;
        vt.destroy = nv_gif_borra;
        vt.get_buffer = nv_gif_buf;
        vt.set_opaque = 0;
        vt.test_opaque = 0;
        vt.modified = 0;
        if (nsgif_create(&vt, NSGIF_BITMAP_FMT_R8G8B8A8,
                         &g) != NSGIF_OK || !g)
            return -1;
        if (nsgif_data_scan(g, (uint32_t)n, d) != NSGIF_OK) {
            nsgif_destroy(g);
            return -1;
        }
        nsgif_data_complete(g);
        inf = nsgif_get_info(g);
        if (!inf || inf->width < 1 || inf->height < 1 ||
            inf->frame_count < 1 ||
            (unsigned)inf->width * (unsigned)inf->height >
            (unsigned)NV_IMG_MAXPX) {
            nsgif_destroy(g);
            return -1;
        }
        if (nsgif_frame_decode(g, 0, &bm) != NSGIF_OK || !bm) {
            nsgif_destroy(g);
            return -1;
        }
        dst = (unsigned char *)u_malloc(
            (unsigned)(inf->width * inf->height * 3));
        if (!dst) {
            nsgif_destroy(g);
            return -1;
        }
        src = nv_gif_buf(bm);
        for (i = 0; i < (int)(inf->width * inf->height); i++) {
            dst[i * 3] = src[i * 4];
            dst[i * 3 + 1] = src[i * 4 + 1];
            dst[i * 3 + 2] = src[i * 4 + 2];
        }
        *w = (int)inf->width;
        *h = (int)inf->height;
        *rgb = dst;
        nsgif_destroy(g);
        return 0;
    }
    /* v2.5: PNG (firma 89 50 4E 47) y JPEG (FF D8) propios (imgdec);
       BMP/GIF siguen por libnsbmp/nsgif. Otros: sin decodificador. */
    if (n >= 8 && d[0] == 137 && d[1] == 'P' && d[2] == 'N' &&
        d[3] == 'G') {
        unsigned char *sal = 0;
        int w0 = 0, h0 = 0;
        if (imgdec_png(d, n, 200000, &w0, &h0, &sal))
            return -1;
        if (w0 < 1 || h0 < 1 ||
            (unsigned)w0 * (unsigned)h0 > (unsigned)NV_IMG_MAXPX ||
            !sal) {
            if (sal) u_free(sal);
            return -1;
        }
        *w = w0;
        *h = h0;
        *rgb = sal;
        return 0;
    }
    if (n >= 4 && d[0] == 0xFF && d[1] == 0xD8) {
        unsigned char *sal = 0;
        int w0 = 0, h0 = 0;
        if (imgdec_jpg(d, n, 4000000, &w0, &h0, &sal))
            return -1;
        if (w0 < 1 || h0 < 1 ||
            (unsigned)w0 * (unsigned)h0 > (unsigned)NV_IMG_MAXPX ||
            !sal) {
            if (sal) u_free(sal);
            return -1;
        }
        *w = w0;
        *h = h0;
        *rgb = sal;
        return 0;
    }
    return -1;
}

/* v2.5: tras decodificar, reducir al tamano de pantalla (ancho<=640
   y <=400k px, promediado por bloques enteros) para que una foto
   grande quepa en heap y en los slots; las pequenas quedan intactas.
   Si no hay memoria para la copia reducida, se queda la grande. */
static int nv_img_dec(const unsigned char *d, int n,
                      int *w, int *h, unsigned char **rgb) {
    int rc = nv_img_dec_crudo(d, n, w, h, rgb);
    int f = 1, nw, nh, x, y, dx, dy;
    unsigned char *sal;
    if (rc) return rc;
    while (*w / f > 640) f++;
    while ((long)(*w / f) * (*h / f) > 400000L) f++;
    if (f == 1) return 0;
    nw = (*w + f - 1) / f;
    nh = (*h + f - 1) / f;
    sal = (unsigned char *)u_malloc((unsigned)(nw * nh * 3));
    if (!sal) return 0;
    for (y = 0; y < nh; y++) {
        for (x = 0; x < nw; x++) {
            long sr = 0, sg = 0, sb = 0;
            int cnt = 0;
            for (dy = 0; dy < f; dy++) {
                int sy = y * f + dy;
                if (sy >= *h) break;
                for (dx = 0; dx < f; dx++) {
                    int sx = x * f + dx;
                    const unsigned char *p;
                    if (sx >= *w) break;
                    p = *rgb + (sy * *w + sx) * 3;
                    sr += p[0];
                    sg += p[1];
                    sb += p[2];
                    cnt++;
                }
            }
            if (cnt > 0) {
                unsigned char *q = sal + (y * nw + x) * 3;
                q[0] = (unsigned char)(sr / cnt);
                q[1] = (unsigned char)(sg / cnt);
                q[2] = (unsigned char)(sb / cnt);
            }
        }
    }
    u_free(*rgb);
    *rgb = sal;
    *w = nw;
    *h = nh;
    return 0;
}

/* vuelca <img>: filas de pixeles o texto alt */
static void nv_imagen(dom_node *h) {
    char src[256], alt[128];
    int i, dw, dh, R;
    nv_bloque();
    /* v2.4.3-browser: fuentes reales de imagen en la web actual:
       src, y si falta o es data: (placeholder), data-src /
       data-lazy-src / primer candidato de srcset. */
    src[0] = 0;
    if (nv_atributo(h, "src", src, (int)sizeof(src)) ||
        !src[0] || (src[0] == 'd' && src[1] == 'a' && src[2] == 't' &&
                    src[3] == 'a' && src[4] == ':')) {
        src[0] = 0;
        if (nv_atributo(h, "data-src", src, (int)sizeof(src)) ||
            !src[0])
            if (nv_atributo(h, "data-lazy-src", src,
                            (int)sizeof(src)) || !src[0])
                if (!nv_atributo(h, "srcset", src, (int)sizeof(src))) {
                    int q = 0;
                    while (src[q] && src[q] != ' ' && src[q] != ',' &&
                           src[q] != '\t')
                        q++;
                    src[q] = 0;
                }
    }
    if (!src[0]) {
        if (!nv_atributo(h, "alt", alt, (int)sizeof(alt)) &&
            alt[0])
            nv_pon_texto((const unsigned char *)alt,
                         u_strlen(alt), 0);
        return;
    }
    if (NV_img_t0 && (unsigned)u_ticks() - NV_img_t0 > 4500u)
        NV_img_agotado = 1;
    if (NV_img_agotado || NV_nimg >= NV_MAXIMG) {
        if (!nv_atributo(h, "alt", alt, (int)sizeof(alt)) &&
            alt[0])
            nv_pon_texto((const unsigned char *)alt,
                         u_strlen(alt), 0);
        return;
    }
    if (!nv_resuelve(src, NV_tmpurl) && nv_es_url(NV_tmpurl)) {
        nsfetch_res_t r;
        int ef = NSFETCH_E_RED, intento;
        /* v2.4.3-browser: hasta 3 intentos con pausa (bajo carga del
           host el SYN puede expirar antes de que el servidor acepte;
           el presupuesto de pagina se chequea antes de cada imagen). */
        /* v2.5: descarga dinamica hasta NV_IMG_MAXENC (fotos reales
           superan el buffer fijo de 512K); el bufer se libera tras
           decodificar. Hasta 3 intentos con pausa, salvo cuerpo
           demasiado grande (reintentar no ayuda). */
        for (intento = 0; intento < 3; intento++) {
            ef = nsfetch_get_ck_dyn(NV_tmpurl, &r, NV_IMG_MAXENC,
                                    12000u);
            if (ef == NSFETCH_OK) break;
            r.cuerpo = 0;
            if (ef == NSFETCH_E_CUERPO) break;
            u_dormir(500);
        }
        if (ef == NSFETCH_OK && r.cuerpo && r.tam > 0) {
            int w = 0, hh = 0, dec;
            unsigned char *rgb = 0;
            dec = nv_img_dec((const unsigned char *)r.cuerpo,
                             r.tam, &w, &hh, &rgb);
            u_free((void *)r.cuerpo);
            r.cuerpo = 0;
            if (!dec && NV_nimg < NV_MAXIMG) {
                int slot = NV_nimg++;
                NV_img[slot].w = w;
                NV_img[slot].h = hh;
                NV_img[slot].px = rgb;
                NV_img[slot].fila = NV_nfilas;
                dw = w <= 600 ? w : 600;
                dh = (hh * dw) / w;
                if (dh < 1) dh = 1;
                R = (dh + 15) / 16;
                for (i = 0; i < R; i++) {
                    if (NV_nfilas >= NV_MAXFILAS) break;
                    NV_filas[NV_nfilas].estilo = 3;
                    NV_filas[NV_nfilas].img = slot;
                    /* banda de 16 px (el pintado usa el alto de fila) */
                    NV_filas[NV_nfilas].alto = 16;
                    nv_salto();
                }
                return;
            }
        }
    }
    if (!nv_atributo(h, "alt", alt, (int)sizeof(alt)) && alt[0])
        nv_pon_texto((const unsigned char *)alt,
                     u_strlen(alt), 0);
}

/* v2.9: display y hueco desde el estilo calculado (solo px;
   el resto de unidades cae al hueco por defecto). */
static void nv_lee_display(css_computed_style *st) {
    uint8_t dp;
    css_fixed glen = 0;
    css_unit gunit = CSS_UNIT_PX;
    uint8_t gg;
    if (!st) return;
    dp = css_computed_display(st, false);
    if (dp == CSS_DISPLAY_NONE)
        NV_last_disp = 3;
    else if (dp == CSS_DISPLAY_FLEX ||
        dp == CSS_DISPLAY_INLINE_FLEX)
        NV_last_disp = 1;
    else if (dp == CSS_DISPLAY_GRID ||
        dp == CSS_DISPLAY_INLINE_GRID)
        NV_last_disp = 2;
    gg = css_computed_column_gap(st, &glen, &gunit);
    if (gg == CSS_COLUMN_GAP_SET && gunit == CSS_UNIT_PX) {
        int g = FIXTOINT(glen);
        if (g < 0) g = 0;
        if (g > 64) g = 64;
        NV_last_gap = g;
    }
}

/* v2.4.3-browser: longitud CSS -> px (solo unidades absolutas). */
static int nv_lon_px(css_fixed v, css_unit u) {
    int n = FIXTOINT(v);
    switch (u) {
    case CSS_UNIT_PX: break;
    case CSS_UNIT_PT: n = (n * 96 + 36) / 72; break;
    case CSS_UNIT_PC: n = (n * 16 + 6) / 12; break;
    case CSS_UNIT_IN: n = n * 96; break;
    case CSS_UNIT_CM: n = (n * 378 + 5) / 10; break;
    case CSS_UNIT_MM: n = (n * 378 + 50) / 100; break;
    default: return -1;
    }
    return n;
}

/* Lee font-size y margin-bottom del estilo calculado. */
static void nv_metricas(css_computed_style *st) {
    css_fixed len = 0;
    css_unit u = CSS_UNIT_PX;
    uint8_t fs, mb;
    int n;
    NV_last_px = 0;
    NV_last_mb = 0;
    if (!st) return;
    fs = css_computed_font_size(st, &len, &u);
    if (fs == CSS_FONT_SIZE_DIMENSION) {
        n = nv_lon_px(len, u);
        if (n >= 10) {
            if (n > 40) n = 40;
            NV_px = n;
            NV_last_px = n;
        }
    }
    len = 0;
    u = CSS_UNIT_PX;
    mb = css_computed_margin_bottom(st, &len, &u);
    if (mb == CSS_MARGIN_SET) {
        n = nv_lon_px(len, u);
        if (n > 0) {
            if (n > 32) n = 32;
            NV_last_mb = n;
        }
    }
}

/* aplica el estilo CSS del nodo; actualiza NV_fg/NV_bg */
static void nv_estilo_nodo(dom_node *n) {
    css_select_results *res = 0;
    NV_last_dec = 0;
    NV_last_bgexp = 0;
    NV_last_al = -1;
    NV_last_bold = 0;
    NV_last_fgset = 0;
    NV_last_disp = 0;
    NV_last_gap = -1;
    NV_last_mb = 0;
    NV_last_px = 0;
    if (!NV_css_ok || !n) return;
    if (css_select_style(NV_ctx, n, &NV_uctx, &NV_media, 0,
                         &NV_sel, 0, &res) != CSS_OK || !res)
        return;
    if (res->styles[CSS_PSEUDO_ELEMENT_NONE]) {
        css_computed_style *st =
            res->styles[CSS_PSEUDO_ELEMENT_NONE];
        int fg = -1, bg = -1;
        uint8_t ta, fw;
        nv_colores(st, &fg, &bg);
        if (fg >= 0) {
            NV_fg = fg;
            NV_last_fgset = 1;
            NV_nestilos++;
        }
        if (bg >= 0) {
            NV_bg = bg;
            NV_nestilos++;
            NV_last_bgexp = 1;
        }
        /* Hito 6: subrayado, alineacion y negrita del nodo */
        if (css_computed_text_decoration(st) &
            CSS_TEXT_DECORATION_UNDERLINE)
            NV_last_dec = CSS_TEXT_DECORATION_UNDERLINE;
        ta = css_computed_text_align(st);
        if (ta == CSS_TEXT_ALIGN_CENTER ||
            ta == CSS_TEXT_ALIGN_LIBCSS_CENTER)
            NV_last_al = 1;
        else if (ta == CSS_TEXT_ALIGN_RIGHT ||
                 ta == CSS_TEXT_ALIGN_LIBCSS_RIGHT)
            NV_last_al = 2;
        else if (ta == CSS_TEXT_ALIGN_LEFT ||
                 ta == CSS_TEXT_ALIGN_LIBCSS_LEFT ||
                 ta == CSS_TEXT_ALIGN_JUSTIFY)
            NV_last_al = 0;
        fw = css_computed_font_weight(st);
        if (fw == CSS_FONT_WEIGHT_BOLD ||
            fw == CSS_FONT_WEIGHT_BOLDER ||
            (fw >= CSS_FONT_WEIGHT_600 &&
             fw <= CSS_FONT_WEIGHT_900))
            NV_last_bold = 1;
        /* v2.4.3-browser: tamano de fuente y margen (layout real) */
        nv_metricas(st);
        /* v2.9-flex/grid: display del nodo y hueco entre items. */
        nv_lee_display(st);
    }
    css_select_results_destroy(res);
    /* Hito 5: atributo style= como hoja inline (pesa mas que la
       hoja <style>; mismo subconjunto: color/fondo) */
    {
        char st[512];
        if (!nv_atributo(n, "style", st, (int)sizeof(st)) &&
            st[0]) {
            css_stylesheet_params p;
            css_stylesheet *hoja = 0;
            p.params_version = CSS_STYLESHEET_PARAMS_VERSION_1;
            p.level = CSS_LEVEL_21;
            p.charset = "UTF-8";
            p.url = "http://netsurf/";
            p.title = 0;
            p.allow_quirks = false;
            p.inline_style = true;
            p.resolve = nv_css_res;
            p.resolve_pw = 0;
            p.import = 0;
            p.import_pw = 0;
            p.color = 0;
            p.color_pw = 0;
            p.font = 0;
            p.font_pw = 0;
            css_error ec = css_stylesheet_create(&p, &hoja);
            if (ec == CSS_OK && hoja) {
                css_error e = css_stylesheet_append_data(
                    hoja, (const uint8_t *)st,
                    (size_t)u_strlen(st));
                if ((e == CSS_OK || e == CSS_NEEDDATA) &&
                    css_stylesheet_data_done(hoja) == CSS_OK) {
                    css_select_results *ir = 0;
                    if (css_select_style(NV_ctx, n, &NV_uctx,
                            &NV_media, hoja, &NV_sel, 0,
                            &ir) == CSS_OK && ir) {
                        if (ir->styles[
                                CSS_PSEUDO_ELEMENT_NONE]) {
                            int fg = -1, bg = -1;
                            nv_colores(
                                ir->styles[
                                    CSS_PSEUDO_ELEMENT_NONE],
                                &fg, &bg);
                            if (fg >= 0) {
                                NV_fg = fg;
                                NV_last_fgset = 1;
                                NV_ninline++;
                            }
                            if (bg >= 0) {
                                NV_bg = bg;
                                NV_ninline++;
                            }
                            /* v2.9: el estilo en linea tambien
                               fija display y hueco. */
                            nv_metricas(ir->styles[
                                CSS_PSEUDO_ELEMENT_NONE]);
                            nv_lee_display(ir->styles[
                                CSS_PSEUDO_ELEMENT_NONE]);
                        }
                        css_select_results_destroy(ir);
                    }
                }
                css_stylesheet_destroy(hoja);
            }
        }
    }
}

/* v2.7-fase2: junta el texto de los hijos (textarea, option).
   pre=1 respeta saltos (textarea); pre=0 colapsa blancos. */
static void nv_texto_hijo_n(dom_node *n, char *sal, int max, int pre,
                            int prof) {
    dom_node *h = 0;
    int t = 0, pend = 0, prim = 1;
    if (!n || !sal || max < 1 || prof > 4) return;
    sal[0] = 0;
    if (dom_node_get_first_child(n, &h) != DOM_NO_ERR || !h)
        return;
    for (;;) {
        dom_node_type tt = (dom_node_type)0;
        if (dom_node_get_node_type(h, &tt) == DOM_NO_ERR) {
            if (tt == DOM_TEXT_NODE) {
                dom_string *ds = 0;
                if (dom_characterdata_get_data(
                        (dom_characterdata *)h,
                        &ds) == DOM_NO_ERR && ds) {
                    const uint8_t *p = dom_string_data(ds);
                    uint32_t m = dom_string_byte_length(ds);
                    uint32_t i;
                    for (i = 0; i < m && t + 1 < max; i++) {
                        unsigned char c = p[i];
                        if (c == '\r') continue;
                        if (pre) {
                            if (c == '\t') c = ' ';
                            sal[t++] = (char)c;
                            continue;
                        }
                        if (c == '\n' || c == '\t' || c == ' ')
                            pend = 1;
                        else {
                            if (pend && !prim) {
                                if (t + 1 >= max) break;
                                sal[t++] = ' ';
                            }
                            pend = 0;
                            prim = 0;
                            sal[t++] = (char)c;
                        }
                    }
                    dom_string_unref(ds);
                }
            } else if (tt == DOM_ELEMENT_NODE && pre) {
                /* textarea con hijos con marca: se aplana */
                char sub[NV_CAMPO_TAM + 1];
                nv_texto_hijo_n(h, sub, (int)sizeof(sub), 1,
                                prof + 1);
                {
                    int q = 0;
                    while (sub[q] && t + 1 < max)
                        sal[t++] = sub[q++];
                }
            }
        }
        {
            dom_node *s = 0;
            if (dom_node_get_next_sibling(h, &s) != DOM_NO_ERR ||
                !s) {
                dom_node_unref(h);
                break;
            }
            dom_node_unref(h);
            h = s;
        }
    }
    sal[t] = 0;
}

static void nv_texto_hijo(dom_node *n, char *sal, int max, int pre) {
    nv_texto_hijo_n(n, sal, max, pre, 0);
}

/* formularios (v2.7): registra un <input> y pinta su caja en
   linea ([____], [Enviar], [X]). Tipos: texto, password, hidden,
   submit, checkbox (+button/image como texto/enviar). Sin nombre no
   viaja (salvo el boton que lo activa, si lo tiene). */
/* Registra el campo base (form, nombre, valor, marca) y devuelve
   su indice o -1 si no cabe. Guarda el valor inicial (reset). */
static int nv_campo_nuevo(int tp, const char *nombre,
                          const char *valor, int marca) {
    int ci, q;
    if (NV_ncampos >= NV_MAXCAMP) return -1;
    ci = NV_ncampos++;
    NV_campos[ci].form = NV_npila_form > 0 ?
        NV_pila_form[NV_npila_form - 1] : -1;
    NV_campos[ci].tipo = tp;
    q = 0;
    while (nombre[q] && q < 63) {
        NV_campos[ci].nombre[q] = nombre[q];
        q++;
    }
    NV_campos[ci].nombre[q] = 0;
    q = 0;
    while (valor[q] && q < NV_CAMPO_TAM) {
        NV_campos[ci].valor[q] = valor[q];
        NV_campos[ci].ini[q] = valor[q];
        q++;
    }
    NV_campos[ci].valor[q] = 0;
    NV_campos[ci].ini[q] = 0;
    NV_campos[ci].pos = q;
    NV_campos[ci].pini = q;
    NV_campos[ci].marca = marca ? 1 : 0;
    NV_campos[ci].mini = marca ? 1 : 0;
    NV_campos[ci].fila = -1;
    NV_campos[ci].col = 0;
    NV_campos[ci].ancho = 0;
    NV_campos[ci].alto = 1;
    NV_campos[ci].nopc = 0;
    return ci;
}

static void nv_campo(dom_node *h) {
    char tipo[16], nombre[64], valor[NV_CAMPO_TAM + 1], aux[16];
    int tp = 0, i, ci, col, est;
    if (nv_atributo(h, "type", tipo, (int)sizeof(tipo)))
        tipo[0] = 0;
    for (i = 0; tipo[i]; i++)
        if (tipo[i] >= 'A' && tipo[i] <= 'Z')
            tipo[i] += (char)('a' - 'A');
    if (!u_strcmp(tipo, "password")) tp = 1;
    else if (!u_strcmp(tipo, "hidden")) tp = 2;
    else if (!u_strcmp(tipo, "submit")) tp = 3;
    else if (!u_strcmp(tipo, "checkbox")) tp = 4;
    else if (!u_strcmp(tipo, "radio")) tp = 7;
    else if (!u_strcmp(tipo, "reset")) tp = 8;
    else if (!u_strcmp(tipo, "button")) tp = 9;
    else if (!u_strcmp(tipo, "image")) tp = 3;
    if (nv_atributo(h, "name", nombre, (int)sizeof(nombre)))
        nombre[0] = 0;
    if (nv_atributo(h, "value", valor, (int)sizeof(valor)))
        valor[0] = 0;
    ci = nv_campo_nuevo(tp, nombre, valor,
                        !nv_atributo(h, "checked", aux,
                                    (int)sizeof(aux)));
    if (ci < 0) return;
    if (tp == 7 && NV_campos[ci].marca) {
        /* radio marcado: desmarca al resto del grupo */
        int k;
        for (k = 0; k < NV_ncampos - 1; k++) {
            if (NV_campos[k].tipo == 7 &&
                NV_campos[k].form == NV_campos[ci].form &&
                !u_strcmp(NV_campos[k].nombre,
                          NV_campos[ci].nombre))
                NV_campos[k].marca = 0;
        }
    }
    if (tp == 2) return;   /* oculto: viaja pero no se pinta */
    if (tp == 4)
        est = 3;
    else if (tp == 7)
        est = 3;
    else if (tp == 3 || tp == 8 || tp == 9) {
        int q = 0;
        while (NV_campos[ci].valor[q]) q++;
        est = 4 + (NV_campos[ci].valor[0] ? q : 6);
    }
    else
        est = NV_CAMPO_ANCHO + 2;
    /* v2.8: la caja no se parte: si no cabe, salto antes (medido;
       est es su longitud exacta en bytes, NV_CELDA la estima) */
    if (NV_wrap - nv_ancho_px() < (est + 1) * NV_CELDA)
        nv_salto();
    col = NV_ntxt - NV_filas[NV_nfilas].ini;
    NV_campos[ci].fila = NV_nfilas;
    NV_campos[ci].col = col;
    if (tp == 4) {
        nv_pon_texto((const unsigned char *)
                     (NV_campos[ci].marca ? "[X]" : "[ ]"), 3, 1);
        NV_campos[ci].ancho = 3;
        return;
    }
    if (tp == 7) {
        nv_pon_texto((const unsigned char *)
                     (NV_campos[ci].marca ? "(o)" : "( )"), 3, 1);
        NV_campos[ci].ancho = 3;
        return;
    }
    if (tp == 3 || tp == 8 || tp == 9) {
        const char *et = NV_campos[ci].valor[0] ?
            NV_campos[ci].valor :
            (tp == 8 ? "Restablecer" : "Enviar");
        char b[64];
        int j = 0, k = 0;
        b[j++] = '[';
        b[j++] = ' ';
        while (et[k] && j < 60) b[j++] = et[k++];
        b[j++] = ' ';
        b[j++] = ']';
        nv_pon_texto((const unsigned char *)b, j, 1);
        NV_campos[ci].ancho = j;
        return;
    }
    {
        char b[NV_CAMPO_ANCHO + 3];
        int j = 0, k = 0;
        b[j++] = '[';
        while (k < NV_CAMPO_ANCHO) {
            char c = NV_campos[ci].valor[k];
            if (!c) break;
            b[j++] = (tp == 1) ? (char)'*' : c;
            k++;
        }
        while (k < NV_CAMPO_ANCHO) {
            b[j++] = ' ';
            k++;
        }
        b[j++] = ']';
        nv_pon_texto((const unsigned char *)b, j, 1);
        NV_campos[ci].ancho = j;
    }
}

/* v2.7-fase2: <textarea>: bloque propio de alto filas, edicion
   multilinea. Valor inicial = texto interior (sin el primer salto
   de linea, como el HTML). */
static void nv_area(dom_node *h) {
    char nombre[64], valor[NV_CAMPO_TAM + 1];
    char filas[16], cols[16];
    int ci, f, r, vw, alto, n = 0;
    if (nv_atributo(h, "name", nombre, (int)sizeof(nombre)))
        nombre[0] = 0;
    nv_texto_hijo(h, valor, (int)sizeof(valor), 1);
    if (valor[0] == '\n') {
        while (valor[n]) {
            valor[n] = valor[n + 1];
            n++;
        }
    }
    alto = 3;
    if (!nv_atributo(h, "rows", filas, (int)sizeof(filas))) {
        alto = u_atoi(filas);
        if (alto < 1) alto = 1;
        if (alto > 6) alto = 6;
    }
    vw = NV_CAMPO_ANCHO;
    if (!nv_atributo(h, "cols", cols, (int)sizeof(cols))) {
        vw = u_atoi(cols);
        if (vw < 8) vw = 8;
        if (vw > 40) vw = 40;
    }
    ci = nv_campo_nuevo(5, nombre, valor, 0);
    if (ci < 0) return;
    NV_campos[ci].alto = alto;
    NV_campos[ci].ancho = vw + 2;
    nv_salto();
    f = NV_nfilas;
    NV_campos[ci].fila = f;
    NV_campos[ci].col = NV_ntxt - NV_filas[f].ini;
    for (r = 0; r < alto; r++) {
        int j = 0, k = 0;
        char b[44];
        b[j++] = '[';
        while (k < vw) {
            b[j++] = ' ';
            k++;
        }
        b[j++] = ']';
        nv_pon_texto((const unsigned char *)b, j, 1);
        nv_salto();
    }
}

/* v2.7-fase2: <select>: cerrado, se cicla con arriba/abajo.
   Recoge las <option> hijas (valor o texto, selected). */
static void nv_lista(dom_node *h) {
    char nombre[64];
    char ops[6][32];
    int ci, no = 0, sel = 0, hay = 0, maxlen = 0;
    dom_node *c = 0;
    if (nv_atributo(h, "name", nombre, (int)sizeof(nombre)))
        nombre[0] = 0;
    if (dom_node_get_first_child(h, &c) == DOM_NO_ERR && c) {
        for (;;) {
            dom_node_type tt = (dom_node_type)0;
            if (dom_node_get_node_type(c, &tt) == DOM_NO_ERR &&
                tt == DOM_ELEMENT_NODE) {
                char nb[16];
                if (!nv_nom_el(c, nb) &&
                    nv_id_nom(nb) == T_OPTION && no < 6) {
                    char val[64], aux[16], txt[64];
                    int has = 0;
                    if (!nv_atributo(c, "value", val,
                                     (int)sizeof(val)))
                        has = 1;
                    nv_texto_hijo(c, txt, (int)sizeof(txt), 0);
                    {
                        const char *s = has ? val : txt;
                        int k = 0;
                        while (s[k] && k < 31) {
                            ops[no][k] = s[k];
                            k++;
                        }
                        ops[no][k] = 0;
                        if (k > maxlen) maxlen = k;
                    }
                    if (!nv_atributo(c, "selected", aux,
                                     (int)sizeof(aux))) {
                        sel = no;
                        hay = 1;
                    }
                    no++;
                }
            }
            {
                dom_node *s = 0;
                if (dom_node_get_next_sibling(c, &s) != DOM_NO_ERR ||
                    !s) {
                    dom_node_unref(c);
                    break;
                }
                dom_node_unref(c);
                c = s;
            }
        }
    }
    (void)hay;
    if (no == 0) return;
    ci = nv_campo_nuevo(6, nombre, ops[sel], 0);
    if (ci < 0) return;
    {
        int k;
        for (k = 0; k < no; k++) {
            int q = 0;
            while (ops[k][q] && q < 31) {
                NV_campos[ci].ops[k][q] = ops[k][q];
                q++;
            }
            NV_campos[ci].ops[k][q] = 0;
        }
    }
    NV_campos[ci].nopc = no;
    NV_campos[ci].pos = sel;
    NV_campos[ci].pini = sel;
    if (maxlen > 24) maxlen = 24;
    {
        int est = maxlen + 5, col;
        if (NV_wrap - nv_ancho_px() < (est + 1) * NV_CELDA)
            nv_salto();
        col = NV_ntxt - NV_filas[NV_nfilas].ini;
        NV_campos[ci].fila = NV_nfilas;
        NV_campos[ci].col = col;
        NV_campos[ci].ancho = est;
        {
            char b[36];
            int j = 0;
            b[j++] = '[';
            b[j++] = ' ';
            while (j < est - 2) b[j++] = ' ';
            b[j++] = 'v';
            b[j++] = ']';
            nv_pon_texto((const unsigned char *)b, j, 1);
        }
    }
}

/* v2.7-fase2: <button>: como enviar con la etiqueta del contenido. */
static void nv_boton(dom_node *h) {
    char tipo[16], nombre[64], valor[64], txt[64];
    int tp = 3;
    if (nv_atributo(h, "type", tipo, (int)sizeof(tipo)))
        tipo[0] = 0;
    {
        int i;
        for (i = 0; tipo[i]; i++)
            if (tipo[i] >= 'A' && tipo[i] <= 'Z')
                tipo[i] += (char)('a' - 'A');
    }
    if (!u_strcmp(tipo, "reset")) tp = 8;
    else if (!u_strcmp(tipo, "button")) tp = 9;
    if (nv_atributo(h, "name", nombre, (int)sizeof(nombre)))
        nombre[0] = 0;
    nv_texto_hijo(h, txt, (int)sizeof(txt), 0);
    if (nv_atributo(h, "value", valor, (int)sizeof(valor)))
        valor[0] = 0;
    {
        char b[64];
        const char *et = valor[0] ? valor :
            (txt[0] ? txt : "Enviar");
        int j = 0, k = 0, ci, est;
        while (et[k] && k < 56) k++;
        est = k + 4;
        if (NV_wrap - nv_ancho_px() < (est + 1) * NV_CELDA)
            nv_salto();
        ci = nv_campo_nuevo(tp, nombre, valor, 0);
        if (ci < 0) return;
        NV_campos[ci].fila = NV_nfilas;
        NV_campos[ci].col = NV_ntxt - NV_filas[NV_nfilas].ini;
        b[j++] = '[';
        b[j++] = ' ';
        k = 0;
        while (et[k] && j < 60) b[j++] = et[k++];
        b[j++] = ' ';
        b[j++] = ']';
        nv_pon_texto((const unsigned char *)b, j, 1);
        NV_campos[ci].ancho = j;
    }
}

/* v2.9-flex (primeros pasos): fila flexible por reparto medido.
   Solo display:flex en bloque (inline-flex se ignora).
   Los items de texto/enlaces/cajas comparten fila; con listas,
   imagenes o bloques anidados van en bloque propio.
   Sin grow/shrink: cada item mide su contenido y el que no cabe
   abre otra fila (wrap siempre activo, aun sin flex-wrap). */
/* v2.9-grid (primeros pasos): cuadricula con columnas alineadas.
   N columnas por el item mas ancho; cada columna mide su maximo
   (como tabla). Sin plantillas: auto-colocacion por filas. */
#define NV_FLEX_HUECO 16
#define NV_FLEX_MAXITEM 24

/* 1 si el hijo cuenta como item (elemento visible). */
static int nv_es_item(dom_node *c) {
    dom_node_type t = (dom_node_type)0;
    char nb[16];
    int id;
    if (dom_node_get_node_type(c, &t) != DOM_NO_ERR ||
        t != DOM_ELEMENT_NODE)
        return 0;
    if (nv_nom_el(c, nb)) return 0;
    id = nv_id_nom(nb);
    return id != T_SCRIPT && id != T_STYLE &&
        id != T_TITLE && id != T_HEAD &&
        id != T_META && id != T_LINK;
}

static void nv_recorre(dom_node *n, int prof);

/* 1 si el subarbol es flujo en linea simple (sin bloques, img,
   saltos ni listas; controles en linea si). Presupuesto de nodos
   anti-cuelgue. */
static int nv_simple_n(dom_node *n, int *pres, int prof) {
    dom_node *h = 0;
    if (!n || !pres || prof > 8) return 0;
    if (*pres <= 0) return 0;
    if (dom_node_get_first_child(n, &h) != DOM_NO_ERR || !h)
        return 1;               /* sin hijos: simple */
    for (;;) {
        dom_node_type t = (dom_node_type)0;
        if (--(*pres) < 0) {
            dom_node_unref(h);
            return 0;
        }
        if (dom_node_get_node_type(h, &t) == DOM_NO_ERR) {
            if (t == DOM_ELEMENT_NODE) {
                char nb[16];
                int id = T_OTRO;
                if (!nv_nom_el(h, nb)) id = nv_id_nom(nb);
                if (nv_es_bloque(id) || id == T_IMG ||
                    id == T_BR || id == T_HR ||
                    id == T_SELECT || id == T_TEXTAREA ||
                    id == T_FORM) {
                    dom_node_unref(h);
                    return 0;
                }
                if (!nv_simple_n(h, pres, prof + 1)) {
                    dom_node_unref(h);
                    return 0;
                }
            }
        }
        {
            dom_node *s = 0;
            if (dom_node_get_next_sibling(h, &s) != DOM_NO_ERR ||
                !s) {
                dom_node_unref(h);
                break;
            }
            dom_node_unref(h);
            h = s;
        }
    }
    return 1;
}

/* junta el texto visible del subarbol (colapsado, sin marcas).
   Ignora script/style (sin contenido visible). */
static void nv_texto_todo_n(dom_node *n, char *sal, int max,
                             int *pt, int *ppend, int prof) {
    dom_node *h = 0;
    if (!n || !sal || !pt || !ppend || prof > 8) return;
    if (dom_node_get_first_child(n, &h) != DOM_NO_ERR || !h)
        return;
    for (;;) {
        dom_node_type t = (dom_node_type)0;
        if (dom_node_get_node_type(h, &t) == DOM_NO_ERR) {
            if (t == DOM_TEXT_NODE) {
                dom_string *ds = 0;
                if (dom_characterdata_get_data(
                        (dom_characterdata *)h,
                        &ds) == DOM_NO_ERR && ds) {
                    const uint8_t *p = dom_string_data(ds);
                    uint32_t m = dom_string_byte_length(ds), i;
                    if (p) {
                        for (i = 0; i < m; i++) {
                            unsigned char c = p[i];
                            if (c == '\r') continue;
                            if (c == '\n' || c == '\t' ||
                                c == ' ')
                                *ppend = 1;
                            else {
                                if (*ppend && *pt > 0 &&
                                    *pt < max - 1)
                                    sal[(*pt)++] = ' ';
                                *ppend = 0;
                                if (*pt < max - 1)
                                    sal[(*pt)++] = (char)c;
                            }
                        }
                    }
                    dom_string_unref(ds);
                }
            } else if (t == DOM_ELEMENT_NODE) {
                char nb[16];
                int id = T_OTRO;
                if (!nv_nom_el(h, nb)) id = nv_id_nom(nb);
                /* el texto del boton va dentro de su caja
                   (lo mide nv_ancho_caja, no aqui) */
                if (id != T_SCRIPT && id != T_STYLE &&
                    id != T_TITLE && id != T_HEAD &&
                    id != T_META && id != T_LINK &&
                    id != T_BUTTON)
                    nv_texto_todo_n(h, sal, max, pt, ppend,
                                    prof + 1);
            }
        }
        {
            dom_node *s = 0;
            if (dom_node_get_next_sibling(h, &s) != DOM_NO_ERR ||
                !s) {
                dom_node_unref(h);
                break;
            }
            dom_node_unref(h);
            h = s;
        }
    }
}

/* ancho natural del item (texto colapsado, sin limite de columna). */
static int nv_ancho_sub(dom_node *n) {
    char b[512];
    int t = 0, pend = 0;
    nv_texto_todo_n(n, b, (int)sizeof(b), &t, &pend, 0);
    if (t < 0) t = 0;
    if (t > 511) t = 511;
    b[t] = 0;
    return ttf_ancho(b, t, NV_px);
}

/* tipo de control de un <input> (misma tabla que nv_campo). */
static int nv_tipo_caja(dom_node *h) {
    char tipo[16];
    int i;
    if (nv_atributo(h, "type", tipo, (int)sizeof(tipo)))
        tipo[0] = 0;
    for (i = 0; tipo[i]; i++)
        if (tipo[i] >= 'A' && tipo[i] <= 'Z')
            tipo[i] += (char)('a' - 'A');
    if (!u_strcmp(tipo, "password")) return 1;
    if (!u_strcmp(tipo, "hidden")) return 2;
    if (!u_strcmp(tipo, "submit")) return 3;
    if (!u_strcmp(tipo, "checkbox")) return 4;
    if (!u_strcmp(tipo, "radio")) return 7;
    if (!u_strcmp(tipo, "reset")) return 8;
    if (!u_strcmp(tipo, "button")) return 9;
    if (!u_strcmp(tipo, "image")) return 3;
    return 0;
}

/* ancho estimado de la caja de un control en linea, en px.
   Misma formula que el pintado ((est+1)*NV_CELDA, como nv_campo
   y nv_boton): si estima de menos, el salto lo parte sin romper. */
static int nv_ancho_caja(dom_node *h) {
    char nb[16], valor[NV_CAMPO_TAM + 1];
    int id = T_OTRO, tp, est, q;
    if (!nv_nom_el(h, nb)) id = nv_id_nom(nb);
    if (id == T_BUTTON) {
        char txt[64];
        int k = 0;
        nv_texto_hijo(h, txt, (int)sizeof(txt), 0);
        if (nv_atributo(h, "value", valor, (int)sizeof(valor)))
            valor[0] = 0;
        {
            const char *et = valor[0] ? valor :
                (txt[0] ? txt : "Enviar");
            while (et[k] && k < 56) k++;
        }
        est = k + 4;
        return (est + 1) * NV_CELDA;
    }
    if (id != T_INPUT) return 0;
    tp = nv_tipo_caja(h);
    if (tp == 2) return 0;   /* oculto: no se pinta */
    if (tp == 4 || tp == 7)
        est = 3;
    else if (tp == 3 || tp == 8 || tp == 9) {
        if (nv_atributo(h, "value", valor, (int)sizeof(valor)))
            valor[0] = 0;
        q = 0;
        while (valor[q]) q++;
        est = 4 + (valor[0] ? q : 6);
    } else
        est = NV_CAMPO_ANCHO + 2;
    return (est + 1) * NV_CELDA;
}

/* suma las cajas en linea del subarbol (el texto lo mide sub). */
static int nv_ancho_cajas(dom_node *n) {
    dom_node *h = 0;
    int w = 0;
    if (!n) return 0;
    if (dom_node_get_first_child(n, &h) != DOM_NO_ERR || !h)
        return 0;
    for (;;) {
        dom_node_type t = (dom_node_type)0;
        if (dom_node_get_node_type(h, &t) == DOM_NO_ERR &&
            t == DOM_ELEMENT_NODE) {
            char nb[16];
            int id = T_OTRO;
            if (!nv_nom_el(h, nb)) id = nv_id_nom(nb);
            if (id == T_INPUT || id == T_BUTTON)
                w += nv_ancho_caja(h);
            else
                w += nv_ancho_cajas(h);
        }
        {
            dom_node *s = 0;
            if (dom_node_get_next_sibling(h, &s) != DOM_NO_ERR ||
                !s) {
                dom_node_unref(h);
                break;
            }
            dom_node_unref(h);
            h = s;
        }
    }
    return w;
}

/* ancho natural del item: texto medido mas cajas en linea.
   Si el propio nodo es el control, su caja (no tiene hijos). */
static int nv_ancho_item(dom_node *n) {
    char nb[16];
    int id = T_OTRO;
    if (!nv_nom_el(n, nb)) id = nv_id_nom(nb);
    if (id == T_INPUT || id == T_BUTTON)
        return nv_ancho_caja(n);
    return nv_ancho_sub(n) + nv_ancho_cajas(n);
}

/* pinta un item simple en la fila actual (sin abrir ni cerrarla),
   con su estilo y enlace propios, como en linea. */
static void nv_flex_item(dom_node *it, int prof) {
    char nb[16];
    int id = T_OTRO, fg0 = NV_fg, bg0 = NV_bg;
    int px0 = NV_px;
    int es_enl = 0, ienl = -1, ntxt0 = 0;
    int es_sub = 0, es_bold = 0;
    if (!nv_nom_el(it, nb)) id = nv_id_nom(nb);
    nv_estilo_nodo(it);
    if (NV_last_disp == 3) {
        /* item oculto por CSS: no pinta nada */
        NV_fg = fg0;
        NV_bg = bg0;
        NV_px = px0;
        return;
    }
    if (NV_last_bold) {
        es_bold = 1;
        NV_b++;
    }
    if (id == T_A) {
        char href[256];
        if (!nv_atributo(it, "href", href, (int)sizeof(href)) &&
            !nv_resuelve(href, NV_tmpurl) &&
            NV_nenl < NV_MAXENL) {
            int q = 0;
            ienl = NV_nenl++;
            NV_enl[ienl].f0 = NV_nfilas;
            NV_enl[ienl].f1 = NV_nfilas;
            NV_enl[ienl].c0 = NV_ntxt -
                NV_filas[NV_nfilas].ini;
            NV_enl[ienl].c1 = -1;
            while (NV_tmpurl[q] && q < 255) {
                NV_enl[ienl].url[q] = NV_tmpurl[q];
                q++;
            }
            NV_enl[ienl].url[q] = 0;
            es_enl = 1;
            ntxt0 = NV_ntxt;
        }
        if (NV_last_dec & CSS_TEXT_DECORATION_UNDERLINE) {
            es_sub = 1;
            NV_sub++;
        }
    }
    if ((id == T_H1 || id == T_H2) && !NV_last_fgset)
        NV_fg = NS_TITULO;
    if (id == T_INPUT)
        nv_campo(it);   /* vacio: sin hijos que recorrer */
    else if (id == T_BUTTON)
        nv_boton(it);   /* idem */
    else
        nv_recorre(it, prof + 1);
    if (es_enl && ienl >= 0) {
        int f1 = NV_nfilas;
        if (NV_nfilas >= NV_MAXFILAS) f1 = NV_MAXFILAS - 1;
        if (NV_ntxt == NV_filas[f1].ini &&
            f1 > NV_enl[ienl].f0)
            f1--;
        if (NV_ntxt == ntxt0) {
            /* vacio: anula el registro */
            NV_nenl--;
        } else {
            NV_enl[ienl].f1 = f1;
            NV_enl[ienl].c1 = NV_ntxt - NV_filas[f1].ini;
        }
    }
    if (es_sub) NV_sub--;
    if (es_bold) NV_b--;
    NV_fg = fg0;
    NV_bg = bg0;
    NV_px = px0;
}

/* 1 si h es contenedor repartible (flex/grid): con hijos elemento
   simples y sin texto directo (el texto directo cae a flujo). */
static int nv_es_reparto_tratable(dom_node *h) {
    dom_node *c = 0;
    int n = 0;
    if (dom_node_get_first_child(h, &c) != DOM_NO_ERR || !c)
        return 0;
    for (;;) {
        dom_node_type t = (dom_node_type)0;
        if (dom_node_get_node_type(c, &t) == DOM_NO_ERR) {
            if (t == DOM_TEXT_NODE) {
                dom_string *ds = 0;
                if (dom_characterdata_get_data(
                        (dom_characterdata *)c,
                        &ds) == DOM_NO_ERR && ds) {
                    const uint8_t *p = dom_string_data(ds);
                    uint32_t m = dom_string_byte_length(ds), i;
                    int sucio = 0;
                    for (i = 0; p && i < m; i++) {
                        unsigned char ch = p[i];
                        if (ch != ' ' && ch != '\t' &&
                            ch != '\n' && ch != '\r') {
                            sucio = 1;
                            break;
                        }
                    }
                    dom_string_unref(ds);
                    if (sucio) {
                        dom_node_unref(c);
                        return 0;
                    }
                }
            } else if (t == DOM_ELEMENT_NODE) {
                char nb[16];
                int id = T_OTRO, pres = 600;
                if (!nv_nom_el(c, nb)) id = nv_id_nom(nb);
                if (id == T_SCRIPT || id == T_STYLE ||
                    id == T_TITLE || id == T_HEAD ||
                    id == T_META || id == T_LINK) {
                    /* sin contenido: se ignora */
                } else if (id == T_IMG || id == T_BR ||
                           id == T_HR || id == T_SELECT ||
                           id == T_TEXTAREA || id == T_FORM) {
                    dom_node_unref(c);
                    return 0;
                } else {
                    if (n >= NV_FLEX_MAXITEM) {
                        dom_node_unref(c);
                        return 0;
                    }
                    if (!nv_simple_n(c, &pres, 0)) {
                        dom_node_unref(c);
                        return 0;
                    }
                    n++;
                }
            }
        }
        {
            dom_node *s = 0;
            if (dom_node_get_next_sibling(c, &s) != DOM_NO_ERR ||
                !s) {
                dom_node_unref(c);
                break;
            }
            dom_node_unref(c);
            c = s;
        }
    }
    return n > 0;
}

/* reparte los hijos elemento en filas por ancho medido. */
static void nv_flex(dom_node *h, int prof) {
    int an[NV_FLEX_MAXITEM], n = 0, k = 0;
    int col = 0, abierta = 0, lim0 = NV_wrap;
    dom_node *c = 0;
    /* pasada 1: mide hijos elemento visibles */
    if (dom_node_get_first_child(h, &c) != DOM_NO_ERR || !c)
        return;
    for (;;) {
        dom_node_type t = (dom_node_type)0;
        if (dom_node_get_node_type(c, &t) == DOM_NO_ERR &&
            t == DOM_ELEMENT_NODE && n < NV_FLEX_MAXITEM) {
            char nb[16];
            int id = T_OTRO;
            if (!nv_nom_el(c, nb)) id = nv_id_nom(nb);
            if (id != T_SCRIPT && id != T_STYLE &&
                id != T_TITLE && id != T_HEAD &&
                id != T_META && id != T_LINK)
                an[n++] = nv_ancho_item(c);
        }
        {
            dom_node *s = 0;
            if (dom_node_get_next_sibling(c, &s) != DOM_NO_ERR ||
                !s) {
                dom_node_unref(c);
                break;
            }
            dom_node_unref(c);
            c = s;
        }
    }
    if (!n) {
        NV_wrap = lim0;
        return;
    }
    /* pasada 2: coloca en orden; el que no cabe abre otra fila */
    if (dom_node_get_first_child(h, &c) != DOM_NO_ERR || !c) {
        NV_wrap = lim0;
        return;
    }
    for (;;) {
        dom_node_type t = (dom_node_type)0;
        int es_item = 0;
        if (dom_node_get_node_type(c, &t) == DOM_NO_ERR &&
            t == DOM_ELEMENT_NODE && k < n) {
            char nb[16];
            int id = T_OTRO;
            if (!nv_nom_el(c, nb)) id = nv_id_nom(nb);
            if (id != T_SCRIPT && id != T_STYLE &&
                id != T_TITLE && id != T_HEAD &&
                id != T_META && id != T_LINK)
                es_item = 1;
        }
        if (es_item) {
            int w = an[k++];
            if (w > NV_MAXW) {
                /* gigante: bloque propio a ancho completo */
                if (abierta) {
                    nv_salto();
                    abierta = 0;
                }
                nv_bloque();
                NV_wrap = NV_MAXW;
                nv_flex_item(c, prof);
                nv_salto();
                col = 0;
            } else {
                if (!abierta) {
                    nv_bloque();
                    col = 0;
                    abierta = 1;
                }
                if (col > 0 &&
                    col + NV_gap + w > NV_MAXW) {
                    nv_salto();
                    nv_bloque();
                    col = 0;
                }
                NV_wrap = NV_MAXW;
                /* relleno hasta la columna (division entera hacia
                   abajo: nunca rebasa col; el sobrante discreto
                   queda como hueco, sin partir el item). */
                {
                    int npad = 0, cur, need, ns;
                    int sp = ttf_avance(32, NV_filas[NV_nfilas].px);
                    if (sp < 1) sp = 1;
                    cur = nv_ancho_px();
                    need = col - cur;
                    ns = 0;
                    if (need > 0) ns = need / sp;
                    if (ns > 200) ns = 200;
                    while (ns-- > 0) {
                        nv_pon_byte(' ');
                        npad++;
                    }
                    (void)npad;
                }
                NV_wrap = col + w;
                if (NV_wrap < col + 1) NV_wrap = col + 1;
                nv_flex_item(c, prof);
                col += w + NV_gap;
            }
        }
        {
            dom_node *s = 0;
            if (dom_node_get_next_sibling(c, &s) != DOM_NO_ERR ||
                !s) {
                dom_node_unref(c);
                break;
            }
            dom_node_unref(c);
            c = s;
        }
    }
    if (abierta) nv_salto();
    NV_wrap = lim0;
}

/* rellena la fila actual con espacios hasta el ancho col (division
   entera hacia abajo: nunca rebasa; el sobrante queda de hueco). */
static void nv_rellena_hasta(int col) {
    int cur, need, ns;
    int sp = ttf_avance(32, NV_filas[NV_nfilas].px);
    if (sp < 1) sp = 1;
    cur = nv_ancho_px();
    need = col - cur;
    ns = 0;
    if (need > 0) ns = need / sp;
    if (ns > 200) ns = 200;
    while (ns-- > 0) nv_pon_byte(' ');
}

/* cuadricula con columnas alineadas: N por el item mas ancho,
   cada columna mide su maximo (como tabla). Sin plantillas. */
static void nv_grid(dom_node *h, int prof) {
    int an[NV_FLEX_MAXITEM], n = 0, k = 0;
    int maxw = 0, ncol = 1, i, lim0 = NV_wrap;
    int cw[NV_FLEX_MAXITEM], off[NV_FLEX_MAXITEM + 1];
    dom_node *c = 0;
    /* pasada 1: anchos de hijos visibles */
    if (dom_node_get_first_child(h, &c) != DOM_NO_ERR || !c)
        return;
    for (;;) {
        if (nv_es_item(c) && n < NV_FLEX_MAXITEM)
            an[n++] = nv_ancho_item(c);
        {
            dom_node *s = 0;
            if (dom_node_get_next_sibling(c, &s) != DOM_NO_ERR ||
                !s) {
                dom_node_unref(c);
                break;
            }
            dom_node_unref(c);
            c = s;
        }
    }
    if (!n) {
        NV_wrap = lim0;
        return;
    }
    for (i = 0; i < n; i++)
        if (an[i] > maxw) maxw = an[i];
    if (maxw > NV_MAXW) {
        /* gigante: cada item en bloque propio */
        if (dom_node_get_first_child(h, &c) != DOM_NO_ERR || !c) {
            NV_wrap = lim0;
            return;
        }
        for (;;) {
            if (nv_es_item(c)) {
                nv_bloque();
                NV_wrap = NV_MAXW;
                nv_flex_item(c, prof);
                nv_salto();
            }
            {
                dom_node *s = 0;
                if (dom_node_get_next_sibling(c, &s) !=
                    DOM_NO_ERR || !s) {
                    dom_node_unref(c);
                    break;
                }
                dom_node_unref(c);
                c = s;
            }
        }
        NV_wrap = lim0;
        return;
    }
    ncol = (NV_MAXW + NV_gap) / (maxw + NV_gap);
    if (ncol < 1) ncol = 1;
    if (ncol > n) ncol = n;
    for (i = 0; i < ncol; i++) cw[i] = 0;
    for (i = 0; i < n; i++)
        if (an[i] > cw[i % ncol]) cw[i % ncol] = an[i];
    off[0] = 0;
    for (i = 0; i < ncol; i++)
        off[i + 1] = off[i] + cw[i] + NV_gap;
    /* pasada 2: filas de ncol con columnas alineadas */
    if (dom_node_get_first_child(h, &c) != DOM_NO_ERR || !c) {
        NV_wrap = lim0;
        return;
    }
    for (;;) {
        if (nv_es_item(c) && k < n) {
            int cj = k % ncol, w = an[k++];
            if (cj == 0) nv_bloque();
            NV_wrap = NV_MAXW;
            nv_rellena_hasta(off[cj]);
            NV_wrap = off[cj] + w;
            if (NV_wrap < off[cj] + 1) NV_wrap = off[cj] + 1;
            nv_flex_item(c, prof);
            if (cj == ncol - 1 || k == n) nv_salto();
        }
        {
            dom_node *s = 0;
            if (dom_node_get_next_sibling(c, &s) != DOM_NO_ERR ||
                !s) {
                dom_node_unref(c);
                break;
            }
            dom_node_unref(c);
            c = s;
        }
    }
    NV_wrap = lim0;
}

/* v2.4.3-browser: <meta http-equiv="refresh" content="N;url=...">.
   Se guarda la primera (N <= 5 s) y nv_navegar la sigue sola; asi
   funcionan las redirecciones sin JS de paginas antiguas y retos. */
static void nv_meta_refresco(dom_node *n) {
    char eq[24], ct[200];
    int i = 0, seg = 0, hay = 0, q = 0;
    char url[256];
    if (NV_meta_url[0]) return;
    if (nv_atributo(n, "http-equiv", eq, (int)sizeof(eq))) return;
    while (eq[i]) {
        char c = eq[i];
        if (c >= 'A' && c <= 'Z') c += (char)('a' - 'A');
        eq[i] = c;
        i++;
    }
    if (u_strcmp(eq, "refresh")) return;
    if (nv_atributo(n, "content", ct, (int)sizeof(ct))) return;
    i = 0;
    while (ct[i] == ' ') i++;
    while (ct[i] >= '0' && ct[i] <= '9') {
        seg = seg * 10 + (ct[i] - '0');
        i++;
        hay = 1;
    }
    if (!hay) return;
    while (ct[i] == ' ' || ct[i] == ';' || ct[i] == '\t') i++;
    if (!((ct[i] == 'u' || ct[i] == 'U') &&
          (ct[i + 1] == 'r' || ct[i + 1] == 'R') &&
          (ct[i + 2] == 'l' || ct[i + 2] == 'L') && ct[i + 3] == '='))
        return;
    i += 4;
    if (ct[i] == '"' || ct[i] == '\'') {
        char fin = ct[i++];
        while (ct[i] && ct[i] != fin && q < 255) url[q++] = ct[i++];
    } else {
        while (ct[i] && ct[i] != ' ' && ct[i] != ';' && q < 255)
            url[q++] = ct[i++];
    }
    url[q] = 0;
    if (!url[0]) return;
    if (nv_resuelve(url, NV_meta_url)) return;
    NV_meta_seg = seg;
}

/* v2.4.3-browser: <head> no se recorre en el layout; un pre-paso
   aplica el primer <base href> y el <meta refresh>. El <base> debe
   fijarse ANTES de resolver los enlaces (por eso no basta el layout). */
static int NV_base_fijada = 0;

static void nv_aplica_base(dom_node *h) {
    char hb[256], tb[NV_MAXURL + 1];
    int z = 0;
    if (NV_base_fijada) return;
    if (nv_atributo(h, "href", hb, (int)sizeof(hb))) return;
    if (nv_resuelve(hb, tb)) return;
    while (tb[z] && tb[z] != '#' && z < NV_MAXURL) {
        NV_base[z] = tb[z];
        z++;
    }
    NV_base[z] = 0;
    NV_base_fijada = 1;
}

static void nv_head_prep(dom_node *n, int prof) {
    dom_node *h = 0;
    if (!n || prof > 8) return;
    if (dom_node_get_first_child(n, &h) != DOM_NO_ERR || !h) return;
    for (;;) {
        dom_node_type t = (dom_node_type)0;
        if (dom_node_get_node_type(h, &t) == DOM_NO_ERR &&
            t == DOM_ELEMENT_NODE) {
            char nb[16];
            if (!nv_nom_el(h, nb)) {
                if (!u_strcmp(nb, "meta"))
                    nv_meta_refresco(h);
                else if (!u_strcmp(nb, "base"))
                    nv_aplica_base(h);
            }
            if (prof < 8) nv_head_prep(h, prof + 1);
        }
        {
            dom_node *s = 0;
            if (dom_node_get_next_sibling(h, &s) != DOM_NO_ERR ||
                !s) {
                dom_node_unref(h);
                break;
            }
            dom_node_unref(h);
            h = s;
        }
    }
}

static void nv_recorre(dom_node *n, int prof) {
    dom_node *h = 0;
    if (!n || prof > 32) return;
    if (dom_node_get_first_child(n, &h) != DOM_NO_ERR || !h)
        return;
    for (;;) {
        dom_node_type t = (dom_node_type)0;
        if (dom_node_get_node_type(h, &t) == DOM_NO_ERR) {
            if (t == DOM_ELEMENT_NODE) {
                char nb[16];
                int id;
                if (!nv_nom_el(h, nb)) {
                    id = nv_id_nom(nb);
                    if (id == T_META) {
                        /* v2.4.3-browser: refresco/redireccion sin JS */
                        nv_meta_refresco(h);
                    } else if (id == T_SCRIPT || id == T_STYLE ||
                        id == T_TITLE || id == T_HEAD ||
                        id == T_LINK) {
                        /* sin contenido visible */
                    } else if (id == T_OTRO && !u_strcmp(nb, "base")) {
                        /* v2.4.3-browser: <base href> (normalmente ya
                           lo fijo nv_head_prep antes del layout). */
                        nv_aplica_base(h);
                    } else if (nv_es_vacio(id)) {
                        if (id == T_BR)
                            nv_salto();
                        else if (id == T_HR) {
                            nv_bloque();
                            if (NV_nfilas < NV_MAXFILAS) {
                                NV_filas[NV_nfilas].estilo = 2;
                                nv_salto();
                            }
                        } else if (id == T_IMG) {
                            int px_i = NV_px, fg_i = NV_fg, bg_i = NV_bg;
                            nv_estilo_nodo(h);
                            if (NV_last_disp != 3)
                                nv_imagen(h);
                            NV_px = px_i;
                            NV_fg = fg_i;
                            NV_bg = bg_i;
                        } else if (id == T_INPUT) {
                            int px_i = NV_px, fg_i = NV_fg, bg_i = NV_bg;
                            nv_estilo_nodo(h);
                            if (NV_last_disp != 3)
                                nv_campo(h);
                            NV_px = px_i;
                            NV_fg = fg_i;
                            NV_bg = bg_i;
                        }
                    } else {
                        int fg0 = NV_fg, bg0 = NV_bg;
                        int al0 = NV_al, ebg = 0, eal = -1;
                        int px0 = NV_px, mb0 = 0;
                        int es_bloque = nv_es_bloque(id);
                        int es_enl = 0, ienl = -1, ntxt0 = 0;
                        int es_sub = 0, es_bold = 0, es_h = 0;
                        int es_form = 0, es_salta = 0;
                        int es_flex = 0, es_grid = 0;
                        int es_reparto_hecho = 0;
                        nv_estilo_nodo(h);
                        ebg = NV_last_bgexp;
                        eal = NV_last_al;
                        mb0 = NV_last_mb;
                        /* v2.4.3-browser: display:none oculta el
                           subarbol entero (ni texto, ni enlace, ni
                           formulario): muchas paginas esconden
                           duplicados/menuses con esta regla. */
                        int oculto = NV_last_disp == 3;
                        if (oculto) {
                            es_salta = 1;
                            ebg = 0;
                            eal = -1;
                            mb0 = 0;
                            NV_fg = fg0;
                            NV_bg = bg0;
                            NV_px = px0;
                        }
                        if (NV_last_disp == 1) es_flex = 1;
                        else if (NV_last_disp == 2) es_grid = 1;
                        if (oculto)
                            ;
                        else if (NV_last_bold) {
                            es_bold = 1;
                            NV_b++;
                        }
                        /* Hito 6: fondo explicito y alineacion
                           rigen el subarbol del bloque */
                        if (es_bloque) {
                            if (ebg) NV_bgexp++;
                            if (eal >= 0) NV_al = eal;
                        }
                        /* Hito 4: registra el enlace (filas+f0..f1) */
                        if (!oculto && id == T_A) {
                            char href[256];
                            if (!nv_atributo(h, "href", href,
                                             (int)sizeof(href)) &&
                                !nv_resuelve(href, NV_tmpurl) &&
                                NV_nenl < NV_MAXENL) {
                                int q = 0;
                                ienl = NV_nenl++;
                                NV_enl[ienl].f0 = NV_nfilas;
                                NV_enl[ienl].f1 = NV_nfilas;
                                NV_enl[ienl].c0 =
                                    NV_ntxt -
                                    NV_filas[NV_nfilas].ini;
                                NV_enl[ienl].c1 = -1;
                                while (NV_tmpurl[q] && q < 255) {
                                    NV_enl[ienl].url[q] =
                                        NV_tmpurl[q];
                                    q++;
                                }
                                NV_enl[ienl].url[q] = 0;
                                es_enl = 1;
                                ntxt0 = NV_ntxt;
                            }
                            /* Hito 6: subraya si la cascada lo pide
                               (hoja UA por defecto) */
                            if (NV_last_dec &
                                CSS_TEXT_DECORATION_UNDERLINE) {
                                es_sub = 1;
                                NV_sub++;
                            }
                        }
                        /* v2.7: abre el formulario (action/method);
                           los <input> interiores se le asignan */
                        if (!oculto && id == T_FORM) {
                            char acc[NV_MAXURL + 1], met[16];
                            int fi = -1, w2 = 0;
                            if (NV_nforms < NV_MAXFORM) {
                                fi = NV_nforms++;
                                if (!nv_atributo(h, "action", acc,
                                                 (int)sizeof(acc)) &&
                                    acc[0]) {
                                    if (nv_resuelve(acc, NV_tmpurl)) {
                                        int v = 0;
                                        while (NV_base[v] &&
                                               v < NV_MAXURL) {
                                            NV_tmpurl[v] =
                                                NV_base[v];
                                            v++;
                                        }
                                        NV_tmpurl[v] = 0;
                                    }
                                    while (NV_tmpurl[w2] &&
                                           w2 < NV_MAXURL) {
                                        NV_forms[fi].accion[w2] =
                                            NV_tmpurl[w2];
                                        w2++;
                                    }
                                    NV_forms[fi].accion[w2] = 0;
                                } else {
                                    while (NV_base[w2] &&
                                           w2 < NV_MAXURL) {
                                        NV_forms[fi].accion[w2] =
                                            NV_base[w2];
                                        w2++;
                                    }
                                    NV_forms[fi].accion[w2] = 0;
                                }
                                if (!nv_atributo(h, "method", met,
                                                 (int)sizeof(met))) {
                                    int z = 0;
                                    while (met[z]) {
                                        if (met[z] >= 'A' &&
                                            met[z] <= 'Z')
                                            met[z] +=
                                                (char)('a' - 'A');
                                        z++;
                                    }
                                    NV_forms[fi].metodo =
                                        !u_strcmp(met, "post") ?
                                        1 : 0;
                                } else {
                                    NV_forms[fi].metodo = 0;
                                }
                                if (NV_npila_form < 4) {
                                    NV_pila_form[NV_npila_form++] =
                                        fi;
                                    es_form = 1;
                                }
                            }
                        }
                        if (es_flex && es_bloque &&
                            nv_es_reparto_tratable(h)) {
                            /* v2.9-flex: items en fila medida */
                            if ((id == T_H1 || id == T_H2) &&
                                !NV_last_fgset)
                                NV_fg = NS_TITULO;
                            NV_gap = NV_last_gap >= 0 ?
                                NV_last_gap : NV_FLEX_HUECO;
                            nv_flex(h, prof);
                            es_salta = 1;
                            es_reparto_hecho = 1;
                        } else if (es_grid && es_bloque &&
                            nv_es_reparto_tratable(h)) {
                            /* v2.9-grid: cuadricula alineada */
                            if ((id == T_H1 || id == T_H2) &&
                                !NV_last_fgset)
                                NV_fg = NS_TITULO;
                            NV_gap = NV_last_gap >= 0 ?
                                NV_last_gap : NV_FLEX_HUECO;
                            nv_grid(h, prof);
                            es_salta = 1;
                            es_reparto_hecho = 1;
                        } else if (!oculto && id == T_LI) {
                            nv_bloque();
                            nv_pon_texto(
                                (const unsigned char *)"  * ",
                                4, 1);
                        } else if (!oculto && id == T_TEXTAREA) {
                            /* v2.7-fase2: bloque propio, no se
                               recorre (el texto ya es el valor) */
                            nv_area(h);
                            es_salta = 1;
                        } else if (!oculto && id == T_SELECT) {
                            /* v2.7-fase2: cerrado, recoge opciones */
                            nv_lista(h);
                            es_salta = 1;
                        } else if (!oculto && id == T_BUTTON) {
                            /* v2.7-fase2: como enviar con etiqueta */
                            nv_boton(h);
                            es_salta = 1;
                        } else if (!oculto && es_bloque) {
                            nv_bloque();
                        }
                        {
                            int fg1 = NV_fg, bg1 = NV_bg;
                            int al1 = NV_al;
                            /* v2.5-ux: titulares en color (marca o CSS),
                               sin doble pasada: la 8x16 ya es gruesa. */
                            es_h = (id == T_H1 || id == T_H2);
                            if (es_h) {
                                if (!NV_last_fgset)
                                    NV_fg = NS_TITULO;
                            }
                            if (!es_salta)
                                nv_recorre(h, prof + 1);
                            NV_fg = fg1;
                            NV_bg = bg1;
                            NV_al = al1;
                            NV_px = px0;
                        }
                        /* v2.7: cierra el formulario (los <input>
                           interiores ya quedaron asignados) */
                        if (es_form && NV_npila_form > 0)
                            NV_npila_form--;
                        if (!oculto && es_bloque && !es_reparto_hecho)
                            nv_salto();
                        if (mb0 > 0)
                            nv_espacio(mb0);
                        if (es_sub)
                            NV_sub--;
                        if (es_bold)
                            NV_b--;
                        if (es_bloque) {
                            if (ebg) NV_bgexp--;
                            NV_al = al0;
                        }
                        if (es_enl && ienl >= 0) {
                            int f1 = NV_nfilas;
                            if (NV_nfilas >= NV_MAXFILAS)
                                f1 = NV_MAXFILAS - 1;
                            if (NV_ntxt ==
                                NV_filas[f1].ini &&
                                f1 > NV_enl[ienl].f0)
                                f1--;
                            if (NV_ntxt == ntxt0) {
                                /* vacio: anula el registro */
                                NV_nenl--;
                            } else {
                                NV_enl[ienl].f1 = f1;
                                NV_enl[ienl].c1 = NV_ntxt -
                                    NV_filas[f1].ini;
                            }
                        }
                        NV_fg = fg0;
                        NV_bg = bg0;
                    }
                }
            } else if (t == DOM_TEXT_NODE) {
                dom_string *ds = 0;
                if (dom_characterdata_get_data(
                        (dom_characterdata *)h,
                        &ds) == DOM_NO_ERR && ds) {
                    const uint8_t *p = dom_string_data(ds);
                    uint32_t m = dom_string_byte_length(ds);
                    if (p && m) {
                        int pre = 0;
                        /* PRE conserva saltos */
                        {
                            dom_node *pa = 0;
                            if (dom_node_get_parent_node(
                                    h, &pa) == DOM_NO_ERR &&
                                pa) {
                                char pb[16];
                                if (!nv_nom_el(pa, pb) &&
                                    !u_strcmp(pb, "pre"))
                                    pre = 1;
                                dom_node_unref(pa);
                            }
                        }
                        nv_pon_texto(p, (int)m, pre);
                    }
                    dom_string_unref(ds);
                }
            }
        }
        {
            dom_node *s = 0;
            if (dom_node_get_next_sibling(h, &s) != DOM_NO_ERR ||
                !s) {
                dom_node_unref(h);
                break;
            }
            dom_node_unref(h);
            h = s;
        }
    }
}

static void nv_hubbub_err(uint32_t lin, uint32_t col,
                          const char *msg, void *pw) {
    (void)lin;
    (void)col;
    (void)msg;
    (void)pw;
}

/* puente hubbub->dom global (evita 24K en pila) */
static nv_t NV_pu;

static void nv_fy_reconstruye(void) {
    int i, pin = 0, y = 0;
    while (pin < NV_nfilas &&
           NV_filas[pin].ini + NV_filas[pin].len <= NV_PIN_TEXTO)
        pin++;
    for (i = 0; i < NV_nfilas; i++) {
        NV_fy[i] = y;
        y += NV_filas[i].alto;
        if (i + 1 == pin) y += NV_y_hueco;
    }
    NV_fy[NV_nfilas] = y;
}

static int nv_ventana_desliza(void) {
    int pin = 0, fin, i, drop_ini, drop_fin, drop_bytes, drop_n;
    int drop_alto = 0, w;
    if (!NV_pu.poda) return 0;
    if (NV_nfilas == NV_ult_intento_filas &&
        NV_ntxt == NV_ult_intento_txt)
        return 0;
    NV_ult_intento_filas = NV_nfilas;
    NV_ult_intento_txt = NV_ntxt;
    while (pin < NV_nfilas &&
           NV_filas[pin].ini + NV_filas[pin].len <= NV_PIN_TEXTO)
        pin++;
    fin = NV_nfilas - 128;   /* margen: no tocar las ultimas filas */
    if (fin <= pin) return 0;
    drop_ini = pin ? NV_filas[pin - 1].ini + NV_filas[pin - 1].len : 0;
    drop_fin = NV_filas[fin].ini;
    if (drop_fin <= drop_ini) return 0;
    drop_bytes = drop_fin - drop_ini;
    drop_n = fin - pin;
    for (i = pin; i < fin; i++) drop_alto += NV_filas[i].alto;
    /* texto: la cola se mueve justo tras la cabecera fijada */
    for (i = drop_fin; i < NV_ntxt; i++)
        NV_txt[drop_ini + (i - drop_fin)] = NV_txt[i];
    NV_ntxt -= drop_bytes;
    for (i = fin; i < NV_nfilas; i++) NV_filas[i].ini -= drop_bytes;
    for (i = fin; i < NV_nfilas; i++)
        NV_filas[pin + (i - fin)] = NV_filas[i];
    NV_nfilas -= drop_n;
    NV_y_hueco += drop_alto;
    NV_filas_soltadas += drop_n;
    /* enlaces: se compactan; los que solapan lo soltado se pierden */
    w = 0;
    for (i = 0; i < NV_nenl; i++) {
        if (NV_enl[i].f1 < pin) {
            NV_enl[w++] = NV_enl[i];
        } else if (NV_enl[i].f0 >= fin) {
            NV_enl[i].f0 -= drop_n;
            NV_enl[i].f1 -= drop_n;
            NV_enl[w++] = NV_enl[i];
        }
    }
    NV_nenl = w;
    if (NV_foco_enl >= NV_nenl) NV_foco_enl = -1;
    /* campos: igual (fila/alto) */
    w = 0;
    for (i = 0; i < NV_ncampos; i++) {
        int f = NV_campos[i].fila, a = NV_campos[i].alto;
        if (f < 0 || f + a <= pin) {
            NV_campos[w++] = NV_campos[i];
        } else if (f >= fin) {
            NV_campos[i].fila -= drop_n;
            NV_campos[w++] = NV_campos[i];
        }
    }
    NV_ncampos = w;
    if (NV_foco_campo >= NV_ncampos) NV_foco_campo = -1;
    /* imagenes: desplazar su primera fila conservando la banda */
    for (i = 0; i < NV_nimg; i++) {
        int f = NV_img[i].fila;
        if (f < 0) continue;
        if (f >= fin)
            NV_img[i].fila = f - drop_n;
        else if (f >= pin)
            NV_img[i].fila = pin - (fin - f);
    }
    nv_fy_reconstruye();
    return 1;
}


/* v2.5: hojas externas <link rel="stylesheet"> (max 2, 6K cada una).
   Se traen tras el parse (el DOM ya esta en heap; nsfetch puede
   reusar su bufer estatico sin pisar la pagina). */
#define NV_MAXLINK 6
#define NV_LINKCAP 24576
static int NV_nlink;

static void nv_css_link_uno(dom_node *h) {
    char rel[32], href[256];
    nsfetch_res_t r;
    int i, n, k;
    if (NV_nlink >= NV_MAXLINK) return;
    if (nv_atributo(h, "rel", rel, (int)sizeof(rel))) return;
    {
        const char *q = "stylesheet";
        k = 0;
        while (q[k] && rel[k] &&
               (rel[k] == q[k] || rel[k] + 32 == q[k]))
            k++;
        if (q[k] || rel[k]) return;
    }
    if (nv_atributo(h, "href", href, (int)sizeof(href))) return;
    if (nv_resuelve(href, NV_tmpurl) || !nv_es_url(NV_tmpurl))
        return;
    if (nsfetch_get_ck_to(NV_tmpurl, &r, 6000u) != NSFETCH_OK) return;
    if (r.codigo < 200 || r.codigo > 299 || r.tam <= 0) return;
    n = r.tam > NV_LINKCAP ? NV_LINKCAP : r.tam;
    if (NV_pu.nestilo + n + 2 >= NV_MAXCSS) return;
    NV_pu.estilo[NV_pu.nestilo++] = '\n';
    for (i = 0; i < n; i++)
        NV_pu.estilo[NV_pu.nestilo++] = (char)r.cuerpo[i];
    NV_pu.estilo[NV_pu.nestilo++] = '\n';
    NV_pu.estilo[NV_pu.nestilo] = 0;
    NV_nlink++;
}

static void nv_css_links(dom_node *n, int prof) {
    dom_node *h = 0;
    if (!n || prof > 32 || NV_nlink >= NV_MAXLINK) return;
    if (dom_node_get_first_child(n, &h) != DOM_NO_ERR || !h)
        return;
    for (;;) {
        dom_node_type t = (dom_node_type)0;
        if (dom_node_get_node_type(h, &t) == DOM_NO_ERR &&
            t == DOM_ELEMENT_NODE) {
            char nb[16];
            if (!nv_nom_el(h, nb) && nv_id_nom(nb) == T_LINK)
                nv_css_link_uno(h);
            nv_css_links(h, prof + 1);
            if (NV_nlink >= NV_MAXLINK) {
                dom_node_unref(h);
                return;
            }
        }
        {
            dom_node *s = 0;
            if (dom_node_get_next_sibling(h, &s) != DOM_NO_ERR ||
                !s) {
                dom_node_unref(h);
                break;
            }
            dom_node_unref(h);
            h = s;
        }
    }
}

/* v2.4.3-browser: el prescan de charset de hubbub solo mira los
   primeros 512 bytes; paginas como Wikipedia (con un <html class=...>
   larguisimo antes del <meta>) caian a Windows-1252 y las tildes
   UTF-8 se veian dobles ("Ãº"). Aqui escaneamos los primeros 4K
   (la pagina ya esta entera en memoria) y forzamos solo lo seguro:
   utf-8/ascii -> UTF-8; iso-8859-1/windows-1252 -> Windows-1252;
   el resto: autodeteccion de hubbub (NULL). */
static const char *nv_detecta_enc(const unsigned char *pg, int n) {
    static const char *kw = "charset";
    int lim, i, j;
    if (!pg || n <= 0) return 0;
    if (n >= 3 && pg[0] == 0xEF && pg[1] == 0xBB && pg[2] == 0xBF)
        return "UTF-8";
    lim = n < 4096 ? n : 4096;
    for (i = 0; i + 7 < lim; i++) {
        int ok = 1, v;
        for (j = 0; j < 7; j++) {
            char c = (char)pg[i + j];
            if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
            if (c != kw[j]) { ok = 0; break; }
        }
        if (!ok) continue;
        v = i + 7;
        while (v < lim && (pg[v] == ' ' || pg[v] == '\t' ||
                           pg[v] == '=' || pg[v] == '"' ||
                           pg[v] == '\''))
            v++;
        {
            char tok[24];
            int t = 0;
            while (v < lim && t < 23) {
                char c = (char)pg[v];
                if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                      (c >= '0' && c <= '9') || c == '-' || c == '_'))
                    break;
                if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
                tok[t++] = c;
                v++;
            }
            tok[t] = 0;
            if (!t) continue;
            if (!u_strcmp(tok, "utf-8") || !u_strcmp(tok, "utf8") ||
                !u_strcmp(tok, "ascii") || !u_strcmp(tok, "us-ascii"))
                return "UTF-8";
            if (!u_strcmp(tok, "iso-8859-1") ||
                !u_strcmp(tok, "windows-1252") ||
                !u_strcmp(tok, "latin1"))
                return "Windows-1252";
            return 0;    /* otro charset: que decida hubbub */
        }
    }
    return 0;
}

/* v2.4.3-browser: poda del DOM en documentos grandes.
   Entre trozos de parseo (nunca dentro del callback de hubbub):
   - al empezar el body: CSS (links ya en el DOM) + contexto raiz.
   - al cerrarse un hijo de la raiz: se maqueta ese subarbol y se
     descolga+libera, para que el DOM no acumule todo el documento.
   En documentos pequenos no se usa (ruta de siempre). */
static void nv_poda_datos(dom_node *n) {
    int i;
    if (!n || !NV_css_ok) return;
    /* Una pasada sobre la tabla (<=512) con chequeo de ancestro por
       entrada: O(tabla x profundidad), no O(nodos x tabla). */
    for (i = 0; i < NV_ntab; i++) {
        dom_node *x, *h = 0;
        int dentro = 0;
        if (!NV_tabla[i].dato) continue;
        x = (dom_node *)NV_tabla[i].nodo;
        while (x && x != n) {
            if (dom_node_get_parent_node(x, &h) != DOM_NO_ERR || !h) {
                x = 0;
                break;
            }
            if (x != (dom_node *)NV_tabla[i].nodo)
                dom_node_unref(x);
            x = h;
            h = 0;
        }
        if (x == n) dentro = 1;
        if (x && x != (dom_node *)NV_tabla[i].nodo)
            dom_node_unref(x);
        if (dentro) {
            css_libcss_node_data_handler(&NV_sel,
                CSS_NODE_DELETED, 0, NV_tabla[i].nodo, 0,
                NV_tabla[i].dato);
            NV_tabla[i].dato = 0;
            NV_tabla[i].nodo = 0;
        }
    }
}

static void nv_poda_css_init(void) {
    nv_sel_init();
    NV_nlink = 0;
    nv_css_links((dom_node *)NV_pu.doc, 0);
    nv_head_prep((dom_node *)NV_pu.doc, 0);
    nv_css_ini(NV_pu.nestilo ? NV_pu.estilo : 0, NV_pu.nestilo);
    NV_pu.css_lista = 1;
    NV_pu.css_pend = 0;
    NV_img_t0 = (unsigned)u_ticks();
    NV_img_agotado = 0;
    NV_fg = -1;
    NV_bg = -1;
    NV_al = 0;
    NV_px = NV_PX;
    if (NV_pu.raiz)
        nv_estilo_nodo(NV_pu.raiz);
    NV_pu.fg0c = NV_fg;
    NV_pu.bg0c = NV_bg;
    NV_pu.al0c = NV_last_al >= 0 ? NV_last_al : 0;
    NV_pu.px0c = NV_px;
    NV_pu.bgexp0c = NV_last_bgexp ? 1 : 0;
}

static void nv_poda_layout(void) {
    dom_node *parent = NV_pu.podar_padre, *h = 0;
    int i, idx_par = -1, abierto;
    if (!NV_pu.podar || !parent) return;
    /* Si hay un hijo del padre abierto en la pila, descolgarlo
       liberaria el nodo que el parser sigue usando; pero sus
       hermanos cerrados si se pueden maquetar y liberar (el parser
       ya no los toca). Sin hijo abierto, estan todos cerrados. */
    for (i = 0; i < NV_pu.npila; i++)
        if (NV_pu.pila[i] == parent) { idx_par = i; break; }
    abierto = (idx_par >= 0 && NV_pu.npila - 1 > idx_par);
    NV_fg = NV_pu.fg0c;
    NV_bg = NV_pu.bg0c;
    NV_al = NV_pu.al0c;
    NV_px = NV_pu.px0c;
    NV_bgexp = NV_pu.bgexp0c;
    NV_sub = 0;
    NV_b = 0;
    /* Sin hijo abierto: se maqueta el padre entero en orden (con sus
       ancestros aun colgando: cascada correcta). Con hijo abierto:
       cada hermano cerrado se maqueta al liberarlo. Si las filas ya
       estan llenas el contenido sobrante no se ve: se libera sin
       maquetar (paginas enormes). */
    if (!abierto && NV_nfilas < NV_MAXFILAS - 2)
        nv_recorre(parent, 0);
    if (dom_node_get_first_child(parent, &h) != DOM_NO_ERR) h = 0;
    while (h) {
        dom_node *s = 0, *viejo = 0;
        int es_cabeza = (h == NV_pu.cabeza);
        int en_pila = 0, k;
        if (dom_node_get_next_sibling(h, &s) != DOM_NO_ERR) s = 0;
        for (k = 0; k < NV_pu.npila; k++)
            if (NV_pu.pila[k] == h) { en_pila = 1; break; }
        if (!es_cabeza && !en_pila) {
            if (abierto && NV_nfilas < NV_MAXFILAS - 2)
                nv_recorre(h, 0);
            nv_poda_datos(h);
            if (dom_node_remove_child(parent, h, &viejo) ==
                    DOM_NO_ERR && viejo)
                dom_node_unref(viejo);
        }
        dom_node_unref(h);
        h = s;
    }
    NV_pu.podar = 0;
    NV_pu.podar_padre = 0;
}

/* ---- v2.5 JS (Duktape): scripts parser-inserted (se ejecutan al
 * cerrar </script>, con el DOM parcial construido hasta ahi;
 * document.write se parsea en ese mismo punto), eventos basicos
 * (DOMContentLoaded/load/click con burbuja) y el DOM minimo de la
 * fase 1. ---- */
static long NV_js_pasos = 0;

duk_bool_t dukky_check_timeout(void *udata) {
    (void)udata;
    return (++NV_js_pasos > 30000000L) ? 1 : 0;
}

static void *nv_js_alloc(void *udata, duk_size_t sz) {
    (void)udata;
    return u_malloc((int)sz);
}
static void *nv_js_realloc(void *udata, void *p, duk_size_t sz) {
    (void)udata;
    return u_realloc(p, (int)sz);
}
static void nv_js_freefn(void *udata, void *p) {
    (void)udata;
    u_free(p);
}
static void nv_js_fatal(void *udata, const char *msg) {
    (void)udata;
    u_print("JSFATAL ");
    u_print(msg ? msg : "?");
    u_print("\n");
    abort();
}

/* buffer de document.write */
static char *NV_js_write = 0;
static int NV_js_write_n = 0, NV_js_write_cap = 0;
/* contexto JS vivo durante el parseo (uno por documento) */
static duk_context *NV_js_ctx = 0;

static void nv_js_write_add(const char *s, int n) {
    int i;
    if (NV_js_write_n + n > 262144)
        n = 262144 - NV_js_write_n;
    if (n <= 0) return;
    if (NV_js_write_n + n + 1 > NV_js_write_cap) {
        int nc = NV_js_write_cap ? NV_js_write_cap * 2 : 4096;
        char *nb;
        while (nc < NV_js_write_n + n + 1) nc *= 2;
        nb = (char *)u_realloc(NV_js_write, (unsigned)nc);
        if (!nb) return;
        NV_js_write = nb;
        NV_js_write_cap = nc;
    }
    for (i = 0; i < n; i++)
        NV_js_write[NV_js_write_n + i] = s[i];
    NV_js_write_n += n;
    NV_js_write[NV_js_write_n] = 0;
}

/* Parsea un fragmento HTML dentro de un nodo existente (semilla de
 * pila = destino), reutilizando el handler de tokens sobre el
 * documento principal (sigue vivo durante el cierre). */
static void nv_js_parse_en(dom_node *destino, const char *html, int n,
                           int js_auto) {
    nv_t frag;
    hubbub_parser *ps = 0;
    hubbub_parser_optparams prm;
    hubbub_error r;
    int i;
    uint8_t *b = (uint8_t *)&frag;
    if (!destino || !html || n <= 0) return;
    for (i = 0; i < (int)sizeof(frag); i++) b[i] = 0;
    frag.doc = NV_pu.doc;
    frag.salta = -1;
    frag.js_auto = js_auto;   /* 1 solo para document.write en parseo */
    nv_empuja(&frag, destino, T_OTRO);
    r = hubbub_parser_create(0, 0, &ps);
    if (r != HUBBUB_OK || !ps) return;
    frag.ps = ps;
    prm.token_handler.handler = nv_tok;
    prm.token_handler.pw = &frag;
    r = hubbub_parser_setopt(ps, HUBBUB_PARSER_TOKEN_HANDLER, &prm);
    if (r == HUBBUB_OK) {
        prm.error_handler.handler = nv_hubbub_err;
        prm.error_handler.pw = &frag;
        r = hubbub_parser_setopt(ps, HUBBUB_PARSER_ERROR_HANDLER, &prm);
    }
    if (r == HUBBUB_OK)
        r = hubbub_parser_parse_chunk(ps, (const uint8_t *)html,
                                      (size_t)n);
    if (r == HUBBUB_OK)
        r = hubbub_parser_completed(ps);
    hubbub_parser_destroy(ps);
    nv_script_libera(&frag);   /* scripts del fragmento: no se ejecutan */
}

/* Strings crecientes para textContent/innerHTML */
typedef struct {
    char *buf;
    int n, cap;
} nv_str_t;

static void nv_str_add(nv_str_t *s, const char *p, int n) {
    int i;
    if (s->n + n + 1 > s->cap) {
        int nc = s->cap ? s->cap * 2 : 1024;
        char *nb;
        while (nc < s->n + n + 1) nc *= 2;
        nb = (char *)u_realloc(s->buf, (unsigned)nc);
        if (!nb) return;
        s->buf = nb;
        s->cap = nc;
    }
    for (i = 0; i < n; i++)
        s->buf[s->n + i] = p[i];
    s->n += n;
    s->buf[s->n] = 0;
}

static void nv_js_colecta(dom_node *n, nv_str_t *s, int *pres, int prof) {
    dom_node *h = 0;
    if (!n || *pres <= 0 || prof > 48) return;
    if (dom_node_get_first_child(n, &h) != DOM_NO_ERR || !h) return;
    while (h) {
        dom_node *sig = 0;
        dom_node_type tt = (dom_node_type)0;
        if (dom_node_get_next_sibling(h, &sig) != DOM_NO_ERR) sig = 0;
        (*pres)--;
        if (dom_node_get_node_type(h, &tt) == DOM_NO_ERR) {
            if (tt == DOM_TEXT_NODE) {
                dom_string *ds = 0;
                if (dom_characterdata_get_data(
                        (dom_characterdata *)h, &ds) == DOM_NO_ERR && ds) {
                    nv_str_add(s, (const char *)dom_string_data(ds),
                               (int)dom_string_byte_length(ds));
                    dom_string_unref(ds);
                }
            } else {
                nv_js_colecta(h, s, pres, prof + 1);
            }
        }
        dom_node_unref(h);
        h = sig;
        if (*pres <= 0) break;
    }
}

static void nv_js_escape(nv_str_t *s, const char *p, int n) {
    int i;
    for (i = 0; i < n; i++) {
        char c = p[i];
        if (c == '&') nv_str_add(s, "&amp;", 5);
        else if (c == '<') nv_str_add(s, "&lt;", 4);
        else if (c == '>') nv_str_add(s, "&gt;", 4);
        else nv_str_add(s, &c, 1);
    }
}

static void nv_js_serializa(dom_node *n, nv_str_t *s, int *pres, int prof) {
    dom_node *h = 0;
    if (!n || *pres <= 0 || prof > 48) return;
    if (dom_node_get_first_child(n, &h) != DOM_NO_ERR || !h) return;
    while (h) {
        dom_node *sig = 0;
        dom_node_type tt = (dom_node_type)0;
        if (dom_node_get_next_sibling(h, &sig) != DOM_NO_ERR) sig = 0;
        (*pres)--;
        if (dom_node_get_node_type(h, &tt) == DOM_NO_ERR) {
            if (tt == DOM_TEXT_NODE) {
                dom_string *ds = 0;
                if (dom_characterdata_get_data(
                        (dom_characterdata *)h, &ds) == DOM_NO_ERR && ds) {
                    nv_js_escape(s, (const char *)dom_string_data(ds),
                                 (int)dom_string_byte_length(ds));
                    dom_string_unref(ds);
                }
            } else if (tt == DOM_ELEMENT_NODE) {
                char b[256], nb[16];
                static const char *attrs[6] = {
                    "id", "class", "src", "href", "alt", "title"
                };
                int ai;
                if (!nv_nom_el(h, nb)) {
                    int es_vacio = nv_es_vacio(nv_tag_id(nb, (int)u_strlen(nb)));
                    nv_str_add(s, "<", 1);
                    nv_str_add(s, nb, (int)u_strlen(nb));
                    for (ai = 0; ai < 6; ai++) {
                        if (!nv_atributo(h, attrs[ai], b, (int)sizeof(b))) {
                            nv_str_add(s, " ", 1);
                            nv_str_add(s, attrs[ai],
                                       (int)u_strlen(attrs[ai]));
                            nv_str_add(s, "=\"", 2);
                            nv_js_escape(s, b, (int)u_strlen(b));
                            nv_str_add(s, "\"", 1);
                        }
                    }
                    nv_str_add(s, ">", 1);
                    if (!es_vacio) {
                        nv_js_serializa(h, s, pres, prof + 1);
                        nv_str_add(s, "</", 2);
                        nv_str_add(s, nb, (int)u_strlen(nb));
                        nv_str_add(s, ">", 1);
                    }
                }
            }
        }
        dom_node_unref(h);
        h = sig;
        if (*pres <= 0) break;
    }
}

/* Busca por tag (modo 0, clave en minusculas) o por id (modo 1).
 * Devuelve nodo con referencia propia (el llamador la transfiere). */
static dom_node *nv_js_halla(dom_node *n, int modo, const char *clave,
                             int *pres) {
    dom_node *h = 0;
    if (!n || *pres <= 0) return 0;
    (*pres)--;
    if (modo == 0) {
        char b[16];
        if (!nv_nom_el(n, b) && !u_strcmp(b, clave)) {
            dom_node_ref(n);
            return n;
        }
    } else {
        char b[256];
        if (!nv_atributo(n, "id", b, (int)sizeof(b)) &&
            !u_strcmp(b, clave)) {
            dom_node_ref(n);
            return n;
        }
    }
    if (dom_node_get_first_child(n, &h) != DOM_NO_ERR || !h) return 0;
    while (h) {
        dom_node *sig = 0, *f;
        if (dom_node_get_next_sibling(h, &sig) != DOM_NO_ERR) sig = 0;
        f = nv_js_halla(h, modo, clave, pres);
        if (f) {
            dom_node_unref(h);
            return f;
        }
        dom_node_unref(h);
        h = sig;
        if (*pres <= 0) break;
    }
    return 0;
}

static void nv_js_vacia(dom_node *n) {
    dom_node *h = 0;
    if (!n) return;
    if (dom_node_get_first_child(n, &h) != DOM_NO_ERR || !h) return;
    while (h) {
        dom_node *sig = 0, *viejo = 0;
        if (dom_node_get_next_sibling(h, &sig) != DOM_NO_ERR) sig = 0;
        if (dom_node_remove_child(n, h, &viejo) == DOM_NO_ERR && viejo)
            dom_node_unref(viejo);
        dom_node_unref(h);
        h = sig;
    }
}

static void nv_js_pon_texto(dom_node *n, const char *s, int len) {
    dom_string *ds = 0;
    dom_text *tx = 0;
    dom_node *viejo = 0;
    if (!n) return;
    if (dom_string_create((const unsigned char *)s, (unsigned)len,
                          &ds) != DOM_NO_ERR || !ds)
        return;
    if (dom_document_create_text_node(NV_pu.doc, ds,
            (struct dom_text **)&tx) == DOM_NO_ERR && tx) {
        if (dom_node_append_child(n, (dom_node *)tx, &viejo) ==
                DOM_NO_ERR && viejo)
            dom_node_unref(viejo);
        dom_node_unref((dom_node *)tx);
    }
    dom_string_unref(ds);
}

static int nv_js_set_atributo(dom_node *n, const char *nom,
                              const char *val) {
    dom_string *nm = 0, *v = 0;
    int r = -1;
    if (!n || !nom || !val) return -1;
    if (dom_string_create((const unsigned char *)nom,
                          (unsigned)u_strlen(nom), &nm) != DOM_NO_ERR ||
        !nm)
        return -1;
    if (dom_string_create((const unsigned char *)val,
                          (unsigned)u_strlen(val), &v) == DOM_NO_ERR &&
        v) {
        if (dom_element_set_attribute((dom_element *)n, nm, v) ==
            DOM_NO_ERR)
            r = 0;
    }
    if (v) dom_string_unref(v);
    dom_string_unref(nm);
    return r;
}

/* --- bindings Duktape --- */
static dom_node *nv_js_este(duk_context *ctx) {
    dom_node *n = 0;
    duk_push_this(ctx);
    duk_get_prop_string(ctx, -1, "__n");
    n = (dom_node *)duk_get_pointer(ctx, -1);
    duk_pop_2(ctx);
    return n;
}

static dom_node *nv_js_arg_nodo(duk_context *ctx, duk_idx_t idx) {
    dom_node *n = 0;
    duk_get_prop_string(ctx, idx, "__n");
    n = (dom_node *)duk_get_pointer(ctx, -1);
    duk_pop(ctx);
    return n;
}

static duk_ret_t nv_js_elem_fin(duk_context *ctx) {
    dom_node *n = nv_js_este(ctx);
    if (n) dom_node_unref(n);
    return 0;
}

static void nv_js_proxy(duk_context *ctx, dom_node *n, int con_ref) {
    if (!n) {
        duk_push_null(ctx);
        return;
    }
    if (con_ref) dom_node_ref(n);
    duk_push_object(ctx);
    duk_push_pointer(ctx, n);
    duk_put_prop_string(ctx, -2, "__n");
    duk_push_heap_stash(ctx);
    duk_get_prop_string(ctx, -1, "__elemproto");
    duk_remove(ctx, -2);
    duk_set_prototype(ctx, -2);
    duk_push_c_function(ctx, nv_js_elem_fin, 0);
    duk_set_finalizer(ctx, -2);
    duk_push_object(ctx);   /* style vacio: asignaciones silenciosas */
    duk_put_prop_string(ctx, -2, "style");
}

static duk_ret_t nv_js_get_text(duk_context *ctx) {
    dom_node *n = nv_js_este(ctx);
    nv_str_t s;
    int pres = 200000;
    s.buf = 0;
    s.n = 0;
    s.cap = 0;
    if (n) nv_js_colecta(n, &s, &pres, 0);
    duk_push_lstring(ctx, s.buf ? s.buf : "", (duk_size_t)s.n);
    if (s.buf) u_free(s.buf);
    return 1;
}

static duk_ret_t nv_js_set_text(duk_context *ctx) {
    dom_node *n = nv_js_este(ctx);
    const char *str = duk_to_string(ctx, 0);
    if (n && str) {
        nv_js_vacia(n);
        nv_js_pon_texto(n, str, (int)u_strlen(str));
    }
    duk_push_undefined(ctx);
    return 1;
}

static duk_ret_t nv_js_get_inner(duk_context *ctx) {
    dom_node *n = nv_js_este(ctx);
    nv_str_t s;
    int pres = 200000;
    s.buf = 0;
    s.n = 0;
    s.cap = 0;
    if (n) nv_js_serializa(n, &s, &pres, 0);
    duk_push_lstring(ctx, s.buf ? s.buf : "", (duk_size_t)s.n);
    if (s.buf) u_free(s.buf);
    return 1;
}

static duk_ret_t nv_js_set_inner(duk_context *ctx) {
    dom_node *n = nv_js_este(ctx);
    const char *str = duk_to_string(ctx, 0);
    if (n && str) {
        nv_js_vacia(n);
        nv_js_parse_en(n, str, (int)u_strlen(str), 0);
    }
    duk_push_undefined(ctx);
    return 1;
}

static duk_ret_t nv_js_get_tag(duk_context *ctx) {
    dom_node *n = nv_js_este(ctx);
    char b[16], up[16];
    int i;
    if (!n || nv_nom_el(n, b)) {
        duk_push_undefined(ctx);
        return 1;
    }
    for (i = 0; b[i]; i++)
        up[i] = (char)(b[i] >= 'a' && b[i] <= 'z' ? b[i] - 32 : b[i]);
    up[i] = 0;
    duk_push_string(ctx, up);
    return 1;
}

static duk_ret_t nv_js_get_id(duk_context *ctx) {
    dom_node *n = nv_js_este(ctx);
    char b[256];
    if (n && !nv_atributo(n, "id", b, (int)sizeof(b)))
        duk_push_string(ctx, b);
    else
        duk_push_string(ctx, "");
    return 1;
}

static duk_ret_t nv_js_set_id(duk_context *ctx) {
    dom_node *n = nv_js_este(ctx);
    if (n) nv_js_set_atributo(n, "id", duk_to_string(ctx, 0));
    duk_push_undefined(ctx);
    return 1;
}

static duk_ret_t nv_js_get_class(duk_context *ctx) {
    dom_node *n = nv_js_este(ctx);
    char b[256];
    if (n && !nv_atributo(n, "class", b, (int)sizeof(b)))
        duk_push_string(ctx, b);
    else
        duk_push_string(ctx, "");
    return 1;
}

static duk_ret_t nv_js_set_class(duk_context *ctx) {
    dom_node *n = nv_js_este(ctx);
    if (n) nv_js_set_atributo(n, "class", duk_to_string(ctx, 0));
    duk_push_undefined(ctx);
    return 1;
}

static duk_ret_t nv_js_append(duk_context *ctx) {
    dom_node *n = nv_js_este(ctx);
    dom_node *hijo = nv_js_arg_nodo(ctx, 0);
    if (n && hijo) {
        dom_node *viejo = 0;
        if (dom_node_append_child(n, hijo, &viejo) == DOM_NO_ERR &&
            viejo)
            dom_node_unref(viejo);
    }
    duk_push_this(ctx);
    return 1;
}

static duk_ret_t nv_js_set_attr(duk_context *ctx) {
    dom_node *n = nv_js_este(ctx);
    if (n && duk_get_top(ctx) >= 2)
        nv_js_set_atributo(n, duk_to_string(ctx, 0),
                           duk_to_string(ctx, 1));
    duk_push_undefined(ctx);
    return 1;
}

static duk_ret_t nv_js_get_attr(duk_context *ctx) {
    dom_node *n = nv_js_este(ctx);
    char b[512];
    if (n && duk_get_top(ctx) >= 1 &&
        !nv_atributo(n, duk_to_string(ctx, 0), b, (int)sizeof(b)))
        duk_push_string(ctx, b);
    else
        duk_push_null(ctx);
    return 1;
}

static duk_ret_t nv_js_doc_write(duk_context *ctx) {
    duk_idx_t i, n = duk_get_top(ctx);
    for (i = 0; i < n; i++) {
        const char *s = duk_safe_to_string(ctx, i);
        if (s) nv_js_write_add(s, (int)u_strlen(s));
    }
    duk_push_undefined(ctx);
    return 1;
}

static duk_ret_t nv_js_doc_writeln(duk_context *ctx) {
    duk_idx_t i, n = duk_get_top(ctx);
    for (i = 0; i < n; i++) {
        const char *s = duk_safe_to_string(ctx, i);
        if (s) nv_js_write_add(s, (int)u_strlen(s));
    }
    nv_js_write_add("\n", 1);
    duk_push_undefined(ctx);
    return 1;
}

static duk_ret_t nv_js_get_by_id(duk_context *ctx) {
    const char *id = duk_to_string(ctx, 0);
    int pres = 300000;
    dom_node *f = 0;
    if (id && NV_pu.doc)
        f = nv_js_halla((dom_node *)NV_pu.doc, 1, id, &pres);
    if (f)
        nv_js_proxy(ctx, f, 0);   /* halla ya dio referencia propia */
    else
        duk_push_null(ctx);
    return 1;
}

static duk_ret_t nv_js_create_el(duk_context *ctx) {
    const char *tag = duk_to_string(ctx, 0);
    dom_string *nm = 0;
    dom_element *el = 0;
    char b[32];
    int i;
    if (!tag || !NV_pu.doc) {
        duk_push_null(ctx);
        return 1;
    }
    for (i = 0; tag[i] && i < 31; i++) {
        char c = tag[i];
        b[i] = (char)(c >= 'A' && c <= 'Z' ? c + 32 : c);
    }
    b[i] = 0;
    if (dom_string_create((const unsigned char *)b, (unsigned)i,
                          &nm) != DOM_NO_ERR || !nm) {
        duk_push_null(ctx);
        return 1;
    }
    if (dom_document_create_element(NV_pu.doc, nm, &el) != DOM_NO_ERR ||
        !el) {
        dom_string_unref(nm);
        duk_push_null(ctx);
        return 1;
    }
    dom_string_unref(nm);
    nv_js_proxy(ctx, (dom_node *)el, 0);   /* create-owned ref */
    return 1;
}

static void nv_js_colecta_tag(dom_node *n, const char *clave,
                              duk_context *ctx, duk_idx_t arr, int *cnt,
                              int *pres, int prof) {
    dom_node *h = 0;
    char b[16];
    if (!n || *pres <= 0 || prof > 48) return;
    if (!nv_nom_el(n, b) && !u_strcmp(b, clave)) {
        nv_js_proxy(ctx, n, 1);
        duk_put_prop_index(ctx, arr, (duk_idx_t)*cnt);
        (*cnt)++;
    }
    (*pres)--;
    if (dom_node_get_first_child(n, &h) != DOM_NO_ERR || !h) return;
    while (h) {
        dom_node *sig = 0;
        if (dom_node_get_next_sibling(h, &sig) != DOM_NO_ERR) sig = 0;
        nv_js_colecta_tag(h, clave, ctx, arr, cnt, pres, prof + 1);
        dom_node_unref(h);
        h = sig;
        if (*pres <= 0) break;
    }
}

static duk_ret_t nv_js_get_by_tag(duk_context *ctx) {
    const char *tag = duk_to_string(ctx, 0);
    char b[32];
    int i, cnt = 0, pres = 300000;
    duk_idx_t arr;
    if (!tag) tag = "";
    for (i = 0; tag[i] && i < 31; i++) {
        char c = tag[i];
        b[i] = (char)(c >= 'A' && c <= 'Z' ? c + 32 : c);
    }
    b[i] = 0;
    duk_push_array(ctx);
    arr = duk_get_top_index(ctx);
    if (NV_pu.doc)
        nv_js_colecta_tag((dom_node *)NV_pu.doc, b, ctx, arr, &cnt,
                          &pres, 0);
    return 1;
}

static duk_ret_t nv_js_cons_log(duk_context *ctx) {
    duk_idx_t i, n = duk_get_top(ctx);
    for (i = 0; i < n; i++) {
        if (i > 0) u_print(" ");
        u_print(duk_safe_to_string(ctx, i));
    }
    u_print("\n");
    duk_push_undefined(ctx);
    return 1;
}

static duk_ret_t nv_js_alert(duk_context *ctx) {
    u_print("[alert] ");
    if (duk_get_top(ctx) >= 1)
        u_print(duk_safe_to_string(ctx, 0));
    u_print("\n");
    duk_push_undefined(ctx);
    return 1;
}

static void nv_js_def_acc(duk_context *ctx, const char *nom,
                          duk_c_function getf, duk_c_function setf) {
    duk_idx_t obj = duk_get_top_index(ctx);
    duk_uint_t flags = DUK_DEFPROP_CONFIGURABLE |
                       DUK_DEFPROP_HAVE_CONFIGURABLE | DUK_DEFPROP_FORCE;
    duk_push_string(ctx, nom);
    if (getf) {
        duk_push_c_function(ctx, getf, 0);
        flags |= DUK_DEFPROP_HAVE_GETTER;
    }
    if (setf) {
        duk_push_c_function(ctx, setf, 1);
        flags |= DUK_DEFPROP_HAVE_SETTER;
    }
    duk_def_prop(ctx, obj, flags);
}

/* ---- eventos basicos: registro en el objeto global __ev
 * (clave "w|tipo" para window, "n<ptr>|tipo" para nodos; el documento
 * usa su puntero) y despacho con burbuja nodo->...->documento->window.
 * Event minimo {type,target,currentTarget,bubbles,cancelBubble,
 * defaultPrevented,preventDefault(),stopPropagation()}. ---- */
static void nv_js_ev_clave(char *sal, int caps, dom_node *n,
                           const char *tipo) {
    int i = 0, k = 0;
    if (!n) {
        if (caps > 2) { sal[0] = 'w'; sal[1] = '|'; sal[2] = 0; i = 2; }
    } else {
        unsigned v = (unsigned)(uint32_t)n;
        int s;
        sal[i++] = 'n';
        for (s = 28; s >= 0; s -= 4) {
            unsigned d = (v >> s) & 15u;
            sal[i++] = (char)(d < 10 ? '0' + (int)d : 'a' + (int)d - 10);
        }
        sal[i++] = '|';
    }
    while (tipo && tipo[k] && i < caps - 1) sal[i++] = tipo[k++];
    sal[i] = 0;
}

static dom_node *nv_js_este_ev(duk_context *ctx) {
    dom_node *n = 0;
    duk_push_this(ctx);
    duk_get_prop_string(ctx, -1, "__n");
    if (duk_get_type(ctx, -1) == DUK_TYPE_POINTER)
        n = (dom_node *)duk_get_pointer(ctx, -1);
    duk_pop_2(ctx);
    return n;   /* 0 = window (o this sin nodo) */
}

static duk_ret_t nv_js_ev_prevent(duk_context *ctx) {
    duk_push_this(ctx);
    duk_push_true(ctx);
    duk_put_prop_string(ctx, -2, "defaultPrevented");
    duk_pop(ctx);
    duk_push_undefined(ctx);
    return 1;
}

static duk_ret_t nv_js_ev_stop(duk_context *ctx) {
    duk_push_this(ctx);
    duk_push_true(ctx);
    duk_put_prop_string(ctx, -2, "cancelBubble");
    duk_pop(ctx);
    duk_push_undefined(ctx);
    return 1;
}

/* destino!=0: target = proxy(destino); destino==0 && tgt_ventana:
 * target = window; destino==0 && !tgt_ventana: target = null. */
static void nv_js_ev_objeto(duk_context *ctx, const char *tipo,
                            dom_node *destino, int tgt_ventana,
                            int burbujas) {
    duk_idx_t o;
    duk_push_object(ctx);
    o = duk_get_top_index(ctx);
    duk_push_string(ctx, tipo ? tipo : "");
    duk_put_prop_string(ctx, o, "type");
    if (destino)
        nv_js_proxy(ctx, destino, 1);
    else if (tgt_ventana)
        duk_push_global_object(ctx);
    else
        duk_push_null(ctx);
    duk_put_prop_string(ctx, o, "target");
    duk_push_null(ctx);
    duk_put_prop_string(ctx, o, "currentTarget");
    if (burbujas) duk_push_true(ctx); else duk_push_false(ctx);
    duk_put_prop_string(ctx, o, "bubbles");
    duk_push_false(ctx);
    duk_put_prop_string(ctx, o, "cancelBubble");
    duk_push_false(ctx);
    duk_put_prop_string(ctx, o, "defaultPrevented");
    duk_push_c_function(ctx, nv_js_ev_prevent, 0);
    duk_put_prop_string(ctx, o, "preventDefault");
    duk_push_c_function(ctx, nv_js_ev_stop, 0);
    duk_put_prop_string(ctx, o, "stopPropagation");
}

static void nv_js_ev_fuego(duk_context *ctx, dom_node *nodo,
                           const char *tipo, duk_idx_t ev) {
    char clave[48];
    duk_idx_t reg, arr;
    int i, len;
    nv_js_ev_clave(clave, (int)sizeof(clave), nodo, tipo);
    duk_get_global_string(ctx, "__ev");
    reg = duk_get_top_index(ctx);
    if (duk_get_type(ctx, reg) != DUK_TYPE_OBJECT) { duk_pop(ctx); return; }
    duk_get_prop_string(ctx, reg, clave);
    if (!duk_is_array(ctx, -1)) { duk_pop_2(ctx); return; }
    arr = duk_get_top_index(ctx);
    duk_get_prop_string(ctx, arr, "length");
    len = (int)duk_to_number(ctx, -1);
    duk_pop(ctx);
    for (i = 0; i < len; i++) {
        duk_get_prop_index(ctx, arr, (duk_idx_t)i);
        if (!duk_is_callable(ctx, -1)) { duk_pop(ctx); continue; }
        /* duk_pcall_method: pila [fn, this, arg] */
        if (nodo)
            nv_js_proxy(ctx, nodo, 1);
        else
            duk_push_global_object(ctx);
        duk_dup(ctx, ev);
        NV_js_pasos = 0;
        if (duk_pcall_method(ctx, 1) != 0) {
            u_print("JSERR ev ");
            u_print(tipo);
            u_print(" ");
            u_print(duk_safe_to_string(ctx, -1));
            u_print("\n");
        }
        duk_pop(ctx);
    }
    duk_pop_2(ctx);
}

/* Despacha el objeto evento (en el indice ev) desde destino subiendo
 * por padres hasta el documento y la ventana. Devuelve 1 si no se
 * llamo a preventDefault(). */
static int nv_js_dispara_ev(duk_context *ctx, dom_node *destino,
                            duk_idx_t ev) {
    char tipo[32];
    dom_node *cur = destino, *doc = (dom_node *)NV_pu.doc;
    int burbujas = 1, r;
    duk_get_prop_string(ctx, ev, "type");
    {
        const char *t = duk_to_string(ctx, -1);
        int i = 0;
        while (t && t[i] && i < 31) { tipo[i] = t[i]; i++; }
        tipo[i] = 0;
    }
    duk_pop(ctx);
    if (cur) dom_node_ref(cur);
    for (;;) {
        dom_node *sig = 0;
        if (cur)
            nv_js_proxy(ctx, cur, 1);
        else
            duk_push_global_object(ctx);
        duk_put_prop_string(ctx, ev, "currentTarget");
        nv_js_ev_fuego(ctx, cur, tipo, ev);
        duk_get_prop_string(ctx, ev, "bubbles");
        burbujas = duk_to_boolean(ctx, -1);
        duk_pop(ctx);
        duk_get_prop_string(ctx, ev, "cancelBubble");
        r = duk_to_boolean(ctx, -1);
        duk_pop(ctx);
        if (r || !burbujas || !cur) break;
        if (cur == doc) {
            dom_node_unref(cur);
            cur = 0;   /* siguiente: window */
            continue;
        }
        if (dom_node_get_parent_node(cur, &sig) == DOM_NO_ERR && sig) {
            dom_node_unref(cur);
            cur = sig;
        } else {
            dom_node_unref(cur);
            cur = doc;
            if (cur) dom_node_ref(cur);
        }
    }
    if (cur) dom_node_unref(cur);
    duk_get_prop_string(ctx, ev, "defaultPrevented");
    r = !duk_to_boolean(ctx, -1);
    duk_pop(ctx);
    return r;
}

static int nv_js_dispara(duk_context *ctx, dom_node *destino,
                         const char *tipo) {
    duk_idx_t ev;
    int r;
    nv_js_ev_objeto(ctx, tipo, destino, destino == 0, 1);
    ev = duk_get_top_index(ctx);
    r = nv_js_dispara_ev(ctx, destino, ev);
    duk_pop(ctx);
    return r;
}

static duk_ret_t nv_js_event_ctor(duk_context *ctx) {
    const char *tipo = "";
    int burbujas = 0;
    if (duk_get_top(ctx) >= 1)
        tipo = duk_to_string(ctx, 0);
    if (duk_get_top(ctx) >= 2 && duk_is_object(ctx, 1)) {
        duk_get_prop_string(ctx, 1, "bubbles");
        burbujas = duk_to_boolean(ctx, -1);
        duk_pop(ctx);
    }
    nv_js_ev_objeto(ctx, tipo, 0, 0, burbujas);
    return 1;
}

/* __ev[clave] asegurada como array en la pila (con __ev debajo). */
static duk_idx_t nv_js_ev_array(duk_context *ctx, const char *clave,
                                int crear, duk_idx_t *reg_out) {
    duk_idx_t reg;
    duk_get_global_string(ctx, "__ev");
    reg = duk_get_top_index(ctx);
    if (reg_out) *reg_out = reg;
    if (duk_get_type(ctx, reg) != DUK_TYPE_OBJECT) {
        duk_push_undefined(ctx);
        return duk_get_top_index(ctx);
    }
    duk_get_prop_string(ctx, reg, clave);
    if (!duk_is_array(ctx, -1) && crear) {
        duk_pop(ctx);
        duk_push_array(ctx);
        duk_dup(ctx, -1);
        duk_put_prop_string(ctx, reg, clave);
    }
    return duk_get_top_index(ctx);
}

static duk_ret_t nv_js_add_ev(duk_context *ctx) {
    char clave[48];
    duk_idx_t reg, arr;
    const char *tipo;
    if (duk_get_top(ctx) < 2 || !duk_is_callable(ctx, 1)) {
        duk_push_undefined(ctx);
        return 1;
    }
    tipo = duk_to_string(ctx, 0);
    nv_js_ev_clave(clave, (int)sizeof(clave), nv_js_este_ev(ctx), tipo);
    arr = nv_js_ev_array(ctx, clave, 1, &reg);
    if (duk_is_array(ctx, arr)) {
        duk_get_prop_string(ctx, arr, "length");
        {
            duk_idx_t len = (duk_idx_t)duk_to_number(ctx, -1);
            duk_pop(ctx);
            duk_dup(ctx, 1);
            duk_put_prop_index(ctx, arr, len);
        }
    }
    duk_pop_2(ctx);   /* arr, __ev */
    duk_push_undefined(ctx);
    return 1;
}

static duk_ret_t nv_js_remove_ev(duk_context *ctx) {
    char clave[48];
    duk_idx_t reg, arr, narr;
    const char *tipo;
    int i, len, cnt = 0;
    if (duk_get_top(ctx) < 2) {
        duk_push_undefined(ctx);
        return 1;
    }
    tipo = duk_to_string(ctx, 0);
    nv_js_ev_clave(clave, (int)sizeof(clave), nv_js_este_ev(ctx), tipo);
    arr = nv_js_ev_array(ctx, clave, 0, &reg);
    if (duk_is_array(ctx, arr)) {
        duk_get_prop_string(ctx, arr, "length");
        len = (int)duk_to_number(ctx, -1);
        duk_pop(ctx);
        duk_push_array(ctx);
        narr = duk_get_top_index(ctx);
        for (i = 0; i < len; i++) {
            duk_get_prop_index(ctx, arr, (duk_idx_t)i);
            if (!duk_equals(ctx, -1, 1)) {
                duk_put_prop_index(ctx, narr, (duk_idx_t)cnt++);
            } else
                duk_pop(ctx);
        }
        duk_dup(ctx, narr);
        duk_put_prop_string(ctx, reg, clave);
        duk_pop(ctx);   /* narr */
    }
    duk_pop_2(ctx);
    duk_push_undefined(ctx);
    return 1;
}

static duk_ret_t nv_js_dispatch_ev(duk_context *ctx) {
    dom_node *destino = 0;
    int r;
    if (duk_get_top(ctx) < 1 || !duk_is_object(ctx, 0)) {
        duk_push_false(ctx);
        return 1;
    }
    duk_get_prop_string(ctx, 0, "target");
    if (duk_get_type(ctx, -1) == DUK_TYPE_OBJECT) {
        duk_get_prop_string(ctx, -1, "__n");
        if (duk_get_type(ctx, -1) == DUK_TYPE_POINTER)
            destino = (dom_node *)duk_get_pointer(ctx, -1);
        duk_pop(ctx);
    }
    duk_pop(ctx);
    if (!destino) {
        destino = nv_js_este_ev(ctx);
        if (destino)
            nv_js_proxy(ctx, destino, 1);
        else
            duk_push_global_object(ctx);
        duk_put_prop_string(ctx, 0, "target");
    }
    r = nv_js_dispara_ev(ctx, destino, 0);
    duk_push_boolean(ctx, r);
    return 1;
}

static duk_ret_t nv_js_elem_click(duk_context *ctx) {
    dom_node *n = nv_js_este(ctx);
    if (n) nv_js_dispara(ctx, n, "click");
    duk_push_undefined(ctx);
    return 1;
}

/* getters perezosos de document (el DOM crece durante el parseo) */
static duk_ret_t nv_js_doc_busca(const char *tag, duk_context *ctx) {
    int pres = 300000;
    dom_node *n = 0;
    if (NV_pu.doc)
        n = nv_js_halla((dom_node *)NV_pu.doc, 0, tag, &pres);
    if (n)
        nv_js_proxy(ctx, n, 0);   /* halla ya dio referencia propia */
    else
        duk_push_null(ctx);
    return 1;
}
static duk_ret_t nv_js_get_body(duk_context *ctx) {
    return nv_js_doc_busca("body", ctx);
}
static duk_ret_t nv_js_get_head(duk_context *ctx) {
    return nv_js_doc_busca("head", ctx);
}
static duk_ret_t nv_js_get_drel(duk_context *ctx) {
    return nv_js_doc_busca("html", ctx);
}

static void nv_js_ini(duk_context *ctx) {
    int pres;
    dom_node *n;
    /* registro de eventos */
    duk_push_object(ctx);
    duk_put_global_string(ctx, "__ev");
    duk_push_c_function(ctx, nv_js_event_ctor, 2);
    duk_put_global_string(ctx, "Event");
    /* prototipo de elemento (en el stash) */
    duk_push_heap_stash(ctx);
    duk_push_object(ctx);
    nv_js_def_acc(ctx, "textContent", nv_js_get_text, nv_js_set_text);
    nv_js_def_acc(ctx, "innerHTML", nv_js_get_inner, nv_js_set_inner);
    nv_js_def_acc(ctx, "tagName", nv_js_get_tag, 0);
    nv_js_def_acc(ctx, "id", nv_js_get_id, nv_js_set_id);
    nv_js_def_acc(ctx, "className", nv_js_get_class, nv_js_set_class);
    duk_push_c_function(ctx, nv_js_append, 1);
    duk_put_prop_string(ctx, -2, "appendChild");
    duk_push_c_function(ctx, nv_js_set_attr, 2);
    duk_put_prop_string(ctx, -2, "setAttribute");
    duk_push_c_function(ctx, nv_js_get_attr, 1);
    duk_put_prop_string(ctx, -2, "getAttribute");
    duk_push_c_function(ctx, nv_js_add_ev, 2);
    duk_put_prop_string(ctx, -2, "addEventListener");
    duk_push_c_function(ctx, nv_js_remove_ev, 2);
    duk_put_prop_string(ctx, -2, "removeEventListener");
    duk_push_c_function(ctx, nv_js_dispatch_ev, 1);
    duk_put_prop_string(ctx, -2, "dispatchEvent");
    duk_push_c_function(ctx, nv_js_elem_click, 0);
    duk_put_prop_string(ctx, -2, "click");
    duk_put_prop_string(ctx, -2, "__elemproto");
    duk_pop(ctx);
    /* console */
    duk_push_object(ctx);
    duk_push_c_function(ctx, nv_js_cons_log, DUK_VARARGS);
    duk_put_prop_string(ctx, -2, "log");
    duk_push_c_function(ctx, nv_js_cons_log, DUK_VARARGS);
    duk_put_prop_string(ctx, -2, "info");
    duk_push_c_function(ctx, nv_js_cons_log, DUK_VARARGS);
    duk_put_prop_string(ctx, -2, "warn");
    duk_push_c_function(ctx, nv_js_cons_log, DUK_VARARGS);
    duk_put_prop_string(ctx, -2, "error");
    duk_put_global_string(ctx, "console");
    /* document */
    duk_push_object(ctx);
    duk_push_c_function(ctx, nv_js_doc_write, DUK_VARARGS);
    duk_put_prop_string(ctx, -2, "write");
    duk_push_c_function(ctx, nv_js_doc_writeln, DUK_VARARGS);
    duk_put_prop_string(ctx, -2, "writeln");
    duk_push_c_function(ctx, nv_js_get_by_id, 1);
    duk_put_prop_string(ctx, -2, "getElementById");
    duk_push_c_function(ctx, nv_js_create_el, 1);
    duk_put_prop_string(ctx, -2, "createElement");
    duk_push_c_function(ctx, nv_js_get_by_tag, 1);
    duk_put_prop_string(ctx, -2, "getElementsByTagName");
    if (NV_pu.doc) {
        duk_push_pointer(ctx, (void *)NV_pu.doc);
        duk_put_prop_string(ctx, -2, "__n");
    }
    duk_push_c_function(ctx, nv_js_add_ev, 2);
    duk_put_prop_string(ctx, -2, "addEventListener");
    duk_push_c_function(ctx, nv_js_remove_ev, 2);
    duk_put_prop_string(ctx, -2, "removeEventListener");
    duk_push_c_function(ctx, nv_js_dispatch_ev, 1);
    duk_put_prop_string(ctx, -2, "dispatchEvent");
    nv_js_def_acc(ctx, "body", nv_js_get_body, 0);
    nv_js_def_acc(ctx, "head", nv_js_get_head, 0);
    nv_js_def_acc(ctx, "documentElement", nv_js_get_drel, 0);
    (void)pres; (void)n;
    duk_put_global_string(ctx, "document");
    /* navigator / location / alert / window */
    duk_push_object(ctx);
    duk_push_string(ctx, "FacilOS32-HTTP/0.1");
    duk_put_prop_string(ctx, -2, "userAgent");
    duk_put_global_string(ctx, "navigator");
    duk_push_object(ctx);
    duk_push_string(ctx, NV_base);
    duk_put_prop_string(ctx, -2, "href");
    duk_put_global_string(ctx, "location");
    duk_push_c_function(ctx, nv_js_alert, 1);
    duk_put_global_string(ctx, "alert");
    duk_push_global_object(ctx);
    duk_dup_top(ctx);
    duk_put_global_string(ctx, "window");
    /* addEventListener/dispatchEvent en el propio global (window) */
    duk_push_global_object(ctx);
    duk_push_c_function(ctx, nv_js_add_ev, 2);
    duk_put_prop_string(ctx, -2, "addEventListener");
    duk_push_c_function(ctx, nv_js_remove_ev, 2);
    duk_put_prop_string(ctx, -2, "removeEventListener");
    duk_push_c_function(ctx, nv_js_dispatch_ev, 1);
    duk_put_prop_string(ctx, -2, "dispatchEvent");
    duk_pop(ctx);
}

static duk_context *nv_js_ctx_asegura(void) {
    if (NV_js_ctx) return NV_js_ctx;
    NV_js_write_n = 0;
    if (NV_js_write) NV_js_write[0] = 0;
    NV_js_ctx = duk_create_heap(nv_js_alloc, nv_js_realloc, nv_js_freefn,
                                NULL, nv_js_fatal);
    if (NV_js_ctx) nv_js_ini(NV_js_ctx);
    return NV_js_ctx;
}

/* v2.5 parser-inserted: corre el script que acaba de cerrar (dentro
 * del callback de tokens) y vacia document.write en el punto de
 * insercion (padre actual de la pila) parseandolo ya, antes de que
 * el parser siga. Los scripts dentro de ese fragmento se ejecutan a
 * su vez (profundidad acotada). */
static void nv_js_script_parser(nv_t *e) {
    char *txt = e->script_cur;
    char src[NV_MAXURL + 1];
    char *ext = 0;
    const char *codigo = 0;
    duk_context *ctx;
    int i;
    for (i = 0; src[i] = e->script_src[i], e->script_src[i] && i < NV_MAXURL; i++)
        ;
    src[NV_MAXURL] = 0;
    /* desenganchar la captura: el flush anidado reutiliza e */
    e->script_cur = 0;
    e->script_cur_n = 0;
    e->script_cur_cap = 0;
    e->script_src[0] = 0;
    if ((!txt || !txt[0]) && !src[0]) {
        if (txt) u_free(txt);
        return;
    }
    if (NV_pu.js_prof > 8) {
        if (txt) u_free(txt);
        return;
    }
    if (src[0]) {
        nsfetch_res_t rr;
        if (!nv_resuelve(src, NV_tmpurl) && nv_es_url(NV_tmpurl) &&
            nsfetch_get_ck_dyn(NV_tmpurl, &rr, 1048576, 12000u) ==
                NSFETCH_OK &&
            rr.cuerpo) {
            /* el bufer dinamico no lleva NUL: copiar terminado */
            ext = (char *)u_malloc((unsigned)(rr.tam + 1));
            if (ext) {
                int q;
                for (q = 0; q < rr.tam; q++) ext[q] = rr.cuerpo[q];
                ext[rr.tam] = 0;
                codigo = ext;
            }
            u_free((void *)rr.cuerpo);
        }
        /* con src, el texto inline se ignora (como en HTML) */
    } else
        codigo = txt;
    ctx = nv_js_ctx_asegura();
    if (ctx && codigo && codigo[0]) {
        duk_ret_t rc;
        NV_pu.js_prof++;
        NV_js_pasos = 0;
        rc = duk_peval_string(ctx, codigo);
        if (rc != 0) {
            u_print("JSERR ");
            u_print(duk_safe_to_string(ctx, -1));
            u_print("\n");
        }
        duk_pop(ctx);
        /* document.write: fragmento en el punto de insercion */
        if (NV_js_write_n > 0) {
            char *w = NV_js_write;
            int wn = NV_js_write_n;
            dom_node *dest = nv_cima(e);
            NV_js_write = 0;
            NV_js_write_n = 0;
            NV_js_write_cap = 0;
            if (dest)
                nv_js_parse_en(dest, w, wn, 1);
            if (w) u_free(w);
        }
        NV_pu.js_prof--;
    }
    if (ext) u_free(ext);
    if (txt) u_free(txt);
}

/* Fin del parseo: DOMContentLoaded, load y onload; document.write
 * tardio va al final del body (comportamiento previo). Sin ctx (sin
 * scripts) no hay nada que hacer. */
static void nv_js_fin(void) {
    duk_context *ctx = NV_js_ctx;
    if (!ctx) {
        nv_script_libera(&NV_pu);
        return;
    }
    NV_js_ctx = 0;
    if (NV_pu.doc)
        nv_js_dispara(ctx, (dom_node *)NV_pu.doc, "DOMContentLoaded");
    nv_js_dispara(ctx, 0, "load");
    duk_get_global_string(ctx, "onload");
    if (duk_is_callable(ctx, -1)) {
        NV_js_pasos = 0;
        if (duk_pcall(ctx, 0) != 0) {
            u_print("JSERR onload ");
            u_print(duk_safe_to_string(ctx, -1));
            u_print("\n");
        }
    }
    duk_pop(ctx);
    if (NV_js_write_n > 0 && NV_pu.doc) {
        int pres = 300000;
        dom_node *body =
            nv_js_halla((dom_node *)NV_pu.doc, 0, "body", &pres);
        if (body) {
            nv_js_parse_en(body, NV_js_write, NV_js_write_n, 0);
            dom_node_unref(body);
        }
        NV_js_write_n = 0;
        if (NV_js_write) NV_js_write[0] = 0;
    }
    duk_destroy_heap(ctx);
    nv_script_libera(&NV_pu);
}

/* v2.5: cierre comun (buffered y streaming): completa el parseo,
   titulo, CSS si falta, recorrido final y limpieza. */
static int nv_doc_cierre(hubbub_parser *ps, hubbub_error r) {
    dom_document *doc = NV_pu.doc;
    if (r == HUBBUB_OK)
        r = hubbub_parser_completed(ps);
    hubbub_parser_destroy(ps);
    NV_pu.ps = 0;
    if (NV_pu.poda && NV_pu.css_lista)
        nv_poda_layout();   /* ultimo lote cerrado, si la pila quedo en la raiz */
    /* titulo */
    {
        int i = 0;
        while (NV_pu.titulo[i] && i < NV_MAXTITULO - 1) {
            NV_titulo[i] = NV_pu.titulo[i];
            i++;
        }
        NV_titulo[i] = 0;
    }
    /* CSS del <style> + <link rel=stylesheet> (si falla,
       sigue sin estilos). En poda ya se hizo al empezar el body. */
    if (!NV_pu.css_lista) {
        nv_sel_init();
        NV_nlink = 0;
        nv_css_links((dom_node *)doc, 0);
        nv_head_prep((dom_node *)doc, 0);
        nv_css_ini(NV_pu.nestilo ? NV_pu.estilo : 0,
                   NV_pu.nestilo);
        /* presupuesto de imagenes desde el inicio del layout */
        NV_img_t0 = (unsigned)u_ticks();
        NV_img_agotado = 0;
    }
    /* v2.5 JS: DOMContentLoaded/load y onload (los scripts ya
       corrieron parser-inserted durante el parseo) */
    nv_js_fin();
    /* vuelca el arbol a filas de texto */
    nv_recorre((dom_node *)doc, 0);
    /* cierra la linea en curso */
    if (NV_nfilas < NV_MAXFILAS) {
        NV_filas[NV_nfilas].len =
            NV_ntxt - NV_filas[NV_nfilas].ini;
        if (NV_filas[NV_nfilas].len == 0 &&
            NV_filas[NV_nfilas].estilo == 0)
            NV_filas[NV_nfilas].estilo = 1;
        NV_nfilas++;
    }
    /* v2.4.3-browser: y acumulada de las filas (alturas variables);
       v2.5: incluye el hueco de la ventana deslizante. */
    nv_fy_reconstruye();
    /* v2.4.3-browser: liberar libcss_node_data de cada nodo. Sin esto
       se fuga por pagina y el heap de 1.8M se agota en 2-3 paginas
       grandes (malloc NULL -> punteros basura en libdom/libcss). */
    if (NV_css_ok && NV_ntab > 0) {
        int i;
        for (i = 0; i < NV_ntab; i++) {
            if (NV_tabla[i].dato)
                css_libcss_node_data_handler(&NV_sel,
                    CSS_NODE_DELETED, 0, NV_tabla[i].nodo, 0,
                    NV_tabla[i].dato);
            NV_tabla[i].dato = 0;
            NV_tabla[i].nodo = 0;
        }
        NV_ntab = 0;
    }
    dom_node_unref(doc);
    return r == HUBBUB_OK ? 0 : -3;
}

/* v2.5: reset de layout compartido (ruta buffered y streaming). */
static void nv_reset_doc(void) {
    NV_ntxt = 0;
    NV_nfilas = 0;
    NV_y_hueco = 0;
    NV_filas_soltadas = 0;
    NV_ult_intento_filas = -1;
    NV_ult_intento_txt = -1;
    NV_nestilos = 0;
    NV_titulo[0] = 0;
    NV_meta_url[0] = 0;
    NV_meta_seg = 0;
    NV_base_fijada = 0;
    NV_ntab = 0;
    /* v2.4.3-browser: destruir el contexto/hoja de la pagina anterior
       ANTES de soltar sus cadenas internadas (si no, la destruccion
       puede tocar lwc ya liberadas). */
    nv_css_fin();
    NV_fg = -1;
    NV_bg = -1;
    NV_wrap = NV_MAXW;
    NV_pend_esp = 0;
    NV_nenl = 0;
    NV_foco_enl = -1;
    NV_nforms = 0;
    NV_ncampos = 0;
    NV_foco_campo = -1;
    NV_npila_form = 0;
    NV_ninline = 0;
    nv_ref_libera();
    NV_sub = 0;
    NV_bgexp = 0;
    NV_al = 0;
    NV_b = 0;
    NV_px = NV_PX;
    NV_fy[0] = 0;
    nv_img_libera();
    NV_css_ok = 0;
    nv_linea_nueva();
}

/* procesa un documento completo; devuelve 0 ok */
static int nv_procesa(const unsigned char *pg, int n) {
    dom_document *doc = 0;
    hubbub_parser *ps = 0;
    hubbub_parser_optparams prm;
    hubbub_error r;
    nv_reset_doc();
    if (!pg || n < 0) return -1;
    if (dom_implementation_create_document(
            DOM_IMPLEMENTATION_HTML, NULL, NULL, NULL, NULL, NULL,
            &doc) != DOM_NO_ERR || !doc)
        return -2;
    {
        int i;
        uint8_t *b = (uint8_t *)&NV_pu;
        for (i = 0; i < (int)sizeof(NV_pu); i++) b[i] = 0;
    }
    NV_pu.doc = doc;
    NV_pu.js_auto = 1;   /* v2.5: scripts parser-inserted */
    NV_js_ctx = 0;
    NV_pu.npila = 0;
    NV_pu.salta = -1;
    NV_pu.estilo[0] = 0;
    NV_pu.nestilo = 0;
    NV_pu.titulo[0] = 0;
    NV_pu.ntitulo = 0;
    nv_empuja(&NV_pu, (dom_node *)doc, T_OTRO);
    {
        const char *enc = nv_detecta_enc(pg, n);
        r = hubbub_parser_create(enc, enc != 0, &ps);
    }
    if (r != HUBBUB_OK || !ps) {
        dom_node_unref(doc);
        return -2;
    }
    NV_pu.ps = ps;
    prm.token_handler.handler = nv_tok;
    prm.token_handler.pw = &NV_pu;
    r = hubbub_parser_setopt(ps, HUBBUB_PARSER_TOKEN_HANDLER,
                             &prm);
    if (r == HUBBUB_OK) {
        prm.error_handler.handler = nv_hubbub_err;
        prm.error_handler.pw = &NV_pu;
        r = hubbub_parser_setopt(ps, HUBBUB_PARSER_ERROR_HANDLER,
                                 &prm);
    }
    /* v2.4.3-browser: poda del DOM en documentos grandes: parsear por
       trozos y, entre trozos, maquetar+liberar los hijos de la raiz
       ya cerrados. La copia es propia porque ese layout pide
       imagenes/CSS por nsfetch (reutiliza HCUERPO, donde vive pg). */
    NV_pu.poda = n > 262144;
    if (r == HUBBUB_OK && n > 0) {
        if (NV_pu.poda) {
            unsigned char *copia =
                (unsigned char *)u_malloc((unsigned)n);
            if (!copia) {
                NV_pu.poda = 0;
                r = hubbub_parser_parse_chunk(ps, pg, (size_t)n);
            } else {
                int cur = 0;
                for (cur = 0; cur < n; cur++) copia[cur] = pg[cur];
                cur = 0;
                while (cur < n) {
                    int trozo = n - cur;
                    if (trozo > 16384) trozo = 16384;
                    r = hubbub_parser_parse_chunk(ps, copia + cur,
                                                  (size_t)trozo);
                    cur += trozo;
                    if (r != HUBBUB_OK) break;
                    if (NV_pu.css_pend && !NV_pu.css_lista)
                        nv_poda_css_init();
                    if (NV_pu.podar && NV_pu.css_lista)
                        nv_poda_layout();
                }
                u_free(copia);
            }
        } else {
            r = hubbub_parser_parse_chunk(ps, pg, (size_t)n);
        }
    }
    return nv_doc_cierre(ps, r);
}

/* v2.7: si el cuerpo no parece HTML (texto plano, JSON, errores
   de API...), se envuelve en <pre> escapando &<>: sin esto el texto
   sin etiquetas no llegaba al arbol y la pagina salia vacia. */
#define NV_PLANO_MAX 65536
static unsigned char NV_plano[NV_PLANO_MAX];

static int nv_parece_html(const unsigned char *pg, int n) {
    int i = 0;
    if (n >= 3 && pg[0] == 0xEF && pg[1] == 0xBB && pg[2] == 0xBF)
        i = 3;   /* BOM UTF-8 fuera */
    while (i < n && (pg[i] == ' ' || pg[i] == '\t' ||
                     pg[i] == '\r' || pg[i] == '\n'))
        i++;
    return i < n && pg[i] == '<';
}

static int nv_procesa_auto(const unsigned char *pg, int n) {
    int i = 0, t = 0, k;
    static const char pre[] =
        "<html><head><title>texto</title></head><body><pre>";
    static const char post[] = "</pre></body></html>";
    if (n < 0 || !pg) return -1;
    if (nv_parece_html(pg, n))
        return nv_procesa(pg, n);
    while (pre[t]) {
        if (t + 1 >= (int)sizeof(NV_plano)) return -1;
        NV_plano[t] = (unsigned char)pre[t];
        t++;
    }
    for (k = 0; k < (int)sizeof(post); k++) ;
    for (i = 0; i < n; i++) {
        unsigned char c = pg[i];
        const char *ent = 0;
        if (c == '&') ent = "&amp;";
        else if (c == '<') ent = "&lt;";
        else if (c == '>') ent = "&gt;";
        if (ent) {
            int j = 0;
            while (ent[j]) {
                if (t + 1 >= (int)sizeof(NV_plano) - 24)
                    break;
                NV_plano[t++] = (unsigned char)ent[j++];
            }
            if (ent[j]) break;
        } else {
            if (t + 1 >= (int)sizeof(NV_plano) - 24) break;
            NV_plano[t++] = c;
        }
    }
    k = 0;
    while (post[k]) {
        if (t + 1 >= (int)sizeof(NV_plano)) break;
        NV_plano[t++] = (unsigned char)post[k++];
    }
    NV_plano[t] = 0;
    return nv_procesa(NV_plano, t);
}
static int nv_es_url(const char *s) {
    if (!s) return 0;
    if (s[0] == 'h' && s[1] == 't' && s[2] == 't' &&
        s[3] == 'p') {
        if (s[4] == ':' && s[5] == '/' && s[6] == '/')
            return 1;
        if (s[4] == 's' && s[5] == ':' && s[6] == '/' &&
            s[7] == '/')
            return 1;
    }
    return 0;
}

/* ---- carga: URL (nsfetch) o fichero local ---- */
static int nv_es_url(const char *s);
static void nv_linea_consola(int f) {
    int i, n;
    char b[208];
    if (f < 0 || f >= NV_nfilas) return;
    n = NV_filas[f].len;
    if (n > 200) n = 200;
    for (i = 0; i < n; i++)
        b[i] = (char)NV_txt[NV_filas[f].ini + i];
    b[n] = '\n';
    b[n + 1] = 0;
    u_print(b);
}

static void nv_num(int v) {
    char b[16];
    int i = 0, j;
    if (v == 0) {
        u_print("0");
        return;
    }
    if (v < 0) {
        u_print("-");
        v = -v;
    }
    while (v > 0 && i < 14) {
        b[i++] = (char)('0' + v % 10);
        v /= 10;
    }
    for (j = i - 1; j >= 0; j--) {
        char c[2];
        c[0] = b[j];
        c[1] = 0;
        u_print(c);
    }
}

/* v2.5: carga en streaming (red -> hubbub por trozos, sin buffer del
   cuerpo): paginas de cualquier tamano (objetivo >=10MB). Antes de
   crear el parser se acumula el preambulo (hasta 4K) para detectar
   charset igual que nv_procesa y para olisquear si es HTML (si el
   primer byte util no es '<', se aborta y nv_cargar reintenta por la
   ruta buffered, que envuelve texto plano en <pre>). La poda del DOM
   se activa al superar 256K (mismo umbral que la ruta buffered) y el
   layout entre trozos pide CSS/imagenes anidando fetches (nsfetch
   guarda/restaura el contexto TLS exterior en https). Devuelve como
   nv_cargar, o NV_FBK si toca la ruta buffered (texto plano o
   Content-Type no-HTML). */
#define NV_FBK (-1000)
#define NV_PRE_MAX 4096
#define NV_PODA_UMBRAL 262144
typedef struct {
    hubbub_parser *ps;
    hubbub_error r;
    int iniciado;    /* parser creado */
    int plain;       /* no parece HTML: abortar a buffered */
    int perr;        /* 1 parseo, 2 sin documento/parser */
    int npre;        /* bytes en el preambulo */
    int total;       /* bytes de cuerpo recibidos */
} nv_stream_t;
static unsigned char NV_pre[NV_PRE_MAX];

static int nv_stream_ini(nv_stream_t *e) {
    dom_document *doc = 0;
    hubbub_parser_optparams prm;
    hubbub_error r;
    nv_reset_doc();
    if (dom_implementation_create_document(
            DOM_IMPLEMENTATION_HTML, NULL, NULL, NULL, NULL, NULL,
            &doc) != DOM_NO_ERR || !doc) {
        e->perr = 2;
        return 1;
    }
    {
        int i;
        uint8_t *b = (uint8_t *)&NV_pu;
        for (i = 0; i < (int)sizeof(NV_pu); i++) b[i] = 0;
    }
    NV_pu.doc = doc;
    NV_pu.js_auto = 1;   /* v2.5: scripts parser-inserted */
    NV_js_ctx = 0;
    NV_pu.poda = 1;   /* desde el inicio: el handler fija raiz/css_pend
                         al ver <html>/<body>; el layout podado entre
                         trozos solo se activa al superar 256K (como
                         en la ruta buffered). */
    NV_pu.npila = 0;
    NV_pu.salta = -1;
    NV_pu.estilo[0] = 0;
    NV_pu.nestilo = 0;
    NV_pu.titulo[0] = 0;
    NV_pu.ntitulo = 0;
    nv_empuja(&NV_pu, (dom_node *)doc, T_OTRO);
    {
        const char *enc = nv_detecta_enc(NV_pre, e->npre);
        r = hubbub_parser_create(enc, enc != 0, &e->ps);
    }
    if (r != HUBBUB_OK || !e->ps) {
        dom_node_unref(doc);
        NV_pu.doc = 0;
        e->ps = 0;
        e->perr = 2;
        return 1;
    }
    NV_pu.ps = e->ps;
    e->iniciado = 1;
    prm.token_handler.handler = nv_tok;
    prm.token_handler.pw = &NV_pu;
    r = hubbub_parser_setopt(e->ps, HUBBUB_PARSER_TOKEN_HANDLER,
                             &prm);
    if (r == HUBBUB_OK) {
        prm.error_handler.handler = nv_hubbub_err;
        prm.error_handler.pw = &NV_pu;
        r = hubbub_parser_setopt(e->ps, HUBBUB_PARSER_ERROR_HANDLER,
                                 &prm);
    }
    e->r = r;
    if (r == HUBBUB_OK && e->npre > 0)
        e->r = hubbub_parser_parse_chunk(e->ps, NV_pre,
                                         (size_t)e->npre);
    if (e->r != HUBBUB_OK)
        e->perr = 1;
    return e->r != HUBBUB_OK;
}

static int nv_rx_stream(const unsigned char *d, int n, void *pw) {
    nv_stream_t *e = (nv_stream_t *)pw;
    int off = 0;
    if (!e || n < 0 || (!d && n > 0)) return 1;
    e->total += n;
    while (off < n) {
        if (!e->iniciado) {
            int esp = NV_PRE_MAX - e->npre;
            int tom = n - off, i, sig = -1;
            if (tom > esp) tom = esp;
            for (i = 0; i < tom; i++) NV_pre[e->npre + i] = d[off + i];
            e->npre += tom;
            off += tom;
            i = 0;
            if (e->npre >= 3 && NV_pre[0] == 0xEF &&
                NV_pre[1] == 0xBB && NV_pre[2] == 0xBF)
                i = 3;   /* BOM UTF-8 fuera */
            while (i < e->npre && (NV_pre[i] == ' ' ||
                   NV_pre[i] == '\t' || NV_pre[i] == '\r' ||
                   NV_pre[i] == '\n'))
                i++;
            if (i < e->npre) sig = NV_pre[i];
            if (sig >= 0 && sig != '<') {
                e->plain = 1;
                return 1;
            }
            if (e->npre >= NV_PRE_MAX && nv_stream_ini(e))
                return 1;
            continue;
        }
        e->r = hubbub_parser_parse_chunk(e->ps, d + off,
                                         (size_t)(n - off));
        off = n;
        if (e->r != HUBBUB_OK) {
            e->perr = 1;
            return 1;
        }
        if (e->total > NV_PODA_UMBRAL) {
            if (NV_pu.css_pend && !NV_pu.css_lista)
                nv_poda_css_init();
            if (NV_pu.podar && NV_pu.css_lista)
                nv_poda_layout();
        }
    }
    return 0;
}

static void nv_base_de(const char *u) {
    int i = 0;
    while (u[i] && u[i] != '#' && i < NV_MAXURL) {
        NV_base[i] = u[i];
        i++;
    }
    NV_base[i] = 0;
}

static int nv_cargar_stream(const char *f) {
    nv_stream_t e;
    char final[NV_MAXURL + 1];
    int cod = 0, det = 0, erc, rc, i;
    uint8_t *b = (uint8_t *)&e;
    for (i = 0; i < (int)sizeof(e); i++) b[i] = 0;
    e.r = HUBBUB_OK;
    final[0] = 0;
    /* base provisional (la pedida) para las relativas del layout
       entre trozos; al acabar se corrige con la final. */
    nv_base_de(f);
    erc = nsfetch_get_stream(f, nv_rx_stream, &e, &cod, &det,
                             final, (int)sizeof(final));
    NV_ult_det = det;
    if (e.plain || erc == NSFETCH_E_TIPO)
        return NV_FBK;
    if (erc == NSFETCH_E_HTTP) {
        NV_ult_cod = cod;
        NV_ult_tam = e.total;
        return -20;
    }
    if (erc != NSFETCH_OK && !e.iniciado && !e.perr) {
        NV_ult_cod = cod;
        NV_ult_tam = e.total;
        return -10 - erc;
    }
    if (e.perr == 2) {
        NV_ult_cod = cod;
        NV_ult_tam = e.total;
        return -2;
    }
    if (!e.iniciado && nv_stream_ini(&e)) {
        NV_ult_cod = cod;
        NV_ult_tam = e.total;
        return -2;
    }
    if (final[0])
        nv_base_de(final);
    NV_ult_cod = cod ? cod : 200;
    NV_ult_tam = e.total;
    rc = nv_doc_cierre(e.ps, e.r);
    nv_css_fin();
    return rc;
}

/* carga fuente y procesa; deja filas listas. rc: 0 ok */
static int nv_cargar(const char *f) {
    const unsigned char *pg = 0;
    int n = 0, rc;
    if (!f || !f[0]) return -1;
    if (!u_strcmp(f, NV_BIENV_URL)) {
        int i = 0;
        while (NV_BIENV_HTML[i]) i++;
        NV_ult_cod = 200;
        NV_ult_tam = i;
        pg = (const unsigned char *)NV_BIENV_HTML;
        n = i;
        rc = nv_procesa_auto(pg, n);
        nv_css_fin();
        return rc;
    }
    if (nv_es_url(f)) {
        nsfetch_res_t r;
        int e, src;
        /* v2.5: primero en streaming (sin tope de 512K); si no es
           HTML (texto plano / Content-Type ajeno) cae a buffered. */
        src = nv_cargar_stream(f);
        if (src != NV_FBK) return src;
        e = nsfetch_get_ck(f, &r);
        NV_ult_det = r.detalle;
        if (e != NSFETCH_OK) return -10 - e;
        NV_ult_cod = r.codigo;
        NV_ult_tam = r.tam;
        if (r.codigo < 200 || r.codigo > 299) return -20;
        pg = (const unsigned char *)r.cuerpo;
        n = r.tam;
        /* base para resolver relativas (tambien en -p, que no
           pasa por nv_navegar) */
        {
            int i = 0;
            while (f[i] && f[i] != '#' && i < NV_MAXURL) {
                NV_base[i] = f[i];
                i++;
            }
            NV_base[i] = 0;
        }
        rc = nv_procesa_auto(pg, n);
        nv_css_fin();
        return rc;
    }
    /* fichero local: reusa NV_txt como bufer de entrada (64K) */
    {
        UFILE *fp = u_fopen(f, "r");
        int tam, leido;
        if (!fp) return -30;
        tam = u_fsize(fp);
        if (tam < 0) {
            u_fclose(fp);
            return -30;
        }
        if (tam > NV_MAXTEXTO) {
            u_fclose(fp);
            return -31;
        }
        leido = u_fread(NV_txt, tam, fp);
        u_fclose(fp);
        if (leido != tam) return -32;
        NV_ult_cod = 0;
        NV_ult_tam = tam;
        rc = nv_procesa_auto(NV_txt, tam);
        nv_css_fin();
        return rc;
    }
}

/* ---- autotests -p (consola, sin ventana) ---- */
static int NV_pruebas = 0, NV_fallos = 0;

static void nv_ok(int cond, const char *nom) {
    NV_pruebas++;
    if (cond) {
        u_print("ok - ");
        u_print(nom);
        u_print("\n");
    } else {
        NV_fallos++;
        u_print("FALLO - ");
        u_print(nom);
        u_print("\n");
    }
}

static int nv_contiene(const char *aguja) {
    int m = 0, i;
    while (aguja[m]) m++;
    if (!m || m > NV_ntxt) return 0;
    for (i = 0; i + m <= NV_ntxt; i++) {
        if (!u_memcmp((const char *)NV_txt + i, aguja, m))
            return 1;
    }
    return 0;
}

static int nv_pagina(const char *url) {
    int rc = nv_cargar(url);
    if (rc) return rc;
    return 0;
}

/* navegar e historial viven abajo (tras el layout); avance para -p */
static void nv_navegar(const char *f, int empuja);
static void nv_hist_ir(int d);
static int NV_tiene;

/* Hito 6: la barra es buscador si no parece URL.
   Sin esquema y sin puntos ni barras: consulta al motor.
   v2.5: old-search responde GET simple con resultados reales
   y sin reto JS (Marginalia principal exige JS; DDG Lite pone
   captcha segun IP). */
#define NV_BUSCA_BASE "https://old-search.marginalia.nu/search?query="

static int nv_es_busqueda(const char *s) {
    int i = 0;
    while (s[i] == ' ') i++;
    if (!s[i]) return 0;
    while (s[i]) {
        if (s[i] == ':') return 0;
        if (s[i] == '/' || s[i] == '.') return 0;
        if (s[i] == ' ') return 1;
        i++;
    }
    return 1;
}

static void nv_busca_url(const char *q, char *sal) {
    int t = 0, i = 0;
    static const char *hex = "0123456789ABCDEF";
    while (NV_BUSCA_BASE[t]) {
        sal[t] = NV_BUSCA_BASE[t];
        t++;
    }
    while (q[i] == ' ') i++;
    while (q[i] && t < NV_MAXURL - 4) {
        unsigned char c = (unsigned char)q[i];
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' ||
            c == '.' || c == '~') {
            sal[t++] = (char)c;
            i++;
        } else if (c == ' ') {
            sal[t++] = '+';
            i++;
        } else {
            if (t + 3 >= NV_MAXURL) break;
            sal[t++] = '%';
            sal[t++] = hex[(c >> 4) & 15];
            sal[t++] = hex[c & 15];
            i++;
        }
    }
    while (t > 0 && sal[t - 1] == '+') t--;
    sal[t] = 0;
}

/* entrada de la barra / arranque: URL, dominio o busqueda */
static void nv_ir(const char *texto);

/* -p [url]: sin url = bateria contra stubs; con url = resumen */
static void nv_envia_form(int fi, int ci_boton);
static void nv_pide_post(const char *url, const char *qs, int empuja);
static void nv_campo_radio(int ci);
static void nv_campo_repone(int fi);

static int nv_modo_p(const char *resto) {
    while (*resto == ' ') resto++;
    if (*resto == 0) {
        /* bateria: necesita http_stub en 18080 (ftest lo arranca) */
        u_print("netsurf: bateria Hito 6...\n");
        nv_ok(nv_pagina("http://10.0.2.2:18080/pagina") == 0,
              "pagina-carga");
        nv_ok(!u_strcmp(NV_titulo, "Inicio Facil"),
              "pagina-titulo");
        nv_ok(NV_nfilas >= 4, "pagina-filas");
        nv_ok(nv_contiene("FacilBrowser"), "pagina-texto");
        nv_ok(nv_contiene("Segunda"), "pagina-entidad");
        nv_ok(nv_pagina("http://10.0.2.2:18080/css") == 0,
              "css-carga");
        nv_ok(!u_strcmp(NV_titulo, "CSS"), "css-titulo");
        nv_ok(NV_nestilos >= 2, "css-estilos");
        nv_ok(nv_contiene("Verde por clase"), "css-texto");
        /* v2.5: hoja externa <link rel=stylesheet> */
        nv_ok(nv_pagina("http://10.0.2.2:18080/con-css") == 0,
              "csslink-carga");
        nv_ok(!u_strcmp(NV_titulo, "ConCSS"), "csslink-titulo");
        nv_ok(NV_nestilos >= 2, "csslink-estilos");
        nv_ok(nv_contiene("Verde externo"), "csslink-texto");
        /* v2.4.3-browser: display:none oculta el subarbol */
        nv_ok(nv_pagina("http://10.0.2.2:18080/oculto") == 0,
              "oculto-carga");
        nv_ok(nv_contiene("VisibleUno") && nv_contiene("VisibleDos"),
              "oculto-visibles");
        nv_ok(!nv_contiene("SecretoOculto"), "oculto-inline");
        nv_ok(!nv_contiene("SecretoClase"), "oculto-clase");
        nv_ok(!nv_contiene("SecretoAnidado"), "oculto-anidado");
        /* v2.4.3-browser: charset tras 512 B (tildes UTF-8) */
        nv_ok(nv_pagina("http://10.0.2.2:18080/acentos") == 0,
              "acentos-carga");
        nv_ok(nv_contiene("Men\xc3\xba") &&
              nv_contiene("\xc3\xb1" "and" "\xc3\xba"),
              "acentos-utf8");
        /* v2.5: pagina con fotos reales (JPEG 1600x1067 (~570KB
           codificado) + PNG 700x280 + JPEG progresivo): carga y el
           texto tras las fotos se ve. Que la foto grande decodifique
           y se reduzca (y los topes) se verifica en t_fb
           (idec-jpg-reduce, idec-png-grande): en la bateria el heap
           de ~1.9MB se fragmenta y las fotos grandes pueden caer a
           alt con gracia, sin que la carga falle nunca. El churn de
           conexiones lo cubre t_churn (reintentos de apertura). */
        nv_ok(nv_pagina("http://10.0.2.2:18080/img-real") == 0,
              "imgreal-carga");
        nv_ok(nv_contiene("TrasFotoReal"), "imgreal-texto");
        /* v2.5 JS (Duktape): inline (textContent + document.write +
           aritmetica FPU), externo (src) e innerHTML con fragmento. */
        nv_ok(nv_pagina("http://10.0.2.2:18080/script1") == 0,
              "js-carga");
        nv_ok(nv_contiene("JSOK1"), "js-dom");
        nv_ok(nv_contiene("EscritoJS"), "js-write");
        nv_ok(nv_contiene("0.30000000000000004"), "js-fpu");
        nv_ok(nv_pagina("http://10.0.2.2:18080/script2") == 0,
              "js2-carga");
        nv_ok(nv_contiene("ExtJS"), "js-ext");
        nv_ok(nv_contiene("InnerOK"), "js-inner");
        /* v2.5: parser-inserted (DOM parcial, write en sitio, script
           anidado ejecutado) y eventos basicos */
        nv_ok(nv_pagina("http://10.0.2.2:18080/script3") == 0,
              "js3-carga");
        nv_ok(nv_contiene("EscritoEnSitio"), "js3-write-sitio");
        nv_ok(nv_contiene("Nested:Pre=true/Post=false"),
              "js3-parser-inserted");
        nv_ok(nv_contiene("new"), "js3-despues");
        nv_ok(nv_pagina("http://10.0.2.2:18080/ev1") == 0, "ev-carga");
        nv_ok(nv_contiene("[DCL:DOMContentLoaded]"), "ev-dcl");
        nv_ok(nv_contiene("[click:b][click:b]"), "ev-click");
        nv_ok(nv_contiene("[load][onload]"), "ev-load");
        /* v2.5: pagina >512K por streaming (entera, sin truncar) */
        nv_ok(nv_pagina("http://10.0.2.2:18080/enorme") == 0,
              "enorme-carga");
        nv_ok(nv_contiene("PrincipioEnorme"), "enorme-texto");
        /* v2.5: ~10MB en streaming: carga y llega el cuerpo entero */
        nv_ok(nv_pagina("http://10.0.2.2:18080/diezmega") == 0,
              "diez-carga");
        nv_ok(nv_contiene("PrincipioDiez"), "diez-texto");
        nv_ok(NV_ult_tam >= 10000000, "diez-tam");
        /* v2.5: ventana deslizante: la altura total conservada
           (hueco + filas vivas) refleja el documento entero, no solo
           el tope de 4096 filas. */
        nv_ok(NV_fy[NV_nfilas] > 1000000, "diez-ventana-altura");
        /* v2.8: galletas (/galleta fija dos, /eco-cookie las devuelve) */
        nv_navegar("http://10.0.2.2:18080/galleta", 1);
        nv_ok(NV_tiene, "galleta-carga");
        nv_navegar("http://10.0.2.2:18080/eco-cookie", 1);
        nv_ok(NV_tiene && nv_contiene("sesion=abc123"),
              "galleta-sesion");
        nv_ok(nv_contiene("tema=oscuro"), "galleta-tema");
        /* Hito 4: enlaces (misma pagina que el stub /enlaces) */
        nv_navegar("http://10.0.2.2:18080/enlaces", 1);
        nv_ok(NV_tiene, "enl-carga");
        nv_ok(NV_nenl >= 5, "enl-num");
        nv_ok(!u_strcmp(NV_enl[0].url,
                        "http://10.0.2.2:18080/pagina"), "enl-abs");
        nv_ok(!u_strcmp(NV_enl[1].url,
                        "http://10.0.2.2:18080/pagina"), "enl-raiz");
        nv_ok(!u_strcmp(NV_enl[2].url,
                        "http://10.0.2.2:18080/pagina"), "enl-rel");
        nv_ok(!u_strcmp(NV_enl[5].url, "https://example.com/"),
              "enl-https");
        /* Hito 4: historial atras/adelante */
        nv_navegar("http://10.0.2.2:18080/css", 1);
        nv_ok(NV_tiene, "hist-carga");
        nv_hist_ir(-1);
        nv_ok(!u_strcmp(NV_titulo, "Enlaces"), "hist-atras");
        nv_hist_ir(1);
        nv_ok(!u_strcmp(NV_titulo, "CSS"), "hist-adelante");
        /* v2.7: formularios POST (/form-post -> /eco-post) */
        nv_navegar("http://10.0.2.2:18080/form-post", 1);
        nv_ok(NV_tiene, "form-carga");
        nv_ok(NV_ncampos == 1, "form-ncampos");
        nv_ok(!u_strcmp(NV_campos[0].nombre, "q"), "form-nombre");
        nv_ok(NV_campos[0].tipo == 0, "form-tipo");
        nv_ok(NV_nforms == 1 && NV_forms[0].metodo == 1,
              "form-post");
        nv_ok(!u_strcmp(NV_forms[0].accion,
                        "http://10.0.2.2:18080/eco-post"),
              "form-accion");
        {
            int i = 0;
            const char *t = "hola mundo";
            while (t[i] && i < NV_CAMPO_TAM) {
                NV_campos[0].valor[i] = t[i];
                i++;
            }
            NV_campos[0].valor[i] = 0;
            NV_campos[0].pos = i;
        }
        nv_envia_form(0, -1);
        nv_ok(NV_tiene && nv_contiene("q=hola+mundo"),
              "form-post-eco");
        /* v2.7: formularios GET (/form-get -> /eco-get) */
        nv_navegar("http://10.0.2.2:18080/form-get", 1);
        nv_ok(NV_tiene, "formg-carga");
        nv_ok(NV_ncampos == 3, "formg-ncampos");
        nv_ok(NV_campos[1].tipo == 4 && NV_campos[1].marca,
              "formg-caja");
        nv_ok(NV_campos[2].tipo == 3, "formg-enviar");
        {
            int i = 0;
            const char *t = "hola mundo";
            while (t[i] && i < NV_CAMPO_TAM) {
                NV_campos[0].valor[i] = t[i];
                i++;
            }
            NV_campos[0].valor[i] = 0;
            NV_campos[0].pos = i;
        }
        nv_envia_form(0, 2);
        nv_ok(NV_tiene && nv_contiene("q=hola+mundo") &&
              nv_contiene("ok=si"), "formg-eco");
        nv_navegar("http://10.0.2.2:18080/form-get", 1);
        {
            int i = 0;
            const char *t = "hola mundo";
            while (t[i] && i < NV_CAMPO_TAM) {
                NV_campos[0].valor[i] = t[i];
                i++;
            }
            NV_campos[0].valor[i] = 0;
            NV_campos[0].pos = i;
        }
        NV_campos[1].marca = 0;
        nv_envia_form(0, 2);
        nv_ok(NV_tiene && nv_contiene("q=hola+mundo") &&
              !nv_contiene("ok="), "formg-sin-caja");
        /* v2.7-fase2: area + lista + radios + reset (/form2) */
        nv_navegar("http://10.0.2.2:18080/form2", 1);
        nv_ok(NV_tiene, "form2-carga");
        nv_ok(NV_ncampos == 6, "form2-ncampos");
        nv_ok(NV_campos[0].tipo == 5, "form2-area");
        nv_ok(NV_campos[0].alto == 3 &&
              !u_strcmp(NV_campos[0].valor, "hola"),
              "form2-area-valor");
        nv_ok(NV_campos[1].tipo == 6 &&
              NV_campos[1].nopc == 3, "form2-lista");
        nv_ok(NV_campos[1].pos == 1, "form2-lista-sel");
        nv_ok(NV_campos[2].tipo == 7 &&
              !NV_campos[2].marca, "form2-radio-a");
        nv_ok(NV_campos[3].tipo == 7 && NV_campos[3].marca,
              "form2-radio-b");
        nv_ok(NV_campos[4].tipo == 8, "form2-reset");
        nv_ok(NV_campos[5].tipo == 3, "form2-enviar");
        {
            int i = 0;
            const char *t = "a\nb";
            while (t[i] && i < NV_CAMPO_TAM) {
                NV_campos[0].valor[i] = t[i];
                i++;
            }
            NV_campos[0].valor[i] = 0;
            NV_campos[0].pos = i;
        }
        NV_campos[1].pos = 2;
        nv_campo_radio(2);
        nv_envia_form(0, 5);
        nv_ok(NV_tiene && nv_contiene("txt=a%0D%0Ab") &&
              nv_contiene("col=azul") &&
              nv_contiene("r=a"), "form2-eco");
        nv_navegar("http://10.0.2.2:18080/form2", 1);
        {
            int i = 0;
            const char *t = "cambiado";
            while (t[i] && i < NV_CAMPO_TAM) {
                NV_campos[0].valor[i] = t[i];
                i++;
            }
            NV_campos[0].valor[i] = 0;
        }
        NV_campos[1].pos = 0;
        nv_campo_repone(0);
        nv_ok(!u_strcmp(NV_campos[0].valor, "hola") &&
              NV_campos[1].pos == 1 &&
              !NV_campos[2].marca && NV_campos[3].marca,
              "form2-reset");
        /* v2.9-flex: fila compartida por red (pagina /flex) */
        nv_ok(nv_pagina("http://10.0.2.2:18080/flex") == 0,
              "flex-carga");
        {
            int f, k, fa = -1, fb = -1;
            for (f = 0; f < NV_nfilas; f++) {
                int m = NV_filas[f].len;
                for (k = 0; k + 3 <= m; k++) {
                    if (!u_memcmp((const char *)NV_txt +
                                  NV_filas[f].ini + k, "Uno", 3))
                        fa = f;
                    if (!u_memcmp((const char *)NV_txt +
                                  NV_filas[f].ini + k, "Dos", 3))
                        fb = f;
                }
            }
            nv_ok(fa >= 0 && fa == fb, "flex-fila-red");
        }
        /* v2.9-grid: cuadricula por red (pagina /grid) */
        nv_ok(nv_pagina("http://10.0.2.2:18080/grid") == 0,
              "grid-carga");
        {
            int f, k, fa = -1, fb = -1;
            for (f = 0; f < NV_nfilas; f++) {
                int m = NV_filas[f].len;
                for (k = 0; k + 5 <= m; k++) {
                    if (!u_memcmp((const char *)NV_txt +
                                  NV_filas[f].ini + k, "Cuatro", 5))
                        fa = f;
                    if (!u_memcmp((const char *)NV_txt +
                                  NV_filas[f].ini + k, "Bloque", 6))
                        fb = f;
                }
            }
            nv_ok(fa >= 0 && fb >= 0 && fa != fb, "grid-fila-red");
        }
        /* v2.9-paso2: cajas en linea por red (pagina /cajas) */
        nv_ok(nv_pagina("http://10.0.2.2:18080/cajas") == 0,
              "cajas-carga");
        {
            int f, k, fa = -1, fb = -1;
            for (f = 0; f < NV_nfilas; f++) {
                int m = NV_filas[f].len;
                for (k = 0; k + 5 <= m; k++) {
                    if (!u_memcmp((const char *)NV_txt +
                                  NV_filas[f].ini + k, "[ A ]", 5))
                        fa = f;
                    if (!u_memcmp((const char *)NV_txt +
                                  NV_filas[f].ini + k, "[ B ]", 5))
                        fb = f;
                }
            }
            nv_ok(fa >= 0 && fa == fb, "cajas-fila-red");
        }
        /* Hito 5: imagenes BMP + GIF (pagina /img-bmp) */
        nv_navegar("http://10.0.2.2:18080/img-bmp", 1);
        nv_ok(NV_tiene, "img-carga");
        nv_ok(NV_nimg >= 2, "img-num");
        nv_ok(NV_nimg >= 1 && NV_img[0].w == 48 &&
              NV_img[0].h == 32, "img-bmp");
        nv_ok(NV_nimg >= 2 && NV_img[1].w == 48 &&
              NV_img[1].h == 32, "img-gif");
        nv_ok(NV_nimg >= 2 && NV_img[0].px != 0 &&
              NV_img[1].px != 0, "img-px");
        /* Hito 5: style= en linea (pagina /css) */
        nv_navegar("http://10.0.2.2:18080/css", 1);
        nv_ok(NV_ninline >= 1, "inl-num");
        {
            int f, k, ok = 0;
            for (f = 0; f < NV_nfilas; f++) {
                int m = NV_filas[f].len;
                for (k = 0; k + 8 <= m; k++) {
                    if (!u_memcmp((const char *)NV_txt +
                                  NV_filas[f].ini + k,
                                  "Amarillo", 8)) {
                        if (NV_filas[f].fg == 0xFFFF00)
                            ok = 1;
                    }
                }
            }
            nv_ok(ok, "inl-color");
        }
        /* Hito 6: fidelidad NetSurf (hoja UA) sobre /enlaces */
        nv_navegar("http://10.0.2.2:18080/enlaces", 1);
        {
            int f, k, azul = 0, sub = 0;
            for (f = 0; f < NV_nfilas; f++) {
                int m = NV_filas[f].len;
                for (k = 0; k + 8 <= m; k++) {
                    if (!u_memcmp((const char *)NV_txt +
                                  NV_filas[f].ini + k,
                                  "absoluto", 8)) {
                        if (NV_filas[f].fg == 0x0000EE)
                            azul = 1;
                        if (NV_filas[f].sub)
                            sub = 1;
                    }
                }
            }
            nv_ok(azul, "ua-azul");
            nv_ok(sub, "ua-sub");
        }
        /* Hito 6: fondo a ancho completo + negrita en /css */
        nv_navegar("http://10.0.2.2:18080/css", 1);
        {
            int f, k, lleno = 0, neg = 0;
            for (f = 0; f < NV_nfilas; f++) {
                int m = NV_filas[f].len;
                for (k = 0; k + 7 <= m; k++) {
                    if (k + 8 <= m &&
                        !u_memcmp((const char *)NV_txt +
                                   NV_filas[f].ini + k,
                                   "Cabecera", 8)) {
                        if (NV_filas[f].full)
                            lleno = 1;
                    }
                    if (!u_memcmp((const char *)NV_txt +
                                  NV_filas[f].ini + k,
                                  "Negrita", 7)) {
                        if (NV_filas[f].bd)
                            neg = 1;
                    }
                }
            }
            nv_ok(lleno, "ua-lleno");
            nv_ok(neg, "ua-neg");
        }
        /* Hito 6: buscador de la barra (puro, sin red) */
        {
            char u[NV_MAXURL + 1];
            nv_busca_url("hola mundo", u);
            nv_ok(!u_strcmp(u, "https://old-search.marginalia.nu"
                               "/search?query=hola+mundo"),
                  "busca-url");
            nv_ok(nv_es_busqueda("hola mundo") &&
                  !nv_es_busqueda("http://x/y") &&
                  !nv_es_busqueda("example.com"),
                  "busca-det");
        }
        /* Hito 6: clase sobre div (regresion del aliasing) */
        {
            static const char m1[] =
                "<html><head><style>.x{color:red}</style>"
                "</head><body><div class=\"x\">T</div></body></html>";
            int k, ok = 0;
            nv_procesa((const unsigned char *)m1,
                       (int)sizeof(m1) - 1);
            nv_css_fin();
            for (k = 0; k < NV_nfilas; k++)
                if (NV_filas[k].fg == 0xFF0000) ok = 1;
            nv_ok(ok, "ua-clsdiv");
        }
        /* v2.9-flex: items en la misma fila por reparto medido */
        {
            static const char m1[] =
                "<html><head><style>.f{display:flex}</style>"
                "</head><body><div class=\"f\"><div>AAA</div>"
                "<div>BBB</div></div></body></html>";
            int f, k, fa = -1, fb = -1, oa = -1, ob = -1;
            nv_procesa((const unsigned char *)m1,
                       (int)sizeof(m1) - 1);
            nv_css_fin();
            for (f = 0; f < NV_nfilas; f++) {
                for (k = 0; k + 3 <= NV_filas[f].len; k++) {
                    if (!u_memcmp((const char *)NV_txt +
                                  NV_filas[f].ini + k, "AAA", 3)) {
                        fa = f;
                        oa = k;
                    }
                    if (!u_memcmp((const char *)NV_txt +
                                  NV_filas[f].ini + k, "BBB", 3)) {
                        fb = f;
                        ob = k;
                    }
                }
            }
            nv_ok(fa >= 0 && fa == fb, "flex-fila");
            nv_ok(oa >= 0 && ob > oa, "flex-orden");
        }
        /* control: sin flex los bloques van en filas distintas */
        {
            static const char m1[] =
                "<html><head></head><body><div><div>AAA</div>"
                "<div>BBB</div></div></body></html>";
            int f, k, fa = -1, fb = -1;
            nv_procesa((const unsigned char *)m1,
                       (int)sizeof(m1) - 1);
            nv_css_fin();
            for (f = 0; f < NV_nfilas; f++) {
                for (k = 0; k + 3 <= NV_filas[f].len; k++) {
                    if (!u_memcmp((const char *)NV_txt +
                                  NV_filas[f].ini + k, "AAA", 3))
                        fa = f;
                    if (!u_memcmp((const char *)NV_txt +
                                  NV_filas[f].ini + k, "BBB", 3))
                        fb = f;
                }
            }
            nv_ok(fa >= 0 && fb >= 0 && fa != fb, "flex-bloque");
        }
        /* v2.9-flex: el item que no cabe abre otra fila */
        {
            static const char m1[] =
                "<html><head><style>.f{display:flex}</style>"
                "</head><body><div class=\"f\"><div>"
                "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
                "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
                "</div><div>B</div></div></body></html>";
            nv_procesa((const unsigned char *)m1,
                       (int)sizeof(m1) - 1);
            nv_css_fin();
            nv_ok(NV_nfilas >= 3, "flex-salto");
        }
        /* v2.9-grid: items estrechos comparten fila alineada */
        {
            static const char m1[] =
                "<html><head><style>.g{display:grid}</style>"
                "</head><body><div class=\"g\"><div>Uno</div>"
                "<div>Dos</div></div></body></html>";
            int f, k, fa = -1, fb = -1;
            nv_procesa((const unsigned char *)m1,
                       (int)sizeof(m1) - 1);
            nv_css_fin();
            for (f = 0; f < NV_nfilas; f++) {
                for (k = 0; k + 3 <= NV_filas[f].len; k++) {
                    if (!u_memcmp((const char *)NV_txt +
                                  NV_filas[f].ini + k, "Uno", 3))
                        fa = f;
                    if (!u_memcmp((const char *)NV_txt +
                                  NV_filas[f].ini + k, "Dos", 3))
                        fb = f;
                }
            }
            nv_ok(fa >= 0 && fa == fb, "grid-fila");
        }
        /* v2.9-grid: la columna la marca el mas ancho (el flex
           empaquetaria; la cuadricula apila). 38 As: flex los
           junta, grid los separa. */
        {
            static const char m1[] =
                "<html><head><style>.g{display:grid}</style>"
                "</head><body><div class=\"g\"><div>"
                "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
                "</div><div>B</div></div></body></html>";
            static const char m2[] =
                "<html><head><style>.g{display:flex}</style>"
                "</head><body><div class=\"g\"><div>"
                "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
                "</div><div>B</div></div></body></html>";
            int f, k, fa = -1, fb = -1, fc = -1, fd = -1;
            nv_procesa((const unsigned char *)m1,
                       (int)sizeof(m1) - 1);
            nv_css_fin();
            for (f = 0; f < NV_nfilas; f++) {
                for (k = 0; k + 1 <= NV_filas[f].len; k++) {
                    if (NV_txt[NV_filas[f].ini + k] == 'B')
                        fb = f;
                }
                for (k = 0; k + 5 <= NV_filas[f].len; k++) {
                    if (!u_memcmp((const char *)NV_txt +
                                  NV_filas[f].ini + k,
                                  "AAAAA", 5))
                        fa = f;
                }
            }
            nv_procesa((const unsigned char *)m2,
                       (int)sizeof(m2) - 1);
            nv_css_fin();
            for (f = 0; f < NV_nfilas; f++) {
                for (k = 0; k + 1 <= NV_filas[f].len; k++) {
                    if (NV_txt[NV_filas[f].ini + k] == 'B')
                        fd = f;
                }
                for (k = 0; k + 5 <= NV_filas[f].len; k++) {
                    if (!u_memcmp((const char *)NV_txt +
                                  NV_filas[f].ini + k,
                                  "AAAAA", 5))
                        fc = f;
                }
            }
            nv_ok(fa >= 0 && fb >= 0 && fa != fb, "grid-columna");
            nv_ok(fc >= 0 && fc == fd, "flex-ancho");
        }
        /* v2.9-paso2: cajas en linea comparten fila */
        {
            static const char m1[] =
                "<html><head><style>.f{display:flex}</style>"
                "</head><body><div class=\"f\">"
                "<input type=\"submit\" value=\"A\">"
                "<input type=\"submit\" value=\"B\"></div>"
                "</body></html>";
            int f, k, fa = -1, fb = -1;
            nv_procesa((const unsigned char *)m1,
                       (int)sizeof(m1) - 1);
            nv_css_fin();
            for (f = 0; f < NV_nfilas; f++) {
                for (k = 0; k + 5 <= NV_filas[f].len; k++) {
                    if (!u_memcmp((const char *)NV_txt +
                                  NV_filas[f].ini + k, "[ A ]", 5))
                        fa = f;
                    if (!u_memcmp((const char *)NV_txt +
                                  NV_filas[f].ini + k, "[ B ]", 5))
                        fb = f;
                }
            }
            nv_ok(fa >= 0 && fa == fb, "flex-cajas");
        }
        /* v2.9-paso2: column-gap:0px pega los items */
        {
            static const char m1[] =
                "<html><head><style>.g{display:grid;"
                "column-gap:0px}</style></head><body>"
                "<div class=\"g\"><div>Uno</div>"
                "<div>Dos</div></div></body></html>";
            int f, k, ok = 0;
            nv_procesa((const unsigned char *)m1,
                       (int)sizeof(m1) - 1);
            nv_css_fin();
            for (f = 0; f < NV_nfilas; f++) {
                for (k = 0; k + 6 <= NV_filas[f].len; k++) {
                    if (!u_memcmp((const char *)NV_txt +
                                  NV_filas[f].ini + k,
                                  "UnoDos", 6))
                        ok = 1;
                }
            }
            nv_ok(ok, "gap-cero");
        }
        /* v2.9-paso2: display en linea tambien reparte */
        {
            static const char m1[] =
                "<html><head></head><body>"
                "<div style=\"display:flex\"><div>AAA</div>"
                "<div>BBB</div></div></body></html>";
            int f, k, fa = -1, fb = -1;
            nv_procesa((const unsigned char *)m1,
                       (int)sizeof(m1) - 1);
            nv_css_fin();
            for (f = 0; f < NV_nfilas; f++) {
                for (k = 0; k + 3 <= NV_filas[f].len; k++) {
                    if (!u_memcmp((const char *)NV_txt +
                                  NV_filas[f].ini + k, "AAA", 3))
                        fa = f;
                    if (!u_memcmp((const char *)NV_txt +
                                  NV_filas[f].ini + k, "BBB", 3))
                        fb = f;
                }
            }
            nv_ok(fa >= 0 && fa == fb, "flex-inline");
        }
        /* v2.4.3-browser: redireccion sin JS (meta refresh) */
        nv_navegar("http://10.0.2.2:18080/refresco", 1);
        nv_ok(NV_tiene && !u_strcmp(NV_titulo, "Inicio Facil"),
              "meta-refresh");
        /* v2.4.3-browser: reto anti-bot (enlace sst) seguido solo */
        nv_navegar("http://10.0.2.2:18080/reto", 1);
        nv_ok(NV_tiene && nv_contiene("FacilBrowser"), "reto-sst");
        /* v2.4.3-browser: <base href> para relativas */
        {
            static const char m1[] =
                "<html><head><base href=\"http://10.0.2.2:18080/\">"
                "</head><body><a href=\"pagina\">x</a></body></html>";
            const char *b0 = "http://10.0.2.2:18080/otro/";
            int z = 0;
            while (b0[z]) {
                NV_base[z] = b0[z];
                z++;
            }
            NV_base[z] = 0;
            nv_procesa((const unsigned char *)m1,
                       (int)sizeof(m1) - 1);
            nv_css_fin();
            nv_ok(NV_nenl == 1 &&
                  !u_strcmp(NV_enl[0].url,
                            "http://10.0.2.2:18080/pagina"),
                  "base-href");
        }
        /* v2.4.3-browser: relativas en https conservan esquema y
           puerto (antes daban http://host:443 -> 400) */
        {
            char u[NV_MAXURL + 1];
            const char *b1 = "https://a.example/dir/pagina";
            const char *b2 = "https://a.example:8443/d/p";
            int z = 0;
            while (b1[z]) { NV_base[z] = b1[z]; z++; }
            NV_base[z] = 0;
            nv_ok(!nv_resuelve("otra", u) &&
                  !u_strcmp(u, "https://a.example/dir/otra"),
                  "url-rel-https");
            nv_ok(!nv_resuelve("/raiz", u) &&
                  !u_strcmp(u, "https://a.example/raiz"),
                  "url-raiz-https");
            nv_ok(!nv_resuelve("https://b.example/x", u) &&
                  !u_strcmp(u, "https://b.example/x"),
                  "url-abs-https");
            z = 0;
            while (b2[z]) { NV_base[z] = b2[z]; z++; }
            NV_base[z] = 0;
            nv_ok(!nv_resuelve("x", u) &&
                  !u_strcmp(u, "https://a.example:8443/d/x"),
                  "url-puerto-https");
        }
        u_print("netsurf: ");
        nv_num(NV_pruebas);
        u_print(" pruebas ");
        nv_num(NV_fallos);
        u_print(" fallos\n");
        return NV_fallos ? 1 : 0;
    }
    /* resumen de una URL o fichero */
    {
        int rc = nv_cargar(resto);
        int f;
        if (rc) {
            u_print("netsurf: no se pudo cargar (");
            nv_num(rc);
            u_print(")\n");
            return 1;
        }
        u_print("titulo: ");
        u_print(NV_titulo[0] ? NV_titulo : "(sin titulo)");
        u_print("\nfilas: ");
        nv_num(NV_nfilas);
        u_print(" estilos: ");
        nv_num(NV_nestilos);
        u_print("\n");
        for (f = 0; f < NV_nfilas; f++)
            nv_linea_consola(f);
        return 0;
    }
}

/* ---- visor grafico ---- */
#define NV_BAR_H 44
#define NV_EST_H 24

static ug_win_t NV_v;
static char NV_bar[NV_MAXURL + 1];
static char NV_url[NV_MAXURL + 1];
static char NV_estado[160];
static int NV_desplaza, NV_vis, NV_bpos;
static int NV_tiene, NV_foco_barra, NV_b_antes;
/* Buscador integrado de la bienvenida: casilla central. */
static char NV_qbuf[128];
static int NV_qpos, NV_qfoco;
/* 1 si la pagina visible es la bienvenida interna. */
static int nv_bienv(void) {
    return NV_tiene && !u_strcmp(NV_url, NV_BIENV_URL);
}
/* Geometria del panel de busqueda (compartida dibujo/clic). */
static void nv_qgeom(int w, int *fx, int *fy, int *fw, int *bx) {
    int fww = w - 220;
    if (fww < 200) fww = 200;
    if (fww > 420) fww = 420;
    *fx = (w - fww - 76) / 2;
    if (*fx < 8) *fx = 8;
    *fy = NV_BAR_H + 30;
    *fw = fww;
    *bx = *fx + fww + 8;
}
/* 1 = URL inicial pendiente: se carga en el primer DRAW (con la
   geometria ya conocida y un repintado explicito, porque el primer
   pintado a veces no se compone). */
static int NV_ini = 0;

static void nv_pon_estado(const char *s) {
    int i = 0;
    while (s[i] && i < 158) {
        NV_estado[i] = s[i];
        i++;
    }
    NV_estado[i] = 0;
}
/* Navegacion en dos fases (v2.6): el fetch bloquea segundos y sin
   avisar la ventana parece congelada. Se guarda la peticion, se pinta
   "cargando..." y la descarga corre en el siguiente DRAW. */
static char NV_pend[NV_MAXURL + 1];
static int NV_pend_empuja = 0, NV_hay_pend = 0, NV_pend_fase = 0;
/* 1 en el bucle grafico (main); 0 en -p: sin bucle de eventos el
   pendiente nunca se ejecutaria, asi que nv_pide navega en el acto. */
static int NV_gui = 0;
/* POST diferido: cuerpo y marca (van con el pendiente). */
static char NV_post_cuerpo[2048];
static int NV_pend_post = 0, NV_post_n = 0;
static int nv_envia_post(const char *url, const char *qs);

static void nv_pide(const char *f, int empuja) {
    int i = 0;
    if (!f || !f[0]) return;
    if (!NV_gui) {
        /* -p: sin bucle, en el acto (mismo efecto que antes). */
        nv_navegar(f, empuja);
        return;
    }
    while (f[i] && i < NV_MAXURL) {
        NV_pend[i] = f[i];
        i++;
    }
    NV_pend[i] = 0;
    NV_pend_empuja = empuja ? 1 : 0;
    NV_hay_pend = 1;
    NV_pend_fase = 0;   /* fase 0: pintar "cargando..."; fase 1: descargar */
    NV_pend_post = 0;
    nv_pon_estado("cargando...");
    ug_tick(&NV_v, 1);
}

/* Codifica application/x-www-form-urlencoded (espacio -> +,
   salto de linea -> %0D%0A como manda el formulario). */
static void nv_urlcod(const char *s, char *d, int max) {
    int i = 0, j = 0;
    static const char hx[] = "0123456789ABCDEF";
    while (s[i] && j + 1 < max) {
        unsigned char c = (unsigned char)s[i++];
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' ||
            c == '.' || c == '~') {
            d[j++] = (char)c;
        } else if (c == ' ') {
            d[j++] = '+';
        } else if (c == '\n') {
            if (j + 6 >= max) break;
            d[j++] = '%';
            d[j++] = '0';
            d[j++] = 'D';
            d[j++] = '%';
            d[j++] = '0';
            d[j++] = 'A';
        } else if (c == '\r') {
            if (j + 3 >= max) break;
            d[j++] = '%';
            d[j++] = '0';
            d[j++] = 'D';
        } else if (j + 3 < max) {
            d[j++] = '%';
            d[j++] = hx[(c >> 4) & 15];
            d[j++] = hx[c & 15];
        } else {
            break;
        }
    }
    d[j] = 0;
}

/* Junta los campos del formulario y lo envia (GET = navega a la URL
   con consulta; POST = cuerpo). ci_boton = boton que lo activo
   (manda su par solo si tiene nombre). */
static void nv_envia_form(int fi, int ci_boton) {
    char qs[2048], nb[128], vb[256];
    int p = 0, i, k;
    if (fi < 0 || fi >= NV_nforms) return;
    for (i = 0; i < NV_ncampos; i++) {
        nv_campo_t *c = &NV_campos[i];
        if (c->form != fi || !c->nombre[0]) continue;
        if (c->tipo == 8 || c->tipo == 9) continue;   /* nunca viajan */
        if ((c->tipo == 4 || c->tipo == 7) && !c->marca) continue;
        if (c->tipo == 3 && i != ci_boton) continue;
        if (p > 0 && p < 2046) qs[p++] = '&';
        nv_urlcod(c->nombre, nb, (int)sizeof(nb));
        k = 0;
        while (nb[k] && p < 2046) qs[p++] = nb[k++];
        if (p < 2046) qs[p++] = '=';
        if (c->tipo == 6 && c->pos >= 0 && c->pos < c->nopc)
            nv_urlcod(c->ops[c->pos], vb, (int)sizeof(vb));
        else
            nv_urlcod((c->tipo == 4 || c->tipo == 7) ?
                      (c->valor[0] ? c->valor : "on") : c->valor,
                      vb, (int)sizeof(vb));
        k = 0;
        while (vb[k] && p < 2046) qs[p++] = vb[k++];
    }
    qs[p] = 0;
    if (NV_forms[fi].metodo == 0) {
        char url[NV_MAXURL + 1];
        int u = 0, hay_q = 0;
        while (NV_forms[fi].accion[u] && u < NV_MAXURL) {
            if (NV_forms[fi].accion[u] == '?') hay_q = 1;
            url[u] = NV_forms[fi].accion[u];
            u++;
        }
        if (u < NV_MAXURL) url[u++] = hay_q ? (char)'&' : (char)'?';
        k = 0;
        while (qs[k] && u < NV_MAXURL) {
            url[u++] = qs[k++];
        }
        url[u] = 0;
        nv_pide(url, 1);
    } else {
        nv_pide_post(NV_forms[fi].accion, qs, 1);
    }
}

/* POST diferido: mismo mecanismo que nv_pide pero con cuerpo. */
static void nv_pide_post(const char *url, const char *qs, int empuja) {
    int i = 0, n = 0;
    if (!url || !url[0]) return;
    if (!NV_gui) {
        /* -p: sin bucle, en el acto. */
        {
            char tmp[NV_MAXURL + 1];
            int k = 0;
            while (url[k] && k < NV_MAXURL) {
                tmp[k] = url[k];
                k++;
            }
            tmp[k] = 0;
            nv_envia_post(tmp, qs ? qs : "");
        }
        (void)empuja;
        return;
    }
    while (url[i] && i < NV_MAXURL) {
        NV_pend[i] = url[i];
        i++;
    }
    NV_pend[i] = 0;
    while (qs && qs[n] && n < 2047) {
        NV_post_cuerpo[n] = qs[n];
        n++;
    }
    NV_post_cuerpo[n] = 0;
    NV_post_n = n;
    NV_pend_empuja = empuja ? 1 : 0;
    NV_hay_pend = 1;
    NV_pend_fase = 0;
    NV_pend_post = 1;
    nv_pon_estado("cargando...");
    ug_tick(&NV_v, 1);
}

/* Hito 4: historial con scroll por entrada */
static void nv_hist_empuja(const char *f) {
    int i;
    if (!f || !f[0]) return;
    if (NV_nhist > 0 && NV_ihist >= 0 && NV_ihist < NV_nhist &&
        !u_strcmp(NV_hist[NV_ihist], f))
        return;
    if (NV_ihist + 1 < NV_nhist)
        NV_nhist = NV_ihist + 1;    /* recorta el futuro */
    if (NV_nhist >= NV_MAXHIST) {
        for (i = 1; i < NV_MAXHIST; i++) {
            int k = 0;
            while (NV_hist[i][k]) {
                NV_hist[i - 1][k] = NV_hist[i][k];
                k++;
            }
            NV_hist[i - 1][k] = 0;
            NV_hscroll[i - 1] = NV_hscroll[i];
        }
        NV_nhist = NV_MAXHIST - 1;
    }
    {
        int k = 0;
        while (f[k] && k < NV_MAXURL) {
            NV_hist[NV_nhist][k] = f[k];
            k++;
        }
        NV_hist[NV_nhist][k] = 0;
    }
    NV_hscroll[NV_nhist] = 0;
    NV_ihist = NV_nhist;
    NV_nhist++;
}

/* entrada de la barra / arranque: URL, dominio o busqueda */
static void nv_ir(const char *texto) {
    const char *s = texto;
    while (*s == ' ') s++;
    if (!*s) return;
    if (!u_strcmp(s, NV_BIENV_URL)) {
        nv_pide(s, 1);
        return;
    }
    if (nv_es_url(s)) {
        nv_pide(s, 1);
        return;
    }
    if (nv_es_busqueda(s)) {
        nv_busca_url(s, NV_tmpurl);
        nv_pide(NV_tmpurl, 1);
        return;
    }
    {
        int i = 0, j = 0;
        static char con_esquema[NV_MAXURL + 1];
        const char *pre = "http://";
        while (pre[i]) {
            con_esquema[i] = pre[i];
            i++;
        }
        while (s[j] && i < NV_MAXURL) {
            con_esquema[i++] = s[j++];
        }
        con_esquema[i] = 0;
        nv_pide(con_esquema, 1);
    }
}

static void nv_hist_ir(int d);
static void nv_registra(const char *f, int rc, int empuja, int ms);

/* v2.4.3-browser: el reto anti-bot de Marginalia ("Wait For A
   Moment") trae un enlace /search?...&sst=... que da paso; se sigue
   solo (la pagina lo haria con JavaScript). */
static const char *nv_enlace_sst(void) {
    int i, j;
    for (i = 0; i < NV_nenl; i++) {
        const char *u = NV_enl[i].url;
        for (j = 0; u[j]; j++) {
            if (u[j] == 's' && u[j + 1] == 's' &&
                u[j + 2] == 't' && u[j + 3] == '=')
                return u;
        }
    }
    return 0;
}

static void nv_navegar(const char *f, int empuja) {
    int rc, t0, saltos = 0;
    /* Hito 4: f puede aliasar NV_enl[i].url, que nv_cargar
       reconstruye; se copia a slot estable antes de cargar. */
    static char dest[NV_MAXURL + 1];
    {
        int i = 0;
        if (!f || !f[0]) return;
        while (f[i] && i < NV_MAXURL) {
            dest[i] = f[i];
            i++;
        }
        dest[i] = 0;
    }
    f = dest;
    /* base para resolver relativas (solo http/https) */
    if (nv_es_url(f)) {
        int i = 0;
        while (f[i] && f[i] != '#' && i < NV_MAXURL) {
            NV_base[i] = f[i];
            i++;
        }
        NV_base[i] = 0;
    } else {
        NV_base[0] = 0;
    }
    NV_ult_cod = 0;
    NV_ult_tam = 0;
    NV_ult_det = 0;
    t0 = u_ticks();
    rc = nv_cargar(f);
    /* Redireccion sin JS: <meta refresh> <=5 s o reto sst de
       Marginalia. Maximo 2 saltos para no encadenar bucles. */
    while (rc == 0 && saltos < 2) {
        const char *sig = 0;
        int es_meta = 0;
        if (NV_meta_url[0] && NV_meta_seg <= 5) {
            sig = NV_meta_url;
            es_meta = 1;
        } else if (nv_contiene("barraged by queries") ||
                   nv_contiene("Wait For A Moment")) {
            sig = nv_enlace_sst();
        }
        if (!sig || !sig[0]) break;
        {
            int i = 0;
            while (sig[i] && i < NV_MAXURL) {
                dest[i] = sig[i];
                i++;
            }
            dest[i] = 0;
        }
        /* consumido DESPUES de copiar (sig aliasa NV_meta_url) */
        if (es_meta) NV_meta_url[0] = 0;
        else u_dormir(1100);   /* el reto pide esperar 1 s */
        saltos++;
        rc = nv_cargar(dest);
    }
    {
        int ms = (u_ticks() - t0) * 10;
        if (ms < 0) ms = 0;
        nv_registra(f, rc, empuja, ms);
    }
}

/* Cola comun tras cargar (GET de nv_cargar o POST de nv_envia_post):
   NV_ult_* ya puestos por quien cargo; NV_qfoco, estado, historial
   y tick van aqui para no duplicarlos. */
static void nv_registra(const char *f, int rc, int empuja, int ms) {
    {
        int p = 0, q;
        /* La bienvenida deja el foco en su casilla de busqueda. */
        NV_qfoco = !u_strcmp(f, NV_BIENV_URL);
        if (NV_qfoco) {
            /* casilla limpia al volver al inicio (sin texto rancio) */
            NV_qpos = 0;
            NV_qbuf[0] = 0;
            NV_foco_barra = 0;   /* el foco va a la casilla */
        }
        /* NV_red: "200 110B 30ms" | "fich 1234B 5ms" | "ERR ..." */
        if (rc == 0 && NV_ult_cod != 0) {
            u_itoa(NV_ult_cod, NV_red);
            while (NV_red[p]) p++;
            NV_red[p++] = ' ';
            u_itoa(NV_ult_tam, NV_red + p);
            while (NV_red[p]) p++;
            NV_red[p++] = 'B';
            NV_red[p++] = ' ';
            u_itoa(ms, NV_red + p);
            while (NV_red[p]) p++;
            NV_red[p++] = 'm';
            NV_red[p++] = 's';
            NV_red[p] = 0;
        } else if (rc == 0) {
            q = 0;
            {
                const char *t = "fich ";
                while (t[q]) {
                    NV_red[q] = t[q];
                    q++;
                }
            }
            p = q;
            u_itoa(NV_ult_tam, NV_red + p);
            while (NV_red[p]) p++;
            NV_red[p++] = 'B';
            NV_red[p++] = ' ';
            u_itoa(ms, NV_red + p);
            while (NV_red[p]) p++;
            NV_red[p++] = 'm';
            NV_red[p++] = 's';
            NV_red[p] = 0;
        } else if (rc == -20) {
            const char *t = "ERR ";
            int k = 0;
            while (t[k] && k < 60) {
                NV_red[k] = t[k];
                k++;
            }
            if (NV_ult_cod) {
                char nb[12];
                int z = 0;
                u_itoa(NV_ult_cod, nb);
                while (nb[z] && k < 60) NV_red[k++] = nb[z++];
            } else {
                NV_red[k++] = 'H';
                NV_red[k++] = 'T';
                NV_red[k++] = 'T';
                NV_red[k++] = 'P';
            }
            NV_red[k] = 0;
        } else {
            const char *t = "ERR red";
            int k = 0;
            int e = -10 - rc;
            if (e == NSFETCH_E_DNS) t = "ERR DNS";
            else if (e == NSFETCH_E_URL) t = "ERR URL";
            else if (e == NSFETCH_E_REDIR) t = "ERR redir";
            else if (e == NSFETCH_E_CUERPO) t = "ERR tam";
            while (t[k] && k < 60) {
                NV_red[k] = t[k];
                k++;
            }
            /* v2.4.3-browser: codigo de detalle (BearSSL/red) tras
               "ERR red": con el se distingue timeout (1), error TLS
               (p. ej. 49/54) o error de parseo HTTP. */
            if (e == NSFETCH_E_RED && NV_ult_det != 0 && k < 55) {
                char nb[12];
                int z = 0;
                NV_red[k++] = ' ';
                u_itoa(NV_ult_det < 0 ? -NV_ult_det : NV_ult_det, nb);
                while (nb[z] && k < 60) NV_red[k++] = nb[z++];
            }
            NV_red[k] = 0;
        }
    }
    if (rc == 0) {
        int i = 0;
        NV_tiene = 1;
        NV_foco_enl = -1;
        NV_foco_campo = -1;
        while (f[i] && i < NV_MAXURL) {
            NV_url[i] = f[i];
            NV_bar[i] = f[i];
            i++;
        }
        NV_url[i] = 0;
        NV_bar[i] = 0;
        NV_bpos = i;
        NV_desplaza = 0;
        if (NV_titulo[0])
            nv_pon_estado(NV_titulo);
        else
            nv_pon_estado("sin titulo");
        if (empuja)
            nv_hist_empuja(f);
    } else {
        NV_tiene = 0;
        NV_foco_enl = -1;
        NV_foco_campo = -1;
        if (rc <= -10 && rc >= -19) {
            int e = -10 - rc;
            if (e == NSFETCH_E_DNS)
                nv_pon_estado("no se resuelve el nombre (DNS)");
            else if (e == NSFETCH_E_URL)
                nv_pon_estado("direccion no valida");
            else if (e == NSFETCH_E_REDIR)
                nv_pon_estado("demasiadas redirecciones");
            else if (e == NSFETCH_E_CUERPO)
                nv_pon_estado("pagina demasiado grande");
            else
                nv_pon_estado("no se pudo conectar (red/TLS)");
        } else if (rc == -20) {
            if (NV_ult_cod == 404)
                nv_pon_estado("pagina no encontrada (404)");
            else
                nv_pon_estado("el servidor devolvio un error");
        } else {
            nv_pon_estado("no se pudo cargar");
        }
    }
    /* Hito 6: el contenido solo se compone en DRAW del servidor;
       el dibujo explicito no pega. Se pide un DRAW con TICK. */
    ug_tick(&NV_v, 1);
}

/* Respuesta POST: usa HCUERPO via nsfetch_post_ck (mismo tope que
   GET); sin bufer propio. */

/* Envia un formulario por POST y registra la respuesta como pagina.
   Devuelve como nv_cargar (0 ok, -20 no-2xx, resto error). */
static int nv_envia_post(const char *url, const char *qs) {
    nsfetch_res_t r;
    int n = 0, rc, t0, i;
    static const char ct[] =
        "Content-Type: application/x-www-form-urlencoded\r\n";
    while (qs[n] && n < 60000) n++;
    /* base para resolver relativas de la respuesta */
    i = 0;
    while (url[i] && url[i] != '#' && i < NV_MAXURL) {
        NV_base[i] = url[i];
        i++;
    }
    NV_base[i] = 0;
    NV_ult_cod = 0;
    NV_ult_tam = 0;
    NV_ult_det = 0;
    t0 = u_ticks();
    rc = nsfetch_post_ck(url, (const unsigned char *)qs, n, ct, &r);
    NV_ult_det = r.detalle;
    if (rc != 0) return -10 - (rc < 0 ? -rc : rc);
    if (r.codigo < 200 || r.codigo > 299) return -20;
    NV_ult_cod = r.codigo;
    NV_ult_tam = r.tam;
    rc = nv_procesa_auto((const unsigned char *)r.cuerpo, r.tam);
    nv_css_fin();
    {
        int ms = (u_ticks() - t0) * 10;
        if (ms < 0) ms = 0;
        nv_registra(url, rc, 1, ms);
    }
    return rc;
}

static void nv_hist_ir(int d) {
    int j = NV_ihist + d;
    if (j < 0 || j >= NV_nhist) return;
    NV_hscroll[NV_ihist] = NV_desplaza;
    NV_ihist = j;
    nv_pide(NV_hist[j], 0);
    NV_desplaza = NV_hscroll[j];
    if (NV_desplaza < 0) NV_desplaza = 0;
}

/* v2.7-fase2: linea y columna visuales de pos en un valor con \n */
static void nv_linea_col(const char *v, int pos, int *ln, int *cl) {
    int i = 0, l = 0, c = 0;
    while (i < pos && v[i]) {
        if (v[i] == '\n') {
            l++;
            c = 0;
        } else {
            c++;
        }
        i++;
    }
    *ln = l;
    *cl = c;
}

/* Offset del inicio de la linea ln (0 = primera) */
static int nv_linea_ini(const char *v, int ln) {
    int i = 0, l = 0;
    while (v[i] && l < ln) {
        if (v[i] == '\n') l++;
        i++;
    }
    return i;
}

/* Offset del fin de la linea que empieza en ini (el \n o el NUL) */
static int nv_linea_fin(const char *v, int ini) {
    int i = ini;
    while (v[i] && v[i] != '\n') i++;
    return i;
}

/* v2.4.3-browser: fila de contenido en la coordenada ly del cliente. */
static int nv_fila_y(int ly) {
    int base = NV_BAR_H + (nv_bienv() ? 92 : 0);
    int rel = ly - base, f;
    if (rel < 0) return -1;
    for (f = NV_desplaza; f < NV_nfilas; f++) {
        int y0 = NV_fy[f] - NV_fy[NV_desplaza];
        int a = NV_filas[f].alto;
        if (rel >= y0 && rel < y0 + a) return f;
        if (y0 > rel) break;
    }
    return -1;
}

/* Origen en pantalla de la caja del campo en la fila f
   (0 ok, -1 no visible). Misma geometria que el pintado de filas
   (alineacion incluida). */
static int nv_campo_xy(int ci, int f, int *xo, int *yo) {
    int rel, y, x, q, cw, margen;
    if (ci < 0 || ci >= NV_ncampos) return -1;
    if (NV_campos[ci].tipo == 2) return -1;
    if (f < NV_campos[ci].fila ||
        f >= NV_campos[ci].fila + NV_campos[ci].alto)
        return -1;
    if (f < 0 || f >= NV_nfilas) return -1;
    margen = nv_bienv() ? 92 : 0;
    rel = f - NV_desplaza;
    if (rel < 0) return -1;
    y = NV_BAR_H + margen + NV_fy[f] - NV_fy[NV_desplaza];
    if (y >= NV_v.h - NV_EST_H) return -1;
    cw = NV_v.w - 14;
    if (cw < 80) cw = 80;
    x = 4;
    q = NV_filas[f].len;
    if (q > 159) q = 159;
    /* v2.8: la caja arranca donde mide la columna (no col*8) */
    {
        int qv = nv_ajusta(f, cw - 8);
        int wq = nv_ancho_hasta(f, qv);
        if (NV_filas[f].al == 1 || NV_filas[f].al == 2) {
            int disp = (cw - 8) - wq;
            if (disp > 0)
                x += NV_filas[f].al == 1 ? disp / 2 : disp;
        }
    }
    *xo = x + nv_ancho_hasta(f, NV_campos[ci].col);
    *yo = y;
    return 0;
}

/* Pinta la caja del campo (rel = fila dentro del campo).
   Ventana de valor con desplazamiento + cursor si tiene el foco. */
static void nv_campo_caja(int ci, int bx, int by, int rel) {
    int enf = NV_tiene && ci == NV_foco_campo;
    int tp = NV_campos[ci].tipo;
    int bw = NV_campos[ci].ancho * UG_FW;
    int fg = enf ? C_BLANCO : NS_TINTA;
    ug_relleno(&NV_v, bx, by, bw, NV_FH,
               enf ? T_SELECCION : NS_BLANCO);
    if (tp == 4) {
        ug_texto(&NV_v, bx, by,
                 NV_campos[ci].marca ? "[X]" : "[ ]", fg);
    } else if (tp == 7) {
        ug_texto(&NV_v, bx, by,
                 NV_campos[ci].marca ? "(o)" : "( )", fg);
    } else if (tp == 3 || tp == 8 || tp == 9) {
        const char *et = NV_campos[ci].valor[0] ?
            NV_campos[ci].valor :
            (tp == 8 ? "Restablecer" :
             (tp == 9 ? "Boton" : "Enviar"));
        char b[64];
        int j = 0, k = 0;
        b[j++] = '[';
        b[j++] = ' ';
        while (et[k] && j < 60) b[j++] = et[k++];
        b[j++] = ' ';
        b[j++] = ']';
        b[j] = 0;
        ug_texto(&NV_v, bx, by, b, fg);
    } else if (tp == 6) {
        const char *et = "?";
        char b[36];
        int j = 0, k, n = 0;
        if (NV_campos[ci].pos >= 0 &&
            NV_campos[ci].pos < NV_campos[ci].nopc)
            et = NV_campos[ci].ops[NV_campos[ci].pos];
        while (et[n] && n < 24) n++;
        if (n > NV_campos[ci].ancho - 5)
            n = NV_campos[ci].ancho - 5;
        b[j++] = '[';
        b[j++] = ' ';
        for (k = 0; k < n; k++) b[j++] = et[k];
        while (j < NV_campos[ci].ancho - 2) b[j++] = ' ';
        b[j++] = 'v';
        b[j++] = ']';
        b[j] = 0;
        ug_texto(&NV_v, bx, by, b, fg);
    } else if (tp == 5) {
        /* area: rebanada visible de lineas del valor */
        int vw = NV_campos[ci].ancho - 2;
        int ln0 = 0, cur = 0, cl = 0, k, ini, fin, nc;
        char b[44];
        int j = 0;
        nv_linea_col(NV_campos[ci].valor, NV_campos[ci].pos,
                     &cur, &cl);
        ln0 = cur - NV_campos[ci].alto + 1;
        if (ln0 < 0) ln0 = 0;
        ini = nv_linea_ini(NV_campos[ci].valor, ln0 + rel);
        fin = nv_linea_fin(NV_campos[ci].valor, ini);
        nc = fin - ini;
        if (nc > vw) nc = vw;
        b[j++] = '[';
        for (k = 0; k < vw; k++)
            b[j++] = k < nc ? NV_campos[ci].valor[ini + k] : ' ';
        b[j++] = ']';
        b[j] = 0;
        ug_texto(&NV_v, bx, by, b, fg);
        if (enf && cur == ln0 + rel) {
            int cx = bx + (1 + cl) * UG_FW;
            if (cx > bx + bw - 8) cx = bx + bw - 8;
            ug_relleno(&NV_v, cx, by + 2, 7, 12, C_BLANCO);
        }
    } else {
        int vw = NV_campos[ci].ancho - 2;
        char b[NV_CAMPO_ANCHO + 3];
        int j = 0, k, ini = 0, n = 0;
        while (NV_campos[ci].valor[n]) n++;
        if (n > vw) {
            ini = NV_campos[ci].pos - vw + 1;
            if (ini < 0) ini = 0;
            if (ini > n - vw) ini = n - vw;
        }
        b[j++] = '[';
        for (k = 0; k < vw; k++) {
            char c = NV_campos[ci].valor[ini + k];
            if (!c) break;
            b[j++] = (tp == 1) ? (char)'*' : c;
        }
        while (k < vw) {
            b[j++] = ' ';
            k++;
        }
        b[j++] = ']';
        b[j] = 0;
        ug_texto(&NV_v, bx, by, b, fg);
        if (enf) {
            int cx = bx + (1 + NV_campos[ci].pos - ini) * UG_FW;
            ug_relleno(&NV_v, cx, by + 2, 7, 12, C_BLANCO);
        }
    }
}

static void nv_dibuja(void) {
    int w = NV_v.w, h = NV_v.h, i;
    int cw, ch;
    ug_comienza(&NV_v);
    ug_limpia(&NV_v, NS_BLANCO);
    /* Barra superior clara con borde inferior */
    ug_relleno(&NV_v, 0, 0, w, NV_BAR_H, NS_BLANCO);
    ug_linea(&NV_v, 0, NV_BAR_H - 1, w - 1, NV_BAR_H - 1,
             NS_BORDE);
    ug_boton(&NV_v, 8, 8, 36, 28, "<",
             (NV_nhist > 0 && NV_ihist > 0) ? UG_BOTON_NORMAL :
             UG_BOTON_OFF);
    ug_boton(&NV_v, 48, 8, 36, 28, ">",
             (NV_ihist < NV_nhist - 1) ? UG_BOTON_NORMAL :
             UG_BOTON_OFF);
    ug_boton(&NV_v, 88, 8, 36, 28, "R", UG_BOTON_NORMAL);
    ug_boton(&NV_v, 128, 8, 36, 28, "X", UG_BOTON_NORMAL);
    ug_boton(&NV_v, 168, 8, 36, 28, "H", UG_BOTON_NORMAL);
    ug_campo(&NV_v, 212, 12, w - 212 - 68, NV_bar,
             NV_foco_barra ? NV_bpos : 0, NV_foco_barra);
    /* Ir con acento de marca */
    ug_relleno(&NV_v, w - 60, 8, 44, 28, T_ACENTO);
    ug_texto(&NV_v, w - 60 + 14, 8 + 6, "Ir", C_BLANCO);
    cw = w - 14;
    if (cw < 80) cw = 80;
    ch = h - NV_BAR_H - NV_EST_H;
    if (ch < 8) ch = 8;
    {
        /* En la bienvenida el panel de busqueda ocupa la parte
           superior; el contenido baja. */
        int margen = nv_bienv() ? 92 : 0;
        int vh;
        ch -= margen;
        if (ch < 8) ch = 8;
        vh = ch;
        /* v2.4.3-browser: filas de altura variable (tamano CSS). */
        NV_vis = 0;
        {
            int f2, yy = 0, maxd = NV_nfilas;
            while (maxd > 0) {
                int a = NV_filas[maxd - 1].alto;
                if (yy + a > vh) break;
                maxd--;
                yy += a;
            }
            if (maxd > NV_nfilas - 1) maxd = NV_nfilas - 1;
            if (maxd < 0) maxd = 0;
            if (NV_desplaza > maxd) NV_desplaza = maxd;
            if (NV_desplaza < 0) NV_desplaza = 0;
            yy = 0;
            for (f2 = NV_desplaza; f2 < NV_nfilas; f2++) {
                if (yy + NV_filas[f2].alto > vh) break;
                yy += NV_filas[f2].alto;
                NV_vis++;
            }
            if (NV_vis < 1) NV_vis = 1;
        }
        if (margen) {
            int fx, fy, fw, bx, qx;
            char *hint = "Escribe una palabra y pulsa Intro";
            nv_qgeom(w, &fx, &fy, &fw, &bx);
            ug_relleno(&NV_v, 0, NV_BAR_H, w, margen, NS_PANEL);
            ug_linea(&NV_v, 0, NV_BAR_H + margen - 1, w - 1,
                     NV_BAR_H + margen - 1, NS_BORDE);
            ug_texto(&NV_v, fx, fy - 16, "Buscador",
                     NS_TITULO);
            ug_relleno(&NV_v, fx, fy, fw, 20, NS_BLANCO);
            ug_rect(&NV_v, fx, fy, fw, 20,
                    NV_qfoco ? NS_TITULO : NS_BORDE);
            if (NV_qbuf[0]) {
                int nq = 0;
                static char vq[120];
                while (NV_qbuf[nq] && nq < 119) {
                    vq[nq] = NV_qbuf[nq];
                    nq++;
                }
                vq[nq] = 0;
                ug_texto(&NV_v, fx + 4, fy + 2, vq, NS_TINTA);
                if (NV_qfoco)
                    ug_relleno(&NV_v, fx + 4 + nq * UG_FW,
                               fy + 3, 7, 14, NS_TINTA);
            } else {
                int nq = 0;
                while (hint[nq]) nq++;
                if (nq * UG_FW < fw - 8)
                    ug_texto(&NV_v, fx + 4, fy + 2, hint,
                             NS_GRIS);
                if (NV_qfoco)
                    ug_relleno(&NV_v, fx + 4, fy + 3, 7, 14,
                               NS_TINTA);
            }
            ug_relleno(&NV_v, bx, fy, 68, 20, T_ACENTO);
            ug_texto(&NV_v, bx + 10, fy + 2, "Buscar", C_BLANCO);
        }
    }
    if (!NV_tiene) {
        ug_texto(&NV_v, 24, NV_BAR_H + 40, "netsurf",
                 NS_TITULO);
        ug_texto(&NV_v, 24, NV_BAR_H + 64,
                 NV_estado[0] ? NV_estado :
                 "Escribe una direccion y pulsa Intro.",
                 NS_TINTA);
        if (NV_red[0])
            ug_texto(&NV_v, 24, NV_BAR_H + 88, NV_red, NS_GRIS);
        ug_texto(&NV_v, 24, NV_BAR_H + 88 + (NV_red[0] ? 24 : 0),
                 "Ej: http://info.cern.ch/ (sin TLS) o una busqueda.",
                 NS_GRIS);
        ug_texto(&NV_v, 24, NV_BAR_H + 112 + (NV_red[0] ? 24 : 0),
                 "Intro=ir  R=recargar  H=inicio  Retroceso=barra",
                 NS_GRIS);
        ug_texto(&NV_v, 24, NV_BAR_H + 136 + (NV_red[0] ? 24 : 0),
                 "Tab=enlace/campo  Sin JS.",
                 NS_GRIS);
    } else {
        char tmp[160];
        int ybase = NV_BAR_H + (nv_bienv() ? 92 : 0);
        for (i = 0; i < NV_vis; i++) {
            int f = NV_desplaza + i;
            int y, fh, q, k;
            int x = 4, color = NS_TINTA;
            if (f >= NV_nfilas) break;
            y = ybase + NV_fy[f] - NV_fy[NV_desplaza];
            fh = NV_filas[f].alto;
            if (fh < 8) fh = 8;
            if (NV_filas[f].estilo == 1) continue;
            if (NV_filas[f].estilo == 2) {
                ug_linea(&NV_v, 4, y + fh / 2, cw - 4,
                         y + fh / 2, C_GRIS);
                continue;
            }
            if (NV_filas[f].estilo == 3) {
                /* Hito 5: banda de imagen (ajuste a 600 px) */
                int gi = NV_filas[f].img;
                if (gi >= 0 && gi < NV_nimg &&
                    NV_img[gi].px && NV_img[gi].w > 0 &&
                    NV_img[gi].h > 0) {
                    int band = f - NV_img[gi].fila;
                    int dw = NV_img[gi].w <= 600 ?
                        NV_img[gi].w : 600;
                    int dh = (NV_img[gi].h * dw) /
                        NV_img[gi].w;
                    int yy, xx;
                    if (dh < 1) dh = 1;
                    for (yy = 0; yy < fh &&
                         band * fh + yy < dh; yy++) {
                        int sy = (band * fh + yy) *
                            NV_img[gi].h / dh;
                        for (xx = 0; xx < dw &&
                             x + xx < cw - 4; xx++) {
                            int sx = xx * NV_img[gi].w / dw;
                            unsigned char *pp =
                                NV_img[gi].px +
                                (sy * NV_img[gi].w + sx) * 3;
                            ug_pixel(&NV_v, x + xx, y + yy,
                                     ((int)pp[0] << 16) |
                                     ((int)pp[1] << 8) |
                                     (int)pp[2]);
                        }
                    }
                }
                continue;
            }
            /* v2.8: la fila se mide en px y se pinta proporcional.
               tmp lleva los bytes visibles (frontera UTF-8). */
            q = nv_ajusta(f, cw - 8);
            for (k = 0; k < q; k++)
                tmp[k] = (char)NV_txt[NV_filas[f].ini + k];
            tmp[q] = 0;
            if (NV_filas[f].fg >= 0)
                color = 0x01000000 |
                    (NV_filas[f].fg & 0xFFFFFF);
            else if (NV_filas[f].sub)
                color = NS_ENLACE;
            /* Hito 6: alineacion del bloque */
            if (NV_filas[f].al == 1 || NV_filas[f].al == 2) {
                int wq = ttf_ancho(tmp, q, NV_filas[f].px);
                int disp = (cw - 8) - wq;
                if (disp > 0)
                    x += NV_filas[f].al == 1 ? disp / 2 :
                                               disp;
            }
            if (NV_filas[f].bg >= 0) {
                if (NV_filas[f].full) {
                    /* Hito 6: el bloque cubre todo el ancho */
                    ug_relleno(&NV_v, 4, y, cw - 8, fh,
                               0x01000000 |
                               (NV_filas[f].bg & 0xFFFFFF));
                } else {
                    int wpx = ttf_ancho(tmp, q, NV_filas[f].px);
                    ug_relleno(&NV_v, x, y, wpx, fh,
                               0x01000000 |
                               (NV_filas[f].bg & 0xFFFFFF));
                }
            }
            /* Hito 4: enlace con foco -> banda de seleccion */
            if (NV_tiene && NV_foco_enl >= 0 &&
                NV_foco_enl < NV_nenl &&
                f >= NV_enl[NV_foco_enl].f0 &&
                f <= NV_enl[NV_foco_enl].f1) {
                int wpx = ttf_ancho(tmp, q, NV_filas[f].px);
                if (wpx < 8) wpx = 8;
                ug_relleno(&NV_v, x, y, wpx, fh,
                           T_SELECCION);
                color = 0xFFFFFF;
            }
            if (!(color & 0x01000000))
                color = 0xFFFFFF;
            /* v2.8: texto proporcional con base en yb.
               ug_* suma NV_v.ox/oy en recorta; ttf_texto va por
               sc_64 directo (absoluto), asi que se suma aqui. */
            if (q > 0) {
                int px = NV_filas[f].px;
                int asc = ttf_ascenso(px);
                int yb = y + asc + NV_v.oy;
                int xa = x + NV_v.ox;
                /* Hito 6: negrita con mascara dilatada (sin sombra).
                   v2.4.3-browser: la dilatacion solo engorda bien a
                   >=20 px; a 16 px duplica los contornos finos (se lee
                   borroso). Debajo se pinta normal: DejaVu ya es
                   recia y los enlaces/titulos se distinguen igual. */
                if (NV_filas[f].bd && NV_filas[f].px >= 20)
                    ttf_texto_fuerte(xa, yb, tmp, q, px,
                                     (unsigned)color);
                else
                    ttf_texto(xa, yb, tmp, q, px,
                              (unsigned)color);
            }
            /* Hito 6: subrayado por tramo de enlace */
            if (NV_filas[f].sub && q > 0) {
                int li;
                for (li = 0; li < NV_nenl; li++) {
                    if (f >= NV_enl[li].f0 &&
                        f <= NV_enl[li].f1) {
                        int xs = (f == NV_enl[li].f0) ?
                            NV_enl[li].c0 : 0;
                        int xe = (f == NV_enl[li].f1 &&
                                 NV_enl[li].c1 >= 0) ?
                            NV_enl[li].c1 : q;
                        int xspx, xepx;
                        if (xs < 0) xs = 0;
                        if (xe > q) xe = q;
                        if (xe > xs) {
                            int asc = ttf_ascenso(NV_filas[f].px);
                            xspx = nv_ancho_hasta(f, xs);
                            xepx = nv_ancho_hasta(f, xe);
                            ug_linea(&NV_v, x + xspx,
                                     y + asc + 2,
                                     x + xepx - 1,
                                     y + asc + 2, color);
                        }
                    }
                }
            }
            /* v2.7: cajas de formulario de esta fila */
            if (NV_tiene && NV_ncampos > 0) {
                int cc;
                for (cc = 0; cc < NV_ncampos; cc++) {
                    if (NV_campos[cc].tipo != 2 &&
                        f >= NV_campos[cc].fila &&
                        f < NV_campos[cc].fila +
                            NV_campos[cc].alto) {
                        int bx, by;
                        if (!nv_campo_xy(cc, f, &bx, &by))
                            nv_campo_caja(cc, bx, by,
                                          f - NV_campos[cc].fila);
                    }
                }
            }
        }
        /* scrollbar (alturas variables: se mide en px) */
        if (NV_nfilas > NV_vis) {
            int base = NV_BAR_H + (nv_bienv() ? 92 : 0);
            int vh = h - NV_EST_H - base;
            int total = NV_fy[NV_nfilas];
            int tam, pos;
            if (vh < 8) vh = 8;
            if (total < 1) total = 1;
            tam = vh * vh / total;
            if (tam < 8) tam = 8;
            if (tam > vh) tam = vh;
            pos = vh * NV_fy[NV_desplaza] / total;
            if (pos < 0) pos = 0;
            if (pos + tam > vh) pos = vh - tam;
            ug_relleno(&NV_v, w - 8, base + pos, 6, tam,
                       C_GRIS);
        }
    }
    ug_relleno(&NV_v, 0, h - NV_EST_H, w, NV_EST_H, NS_EST);
    ug_texto(&NV_v, 8, h - NV_EST_H + 4,
             NV_estado[0] ? NV_estado : "netsurf",
             NS_TINTA);
    /* Hito 4: resultado de red a la derecha (codigo, bytes, ms) */
    if (NV_red[0]) {
        int lr = 0, xr;
        while (NV_red[lr]) lr++;
        xr = w - 8 - lr * UG_FW;
        if (xr < w / 2) xr = w / 2;
        ug_texto(&NV_v, xr, h - NV_EST_H + 4, NV_red, NS_GRIS);
    }
    ug_fin(&NV_v);
}

/* Hito 4: lleva el enlace con foco a la vista */
static void nv_asegura_enlace(int idx) {
    int f;
    if (idx < 0 || idx >= NV_nenl) return;
    f = NV_enl[idx].f0;
    if (f < NV_desplaza)
        NV_desplaza = f;
    else if (f >= NV_desplaza + NV_vis)
        NV_desplaza = f - NV_vis + 1;
    if (NV_desplaza < 0) NV_desplaza = 0;
}

/* v2.7: lleva el campo con foco a la vista */
static void nv_asegura_campo(int idx) {
    int f;
    if (idx < 0 || idx >= NV_ncampos) return;
    f = NV_campos[idx].fila;
    if (f < 0) return;
    if (f < NV_desplaza)
        NV_desplaza = f;
    else if (f >= NV_desplaza + NV_vis)
        NV_desplaza = f - NV_vis + 1;
    if (NV_desplaza < 0) NV_desplaza = 0;
}

/* v2.7: teclas de edicion dentro de un campo de texto (0 = texto,
   1 = clave) o area (5 = multilinea con Intro). Devuelve 1 si la
   consumio. */
static int nv_campo_tecla(int ci, int tecla) {
    nv_campo_t *c;
    int n;
    if (ci < 0 || ci >= NV_ncampos) return 0;
    c = &NV_campos[ci];
    if (c->tipo != 0 && c->tipo != 1 && c->tipo != 5) return 0;
    n = 0;
    while (c->valor[n]) n++;
    if (tecla == 8) {
        if (c->pos > 0) {
            int i;
            c->pos--;
            for (i = c->pos; i < n; i++) c->valor[i] = c->valor[i + 1];
        }
        return 1;
    }
    if (tecla == 0x103) {
        if (c->pos > 0) c->pos--;
        return 1;
    }
    if (tecla == 0x104) {
        if (c->pos < n) c->pos++;
        return 1;
    }
    if (tecla == 0x107) {
        if (c->tipo == 5) {
            int ln, cl, ini;
            nv_linea_col(c->valor, c->pos, &ln, &cl);
            (void)cl;
            ini = nv_linea_ini(c->valor, ln);
            c->pos = ini;
        } else {
            c->pos = 0;
        }
        return 1;
    }
    if (tecla == 0x108) {
        if (c->tipo == 5) {
            int ln, cl, ini, fin;
            nv_linea_col(c->valor, c->pos, &ln, &cl);
            ini = nv_linea_ini(c->valor, ln);
            fin = nv_linea_fin(c->valor, ini);
            (void)fin;
            c->pos = ini + cl;
            if (c->pos > fin) c->pos = fin;
        } else {
            c->pos = n;
        }
        return 1;
    }
    if (tecla == 0x106) {
        if (c->pos < n) {
            int i;
            for (i = c->pos; i < n; i++) c->valor[i] = c->valor[i + 1];
        }
        return 1;
    }
    if (tecla == 0x101 || tecla == 0x102) {
        /* arriba/abajo en el area: mueve de linea */
        if (c->tipo == 5) {
            int ln, cl, ini, fin, nl;
            nv_linea_col(c->valor, c->pos, &ln, &cl);
            if (tecla == 0x101) {
                if (ln == 0) return 1;
                nl = ln - 1;
            } else {
                nl = ln + 1;
            }
            ini = nv_linea_ini(c->valor, nl);
            if (c->valor[ini] == 0 && nl > ln) return 1;
            fin = nv_linea_fin(c->valor, ini);
            c->pos = ini + cl;
            if (c->pos > fin) c->pos = fin;
            return 1;
        }
        return 0;
    }
    if (tecla == 13 && c->tipo == 5) {
        if (n < NV_CAMPO_TAM) {
            int i;
            for (i = n; i > c->pos; i--) c->valor[i] = c->valor[i - 1];
            c->valor[c->pos++] = '\n';
            c->valor[n + 1] = 0;
        }
        return 1;
    }
    if (tecla >= 32 && tecla < 127 && n < NV_CAMPO_TAM) {
        int i;
        for (i = n; i > c->pos; i--) c->valor[i] = c->valor[i - 1];
        c->valor[c->pos++] = (char)tecla;
        c->valor[n + 1] = 0;
        return 1;
    }
    return 0;
}

/* v2.7-fase2: marca el radio y desmarca a sus hermanos
   (mismo formulario y nombre). */
static void nv_campo_radio(int ci) {
    int i;
    if (ci < 0 || ci >= NV_ncampos) return;
    if (NV_campos[ci].tipo != 7) return;
    NV_campos[ci].marca = 1;
    for (i = 0; i < NV_ncampos; i++) {
        if (i != ci && NV_campos[i].tipo == 7 &&
            NV_campos[i].form == NV_campos[ci].form &&
            !u_strcmp(NV_campos[i].nombre, NV_campos[ci].nombre))
            NV_campos[i].marca = 0;
    }
}

/* v2.7-fase2: restaura los valores iniciales del formulario. */
static void nv_campo_repone(int fi) {
    int i;
    for (i = 0; i < NV_ncampos; i++) {
        if (NV_campos[i].form != fi) continue;
        {
            int q = 0;
            while (NV_campos[i].ini[q]) {
                NV_campos[i].valor[q] = NV_campos[i].ini[q];
                q++;
            }
            NV_campos[i].valor[q] = 0;
        }
        NV_campos[i].pos = NV_campos[i].pini;
        NV_campos[i].marca = NV_campos[i].mini;
    }
}

/* v2.7: activa el campo con foco (Intro): enviar lo manda,
   reponer restaura, la caja manda (conmuta con espacio o clic),
   el texto/lista/radio mandan su formulario, el area mete salto
   (se come el Intro en edicion) y el inerte nada. */
static void nv_campo_activa(int ci) {
    nv_campo_t *c;
    if (ci < 0 || ci >= NV_ncampos) return;
    c = &NV_campos[ci];
    if (c->tipo == 4) {
        nv_envia_form(c->form, -1);
        return;
    }
    if (c->tipo == 7) {
        nv_campo_radio(ci);
        return;
    }
    if (c->tipo == 8) {
        nv_campo_repone(c->form);
        return;
    }
    if (c->tipo == 9 || c->tipo == 2) return;
    if (c->tipo == 3 || c->tipo == 0 || c->tipo == 1 ||
        c->tipo == 5 || c->tipo == 6)
        nv_envia_form(c->form, ci);
}

static void nv_ev_tecla(int tecla) {
    /* Red de seguridad: en la bienvenida, una tecla imprimible sin
       foco claro va a la casilla (evita perder pulsaciones). */
    if (!NV_foco_barra && !NV_qfoco && NV_tiene && nv_bienv() &&
        tecla >= 32 && tecla < 127)
        NV_qfoco = 1;
    /* Casilla de busqueda de la bienvenida (tiene prioridad si la
       barra no la tiene). */
    if (NV_qfoco && !NV_foco_barra) {
        if (tecla == 13) {
            if (NV_qbuf[0]) {
                /* v2.5: la casilla acepta URL directa o busqueda
                   (nv_ir decide: esquema/dominio -> va; texto -> motor). */
                NV_qfoco = 0;
                nv_ir(NV_qbuf);
            }
        } else if (tecla == 27) {
            NV_qfoco = 0;
            NV_foco_barra = 1;
        } else if (tecla == 8) {
            if (NV_qpos > 0) {
                NV_qpos--;
                NV_qbuf[NV_qpos] = 0;
            }
        } else if (tecla >= 32 && tecla < 127) {
            if (NV_qpos < (int)sizeof(NV_qbuf) - 1) {
                NV_qbuf[NV_qpos++] = (char)tecla;
                NV_qbuf[NV_qpos] = 0;
            }
        }
        ug_tick(&NV_v, 1);
        return;
    }
    if (NV_foco_barra) {
        if (tecla == 13) {
            nv_ir(NV_bar);
            NV_foco_barra = 0;
        } else if (tecla == 27) {
            int i = 0;
            while (NV_url[i]) {
                NV_bar[i] = NV_url[i];
                i++;
            }
            NV_bar[i] = 0;
            NV_bpos = i;
            NV_foco_barra = 0;
        } else if (tecla == 9) {
            /* Tab en barra: primer enlace, si no el primer campo
               visible (los ocultos/inertes no paran). */
            int cc;
            NV_foco_barra = 0;
            NV_foco_campo = -1;
            NV_foco_enl = (NV_tiene && NV_nenl > 0) ? 0 : -1;
            if (NV_foco_enl >= 0) {
                nv_asegura_enlace(NV_foco_enl);
            } else if (NV_tiene) {
                for (cc = 0; cc < NV_ncampos; cc++) {
                    if (NV_campos[cc].tipo != 2 &&
                        NV_campos[cc].tipo != 9)
                        break;
                }
                if (cc < NV_ncampos) {
                    NV_foco_campo = cc;
                    nv_asegura_campo(cc);
                }
            }
        } else {
            ug_campo_tecla(NV_bar, (int)sizeof(NV_bar),
                           &NV_bpos, tecla);
        }
        ug_tick(&NV_v, 1);
        return;
    }
    /* v2.7: el campo de texto/area/clave se come la edicion
       (incluido el espacio, el retroceso y el Intro del area). */
    if (NV_tiene && NV_foco_campo >= 0 &&
        NV_foco_campo < NV_ncampos &&
        (NV_campos[NV_foco_campo].tipo == 0 ||
         NV_campos[NV_foco_campo].tipo == 1 ||
         NV_campos[NV_foco_campo].tipo == 5) &&
        (tecla == 8 || tecla == 0x103 || tecla == 0x104 ||
         tecla == 0x106 || tecla == 0x107 || tecla == 0x108 ||
         tecla == 0x101 || tecla == 0x102 || tecla == 13 ||
         (tecla >= 32 && tecla < 127))) {
        nv_campo_tecla(NV_foco_campo, tecla);
    } else if (NV_tiene && NV_foco_campo >= 0 &&
               NV_foco_campo < NV_ncampos &&
               NV_campos[NV_foco_campo].tipo == 6 &&
               (tecla == 0x101 || tecla == 0x102 ||
                tecla == 0x103 || tecla == 0x104)) {
        /* v2.7-fase2: arriba/abajo/izq/der ciclan las opciones */
        int n = NV_campos[NV_foco_campo].nopc;
        if (n > 0) {
            if (tecla == 0x101 || tecla == 0x103)
                NV_campos[NV_foco_campo].pos =
                    (NV_campos[NV_foco_campo].pos + n - 1) % n;
            else
                NV_campos[NV_foco_campo].pos =
                    (NV_campos[NV_foco_campo].pos + 1) % n;
        }
    } else if (NV_tiene && NV_foco_campo >= 0 &&
               NV_foco_campo < NV_ncampos &&
               NV_campos[NV_foco_campo].tipo == 7 &&
               (tecla == 0x101 || tecla == 0x102 ||
                tecla == 0x103 || tecla == 0x104)) {
        /* v2.7-fase2: flechas mueven el marcado dentro del grupo */
        int i, cur = NV_foco_campo, nxt = -1;
        if (tecla == 0x101 || tecla == 0x103) {
            for (i = cur - 1; i >= 0; i--) {
                if (NV_campos[i].tipo == 7 &&
                    NV_campos[i].form == NV_campos[cur].form &&
                    !u_strcmp(NV_campos[i].nombre,
                              NV_campos[cur].nombre)) {
                    nxt = i;
                    break;
                }
            }
            if (nxt < 0) {
                for (i = NV_ncampos - 1; i > cur; i--) {
                    if (NV_campos[i].tipo == 7 &&
                        NV_campos[i].form ==
                            NV_campos[cur].form &&
                        !u_strcmp(NV_campos[i].nombre,
                                NV_campos[cur].nombre)) {
                        nxt = i;
                        break;
                    }
                }
            }
        } else {
            int n;
            for (n = cur + 1, i = cur + 1; n < NV_ncampos; n++, i++) {
                if (i >= NV_ncampos) i -= NV_ncampos;
                if (i == cur) break;
                if (NV_campos[i].tipo == 7 &&
                    NV_campos[i].form == NV_campos[cur].form &&
                    !u_strcmp(NV_campos[i].nombre,
                              NV_campos[cur].nombre)) {
                    nxt = i;
                    break;
                }
            }
        }
        if (nxt >= 0) {
            nv_campo_radio(nxt);
            NV_foco_campo = nxt;
            nv_asegura_campo(nxt);
        }
    } else if (tecla == 0x101) {
        NV_foco_campo = -1;
        NV_desplaza--;
        if (NV_desplaza < 0) NV_desplaza = 0;
    } else if (tecla == 0x102) {
        NV_foco_campo = -1;
        NV_desplaza++;
    } else if (tecla == 0x109) {
        NV_foco_campo = -1;
        NV_desplaza -= NV_vis;
        if (NV_desplaza < 0) NV_desplaza = 0;
    } else if (tecla == 0x10A) {
        NV_foco_campo = -1;
        NV_desplaza += NV_vis;
    } else if (tecla == 0x107) {
        NV_foco_campo = -1;
        NV_desplaza = 0;
    } else if (tecla == 0x108) {
        NV_foco_campo = -1;
        NV_desplaza = NV_nfilas - NV_vis;
        if (NV_desplaza < 0) NV_desplaza = 0;
    } else if (tecla == 8) {
        NV_foco_campo = -1;
        nv_hist_ir(-1);
    } else if (tecla == 'r' || tecla == 'R') {
        if (NV_url[0])
            nv_pide(NV_url, 0);
    } else if (tecla == 9) {
        /* Tab: enlaces, luego campos visibles, al final la barra */
        if (NV_tiene && NV_foco_campo < 0 && NV_nenl > 0 &&
            NV_foco_enl + 1 < NV_nenl) {
            NV_foco_enl++;
            nv_asegura_enlace(NV_foco_enl);
        } else if (NV_tiene) {
            int cc, ini = NV_foco_campo;
            if (ini < -1) ini = -1;
            for (cc = ini + 1; cc < NV_ncampos; cc++) {
                if (NV_campos[cc].tipo != 2 &&
                    NV_campos[cc].tipo != 9)
                    break;
            }
            if (cc < NV_ncampos) {
                NV_foco_enl = -1;
                NV_foco_campo = cc;
                nv_asegura_campo(NV_foco_campo);
            } else {
                NV_foco_enl = -1;
                NV_foco_campo = -1;
                NV_foco_barra = 1;
                NV_qfoco = 0;
            }
        } else {
            NV_foco_enl = -1;
            NV_foco_campo = -1;
            NV_foco_barra = 1;
            NV_qfoco = 0;
        }
    } else if (tecla == 13) {
        /* Intro: campo con foco, si no enlace con foco */
        if (NV_tiene && NV_foco_campo >= 0 &&
            NV_foco_campo < NV_ncampos)
            nv_campo_activa(NV_foco_campo);
        else if (NV_tiene && NV_foco_enl >= 0 &&
                 NV_foco_enl < NV_nenl)
            nv_pide(NV_enl[NV_foco_enl].url, 1);
        else if (!NV_tiene)
            NV_foco_barra = 1;
    } else if (tecla == 32) {
        /* Espacio: conmuta la caja o marca el radio con foco */
        if (NV_tiene && NV_foco_campo >= 0 &&
            NV_foco_campo < NV_ncampos) {
            int tp = NV_campos[NV_foco_campo].tipo;
            if (tp == 4)
                NV_campos[NV_foco_campo].marca =
                    !NV_campos[NV_foco_campo].marca;
            else if (tp == 7)
                nv_campo_radio(NV_foco_campo);
        }
    } else if (tecla == 27) {
        NV_foco_enl = -1;
        NV_foco_campo = -1;
        NV_foco_barra = 1;
        NV_qfoco = 0;
    }
    ug_tick(&NV_v, 1);
}

static void nv_ev_raton(int lx, int ly, int bot, int rueda) {
    int clic = ug_clic(NV_b_antes, bot);
    NV_b_antes = bot;
    if (rueda) {
        NV_desplaza -= rueda * 2;
        if (NV_desplaza < 0) NV_desplaza = 0;
        ug_tick(&NV_v, 1);
        return;
    }
    if (!clic) return;
    if (ly >= 8 && ly < 36) {
        if (lx >= 8 && lx < 44) {
            nv_hist_ir(-1);
            ug_tick(&NV_v, 1);
            return;
        }
        if (lx >= 48 && lx < 84) {
            nv_hist_ir(1);
            ug_tick(&NV_v, 1);
            return;
        }
        if (lx >= 88 && lx < 124) {
            if (NV_url[0])
                nv_pide(NV_url, 0);
            ug_tick(&NV_v, 1);
            return;
        }
        if (lx >= 128 && lx < 164) {
            NV_tiene = 0;
            NV_foco_enl = -1;
            NV_url[0] = 0;
            NV_bar[0] = 0;
            NV_bpos = 0;
            NV_foco_barra = 1;
            NV_qfoco = 0;
            nv_pon_estado("");
            NV_red[0] = 0;
            ug_tick(&NV_v, 1);
            return;
        }
        if (lx >= 168 && lx < 204) {
            nv_pide(NV_BIENV_URL, 1);
            ug_tick(&NV_v, 1);
            return;
        }
        if (lx >= NV_v.w - 60 && lx < NV_v.w - 16) {
            nv_ir(NV_bar);
            NV_foco_barra = 0;
            ug_tick(&NV_v, 1);
            return;
        }
        if (lx >= 212 && lx < NV_v.w - 68) {
            NV_foco_barra = 1;
            NV_qfoco = 0;
            ug_tick(&NV_v, 1);
            return;
        }
        NV_foco_barra = 0;
        NV_qfoco = 0;
        ug_tick(&NV_v, 1);
        return;
    }
    if (ly >= NV_BAR_H && ly < NV_v.h - NV_EST_H) {
        int margen = nv_bienv() ? 92 : 0;
        if (margen && ly < NV_BAR_H + margen) {
            /* Panel de busqueda de la bienvenida */
            int fx, fy, fw, bx;
            nv_qgeom(NV_v.w, &fx, &fy, &fw, &bx);
            if (lx >= fx && lx < fx + fw && ly >= fy &&
                ly < fy + 20) {
                NV_qfoco = 1;
                NV_foco_barra = 0;
                ug_tick(&NV_v, 1);
                return;
            }
            if (lx >= bx && lx < bx + 68 && ly >= fy &&
                ly < fy + 20) {
                if (NV_qbuf[0]) {
                    static char tmpq[NV_MAXURL + 1];
                    NV_qfoco = 0;
                    nv_busca_url(NV_qbuf, tmpq);
                    nv_pide(tmpq, 1);
                }
                ug_tick(&NV_v, 1);
                return;
            }
            /* Resto del panel: enfoca la casilla. */
            NV_qfoco = 1;
            NV_foco_barra = 0;
            ug_tick(&NV_v, 1);
            return;
        }
        if (lx >= NV_v.w - 12 && NV_nfilas > NV_vis) {
            int base = NV_BAR_H + (nv_bienv() ? 92 : 0);
            int vh = NV_v.h - NV_EST_H - base;
            int total = NV_fy[NV_nfilas];
            int rel = ly - base, tam, pos;
            if (vh < 8) vh = 8;
            if (total < 1) total = 1;
            tam = vh * vh / total;
            if (tam < 8) tam = 8;
            if (tam > vh) tam = vh;
            pos = vh * NV_fy[NV_desplaza] / total;
            if (pos + tam > vh) pos = vh - tam;
            if (pos < 0) pos = 0;
            if (rel < pos)
                NV_desplaza -= NV_vis;
            else if (rel > pos + tam)
                NV_desplaza += NV_vis;
            if (NV_desplaza < 0) NV_desplaza = 0;
        } else if (lx < NV_v.w - 12) {
            /* v2.7: clic en caja antes que en enlace */
            int f = nv_fila_y(ly), idx;
            if (f >= 0 && f < NV_nfilas) {
                int cc = nv_campo_en_px(f, lx);
                if (cc >= 0) {
                    int tp = NV_campos[cc].tipo;
                    NV_foco_enl = -1;
                    NV_foco_campo = cc;
                    NV_foco_barra = 0;
                    NV_qfoco = 0;
                    if (tp == 0 || tp == 1 || tp == 5) {
                        int bx, by, rel, n;
                        rel = f - NV_campos[cc].fila;
                        n = 0;
                        while (NV_campos[cc].valor[n]) n++;
                        if (!nv_campo_xy(cc, f, &bx, &by)) {
                            if (tp == 5) {
                                /* pos en la linea clicada */
                                int ini, fin, col;
                                int rr, ln0, cl;
                                nv_linea_col(NV_campos[cc].valor,
                                             NV_campos[cc].pos,
                                             &rr, &cl);
                                ln0 = rr - NV_campos[cc].alto + 1;
                                if (ln0 < 0) ln0 = 0;
                                ini = nv_linea_ini(
                                    NV_campos[cc].valor,
                                    ln0 + rel);
                                fin = nv_linea_fin(
                                    NV_campos[cc].valor, ini);
                                col = (lx - bx) / UG_FW - 1;
                                if (col < 0) col = 0;
                                if (col > fin - ini)
                                    col = fin - ini;
                                NV_campos[cc].pos = ini + col;
                            } else {
                                int off;
                                off = (lx - bx) / UG_FW - 1;
                                if (off < 0) off = 0;
                                if (off > n) off = n;
                                NV_campos[cc].pos = off;
                            }
                        }
                    } else if (tp == 4) {
                        NV_campos[cc].marca =
                            !NV_campos[cc].marca;
                    } else if (tp == 7) {
                        nv_campo_radio(cc);
                    } else if (tp == 6) {
                        /* lista: el clic solo enfoca (las flechas
                           cambian la opcion, Intro la manda) */
                    } else if (tp == 9) {
                        /* inerte: solo repinta */
                    } else {
                        nv_campo_activa(cc);
                    }
                    ug_tick(&NV_v, 1);
                    return;
                }
                idx = nv_enlace_en(f);
                if (idx >= 0) {
                    NV_foco_campo = -1;
                    nv_pide(NV_enl[idx].url, 1);
                }
            }
        }
    }
    ug_tick(&NV_v, 1);
}

int main(void) {
    const char *a = u_args();
    int srv = 0;
    ug_ev_t ev;
    nv_fuente_ini();
    while (*a == ' ') a++;
    if (a[0] == '-' && a[1] == 'p' &&
        (a[2] == 0 || a[2] == ' ')) {
        return nv_modo_p(a + 2);
    }
    srv = u_atoi(a);
    while (*a >= '0' && *a <= '9') a++;
    while (*a == ' ') a++;
    if (srv <= 0) {
        u_print("Uso: netsurf <srv> [url] | netsurf -p [url]\n");
        return 99;
    }
    NV_ntxt = 0;
    NV_nfilas = 0;
    NV_nestilos = 0;
    NV_titulo[0] = 0;
    NV_bar[0] = 0;
    NV_bpos = 0;
    NV_url[0] = 0;
    NV_estado[0] = 0;
    NV_desplaza = 0;
    NV_vis = 20;
    NV_tiene = 0;
    NV_foco_barra = 1;
    NV_qpos = 0;
    NV_qbuf[0] = 0;
    NV_qfoco = 0;
    NV_b_antes = 0;
    NV_gui = 1;   /* a partir de aqui hay bucle de eventos */
    if (ug_abre(&NV_v, srv, NV_W, NV_H, "netsurf"))
        return 98;
    ug_edit(&NV_v, 1);
    if (!*a) {
        /* Sin URL: bienvenida interna (sin red), como NetSurf. */
        int i = 0;
        while (NV_BIENV_URL[i] && i < NV_MAXURL) {
            NV_bar[i] = NV_BIENV_URL[i];
            i++;
        }
        NV_bar[i] = 0;
        NV_bpos = i;
        /* Foco directo en la casilla de busqueda (sin raton). */
        NV_foco_barra = 0;
        NV_qfoco = 1;
        NV_ini = 1;
        nv_pon_estado("bienvenido");
    } else if (*a) {
        int i = 0;
        while (a[i] && i < NV_MAXURL) {
            NV_bar[i] = a[i];
            i++;
        }
        NV_bar[i] = 0;
        NV_bpos = i;
        NV_foco_barra = 0;
        /* La carga se difiere al primer DRAW: geometria conocida
           y repintado explicito tras la descarga. */
        NV_ini = 1;
        nv_pon_estado("cargando...");
    }
    for (;;) {
        int t = ug_evento(&NV_v, &ev, 1);
        if (t == UG_EV_SALIR) break;
        if (t == UG_EV_TECLA) {
            nv_ev_tecla(ev.tecla);
        } else if (t == UG_EV_RATON) {
            nv_ev_raton(ev.rx - NV_v.x,
                        ev.ry - (NV_v.y + UG_CHROME), ev.rbot,
                        ev.rueda);
        } else if (t == UG_EV_DRAW) {
            /* Hito 6: solo se pinta en DRAW del servidor; el
               dibujo explicito no se compone. Navegacion en dos
               fases: fase 0 pinta "cargando..." y su ACK lo lleva
               a pantalla; fase 1 (siguiente DRAW) descarga ya con
               el aviso visible. */
            nv_dibuja();
            if (NV_ini) {
                /* Arranque con URL: por la cola pendiente (dos
                   fases) para no bloquear el primer pintado. */
                NV_ini = 0;
                nv_pide(NV_bar, 1);
            }
            if (NV_hay_pend && NV_pend_fase == 0) {
                NV_pend_fase = 1;
                ug_tick(&NV_v, 1);
            } else {
                ug_tick(&NV_v, 0);
                if (NV_hay_pend) {
                    /* Segunda fase: la descarga bloquea; ya se
                       presento "cargando...". Al terminar se
                       repinta de inmediato. */
                    static char tmp[NV_MAXURL + 1];
                    int i = 0, e = NV_pend_empuja, es_post =
                        NV_pend_post;
                    NV_hay_pend = 0;
                    NV_pend_post = 0;
                    while (NV_pend[i] && i < NV_MAXURL) {
                        tmp[i] = NV_pend[i];
                        i++;
                    }
                    tmp[i] = 0;
                    if (es_post)
                        nv_envia_post(tmp, NV_post_cuerpo);
                    else
                        nv_navegar(tmp, e);
                    nv_dibuja();
                    ug_tick(&NV_v, 1);
                }
            }
        }
    }
    nv_css_fin();
    ug_cierra(&NV_v);
    return 0;
}