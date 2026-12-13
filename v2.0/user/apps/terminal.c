#include "ugfx.h"
#include "utext.h"
#include "ulog.h"

void __main(void) {
}

/* Terminal FacilOS32 v2.2: lenguaje propio en castellano, registro
 * central de comandos, parser con comillas y parametros nombre=valor,
 * autocompletado visual con TAB, ayuda/manuales, historial editable,
 * editor de linea UTF-8 y registros en castellano. Todo Ring3. */

#define NLIN 160
#define NCOL 96
#define NENTB 512
#define NHIST 20
#define NPOP 32
#define NTOK 12
#define NPAR 8

static char pant[NLIN][NCOL];
static int nlin = 0;
/* Lineas que el usuario subio desde el fondo (RePag/AvPag). */
static int desplaza = 0;
static char ent[NENTB];
static int nent = 0, pos = 0;
/* Linea cruda del comando en curso (para escribir_archivo: texto
   libre con =, comillas y escapes sin trocear). */
static char ln_cruda[NENTB + 1];
static char hist[NHIST][NENTB];
static int nhist = 0, hh = 0;
static char borrador[NENTB];
static int hay_borrador = 0;

/* Directorio propio (indice + pila para mostrar_ruta). */
static int cwd_idx = 0;
static char pila[8][32];
static int prof = 0;

/* Selector TAB. */
static int pop_abierto = 0, pop_n = 0, pop_sel = 0, pop_ini = 0;
/* v2.4-edicion: el popup sigue a lo escrito (se re-filtra tras
   escribir o borrar en vez de cerrarse). */
static int pop_reabre = 0;
static char pop_items[NPOP][64];
static char pop_titulo[32];
static char list_dirpath[128];

/* ---- salida ---- */

static void pon(const char *s) {
    desplaza = 0;   /* lo nuevo trae la vista al fondo */
    while (*s && nlin < NLIN) {
        int k = 0;
        while (s[0] && s[0] != '\n') {
            int av = 0;
            ut_dec(s, 4, &av);
            if (av <= 0) av = 1;
            if (k + av >= NCOL) break;   /* sin partir multibyte */
            {
                int j;
                for (j = 0; j < av; j++) pant[nlin][k++] = s[j];
            }
            s += av;
        }
        pant[nlin][k] = 0;
        nlin++;
        if (s[0] == '\n') s++;
        else if (s[0]) {
            /* linea larguisima: sigue en la siguiente fila */
        }
    }
    if (nlin >= NLIN) {
        int d = nlin - NLIN + 1, j, k;
        for (j = 0; j < NLIN - 1; j++) {
            for (k = 0; k < NCOL; k++) pant[j][k] = pant[j + d][k];
        }
        nlin = NLIN - 1;
    }
}

static void pon_reg(int nivel, int cod, const char *msg) {
    char b[192];
    ulog_form(b, sizeof(b), nivel, "TERMINAL", cod, msg);
    pon(b);
}

static void perr(int cod, const char *msg) {
    pon_reg(ULOG_ERROR, cod, msg);
}

static void dos2(char *b, int *t, unsigned v) {
    b[*t] = (char)('0' + (v / 10) % 10);
    b[*t + 1] = (char)('0' + v % 10);
    *t += 2;
}

/* ---- FS: resolver propio (sin tocar el dir global del nucleo) ---- */

static int lista_hijo(int dir, int n, udir_t *d) {
    return u_dir_hijo(dir, n, d);
}

/* Resuelve ruta a (padre_idx, base). 0 ok. Acepta /, ., .. y comillas
   ya quitadas. */
static int resuelve(const char *ruta, int *pdir, char *base) {
    int cur, i = 0, j, k;
    int st[8];
    int sp = 0;
    char comp[32];
    if (!ruta || !ruta[0]) return -1;
    if (ruta[0] == '/') {
        cur = 0;
        i = 1;
    } else {
        /* parte del cwd: re-resuelve la pila a indices frescos */
        char loc[8][32];
        int locn = 0;
        for (k = 0; k < prof && k < 8; k++) {
            int q = 0;
            while (pila[k][q] && q < 31) {
                loc[locn][q] = pila[k][q];
                q++;
            }
            loc[locn][q] = 0;
            locn++;
        }
        cur = 0;
        for (k = 0; k < locn; k++) {
            int n2 = 0, fnd = -1;
            udir_t d2;
            while (lista_hijo(cur, n2, &d2) >= 0) {
                if (d2.tipo == 1 && !u_strcmp(d2.nombre, loc[k])) {
                    fnd = d2.idx;
                    break;
                }
                n2++;
                if (n2 > 200) break;
            }
            if (fnd < 0) return -1;
            if (sp < 8) st[sp++] = fnd;
            cur = fnd;
        }
    }
    for (;;) {
        while (ruta[i] == '/') i++;
        if (!ruta[i]) {
            *pdir = cur;
            base[0] = 0;
            return 0;
        }
        j = 0;
        while (ruta[i] && ruta[i] != '/' && j < 31)
            comp[j++] = ruta[i++];
        comp[j] = 0;
        if (!comp[0]) continue;
        if (!u_strcmp(comp, ".")) continue;
        if (!u_strcmp(comp, "..")) {
            if (sp > 0) {
                sp--;
                cur = sp ? st[sp - 1] : 0;
            } else {
                cur = 0;
            }
            continue;
        }
        {
            int t = i;
            while (ruta[t] == '/') t++;
            if (!ruta[t]) {
                /* ultimo: es la base en cur */
                int q = 0;
                while (comp[q] && q < 31) {
                    base[q] = comp[q];
                    q++;
                }
                base[q] = 0;
                *pdir = cur;
                return 0;
            }
        }
        /* intermedio: debe ser carpeta */
        {
            int n2 = 0, fnd = -1;
            udir_t d2;
            while (lista_hijo(cur, n2, &d2) >= 0) {
                if (d2.tipo == 1 && !u_strcmp(d2.nombre, comp)) {
                    fnd = d2.idx;
                    break;
                }
                n2++;
                if (n2 > 200) break;
            }
            if (fnd < 0) return -1;
            if (sp < 8) st[sp++] = fnd;
            cur = fnd;
        }
    }
}

/* Busca nombre exacto en dir; devuelve idx y tipo. */
static int busca_en(int dir, const char *nom, int *tipo) {
    int n = 0;
    udir_t d;
    while (lista_hijo(dir, n, &d) >= 0) {
        if (!u_strcmp(d.nombre, nom)) {
            if (tipo) *tipo = d.tipo;
            return d.idx;
        }
        n++;
        if (n > 200) break;
    }
    return -1;
}

/* ---- registro central de comandos (v2.2) ----
 * Una sola definicion alimenta ayuda, manual, autocompletado y
 * validacion. La ejecucion valida de nuevo por su cuenta. */

typedef struct {
    const char *nombre;   /* nombre del parametro */
    const char *tipo;     /* "sino" | "texto" | "formato" | "orden" */
    const char *defecto;  /* valor por defecto ("" = sin defecto) */
    const char *valores;  /* admitidos separados por | ("" = libre) */
} par_t;

typedef struct {
    const char *nombre;
    const char *categoria;
    const char *breve;
    const char *detalle;
    const char *uso;
    const char *ejemplo;
    int min_pos;
    int max_pos;
    const par_t *pars;
    int npars;
} cmd_t;

static const par_t P_PADRES[] = {
    { "crear_padres", "sino", "si", "si|no" },
};
static const par_t P_LISTA[] = {
    { "formato", "formato", "simple", "simple|detallado" },
    { "orden", "orden", "nombre", "nombre|tipo" },
};
static const par_t P_COPIA[] = {
    { "sobrescribir", "sino", "no", "si|no" },
    { "verificar", "sino", "si", "si|no" },
};
static const par_t P_NUMEROS[] = {
    { "numeros", "sino", "no", "si|no" },
};
static const par_t P_MODO[] = {
    { "modo", "texto", "todo", "lineas|palabras|bytes|todo" },
};
static const par_t P_SOBRE[] = {
    { "sobrescribir", "sino", "no", "si|no" },
};

static const cmd_t CMDS[] = {
    { "ayuda", "documentacion",
      "Muestra los comandos.",
      "Lista todos los comandos agrupados por categorias. Con un nombre muestra su ayuda breve; con una categoria, solo esa seccion.",
      "ayuda [comando|categoria]", "ayuda red", 0, 1, 0, 0 },
    { "manual", "documentacion",
      "Manual completo de un comando.",
      "Muestra descripcion, sintaxis, opciones, valores, ejemplos y errores de un comando.",
      "manual <comando>", "manual crear_carpeta", 1, 1, 0, 0 },
    { "crear_carpeta", "carpetas",
      "Crea una carpeta nueva.",
      "Crea una carpeta con el nombre indicado. Con crear_padres=si crea tambien las intermedias que falten.",
      "crear_carpeta \"nombre\" [crear_padres=si|no]",
      "crear_carpeta \"Documentos\"", 1, 1, P_PADRES, 1 },
    { "crear_archivo", "archivos",
      "Crea un archivo vacio.",
      "Crea un archivo vacio con el nombre indicado.",
      "crear_archivo \"nombre\"", "crear_archivo \"notas.txt\"", 1, 1, 0, 0 },
    { "escribir_archivo", "archivos",
      "Escribe texto en un archivo.",
      "Guarda el texto tal cual en el archivo (lo crea o lo reemplaza). Vale comillas, = y \\n.",
      "escribir_archivo <ruta> <texto...>", "escribir_archivo n.txt hola mundo",
      2, 8, 0, 0 },
    { "eliminar_archivo", "archivos",
      "Elimina un archivo.",
      "Elimina el archivo indicado. Pide el nombre exacto; no hay papelera.",
      "eliminar_archivo \"nombre\"", "eliminar_archivo \"viejo.txt\"",
      1, 1, 0, 0 },
    { "eliminar_carpeta", "carpetas",
      "Elimina una carpeta vacia.",
      "Elimina la carpeta indicada solo si esta vacia.",
      "eliminar_carpeta \"nombre\"", "eliminar_carpeta \"Vacia\"",
      1, 1, 0, 0 },
    { "listar_archivos", "carpetas",
      "Lista archivos y carpetas.",
      "Muestra el contenido de una carpeta (la actual si no se indica ruta).",
      "listar_archivos [ruta] [formato=simple|detallado] [orden=nombre|tipo]",
      "listar_archivos formato=detallado", 0, 1, P_LISTA, 2 },
    { "entrar_carpeta", "carpetas",
      "Entra en una carpeta.",
      "Cambia la carpeta actual. Acepta rutas, / y ..",
      "entrar_carpeta \"ruta\"", "entrar_carpeta \"Documentos\"", 1, 1, 0, 0 },
    { "salir_carpeta", "carpetas",
      "Sube a la carpeta madre.",
      "Sube un nivel (equivale a entrar en ..). En / avisa y se queda.",
      "salir_carpeta", "salir_carpeta", 0, 0, 0, 0 },
    { "mostrar_ruta", "carpetas",
      "Muestra la carpeta actual.",
      "Escribe la ruta de la carpeta donde estas.",
      "mostrar_ruta", "mostrar_ruta", 0, 0, 0, 0 },
    { "arbol", "carpetas",
      "Muestra el arbol de carpetas.",
      "Dibuja la jerarquia desde una carpeta (la actual si no se dice).",
      "arbol [ruta]", "arbol Documentos", 0, 1, 0, 0 },
    { "mostrar_contenido", "archivos",
      "Muestra el contenido de un archivo.",
      "Escribe el contenido del archivo indicado (texto).",
      "mostrar_contenido \"nombre\"", "mostrar_contenido \"notas.txt\"",
      1, 1, 0, 0 },
    { "editar_archivo", "archivos",
      "Edita un archivo en el editor.",
      "Abre el archivo en el editor grafico (ventana propia). Si no existe, lo crea.",
      "editar_archivo \"nombre\"", "editar_archivo \"notas.txt\"",
      1, 1, 0, 0 },
    { "copiar_archivo", "archivos",
      "Copia un archivo.",
      "Copia el origen al destino. Si el destino es una carpeta, conserva el nombre.",
      "copiar_archivo \"origen\" \"destino\" [sobrescribir=si|no] [verificar=si|no]",
      "copiar_archivo \"a.txt\" \"copia.txt\"", 2, 2, P_COPIA, 2 },
    { "mover_archivo", "archivos",
      "Mueve un archivo o carpeta.",
      "Cambia de sitio o de nombre. No sobrescribe destinos existentes.",
      "mover_archivo \"origen\" \"destino\"",
      "mover_archivo \"a.txt\" \"Documentos/b.txt\"", 2, 2, 0, 0 },
    { "cambiar_nombre", "archivos",
      "Cambia el nombre.",
      "Renombra un archivo o carpeta dentro de su carpeta.",
      "cambiar_nombre \"actual\" \"nuevo\"",
      "cambiar_nombre \"a.txt\" \"b.txt\"", 2, 2, 0, 0 },
    { "limpiar_pantalla", "sistema",
      "Limpia la terminal.",
      "Borra todo el texto visible.",
      "limpiar_pantalla", "limpiar_pantalla", 0, 0, 0, 0 },
    { "informacion_sistema", "sistema",
      "Datos del sistema.",
      "Muestra memoria, procesos y modo de video.",
      "informacion_sistema", "informacion_sistema", 0, 0, 0, 0 },
    { "mostrar_fecha", "sistema",
      "Muestra la fecha.",
      "Escribe la fecha del reloj del sistema.",
      "mostrar_fecha", "mostrar_fecha", 0, 0, 0, 0 },
    { "mostrar_hora", "sistema",
      "Muestra la hora.",
      "Escribe la hora del reloj del sistema.",
      "mostrar_hora", "mostrar_hora", 0, 0, 0, 0 },
    { "teclado", "sistema",
      "Distribucion de teclado.",
      "Muestra o cambia la distribucion (es, ca, us).",
      "teclado [es|ca|us]", "teclado es", 0, 1, 0, 0 },
    { "historial", "sistema",
      "Comandos anteriores.",
      "Lista los comandos escritos en esta sesion.",
      "historial", "historial", 0, 0, 0, 0 },
    { "consola", "sistema",
      "Salir del escritorio a la shell de texto.",
      "Termina el escritorio y deja la shell de texto (sin ventanas). Para volver al escritorio, escribe alli: escritorio.",
      "consola", "consola", 0, 0, 0, 0 },
    { "eco", "sistema",
      "Repite un texto.",
      "Escribe los argumentos tal cual.",
      "eco \"texto\"", "eco hola mundo", 0, 4, 0, 0 },
    { "ejecutar", "sistema",
      "Ejecuta un programa o un script .f32.",
      "Lanza un programa F32X con sus argumentos. Si el nombre termina en .f32 (o existe con esa extension), lo ejecuta con el interprete F32 Lang.",
      "ejecutar <programa> [args]", "ejecutar hola.f32", 1, 4, 0, 0 },
    { "red", "red",
      "Informacion y administracion general de la red.",
      "Muestra el estado de la red propia (adaptador, MAC, contadores). Sin adaptador indica arranque sin red.",
      "red [estado]", "red", 0, 1, 0, 0 },
    { "mostrar_interfaz", "red",
      "Informacion del adaptador de red.",
      "Muestra adaptador, estado, direccion MAC y estadisticas de tramas.",
      "mostrar_interfaz", "mostrar_interfaz", 0, 0, 0, 0 },
    { "configurar_ip", "red",
      "Configuracion manual de IPv4.",
      "Muestra o fija IP, mascara, puerta de enlace y DNS.",
      "configurar_ip [ip | mascara|puerta|dns <ip>]", "configurar_ip mascara 255.255.255.0", 0, 2, 0, 0 },
    { "mostrar_rutas", "red",
      "Consulta la tabla de rutas.",
      "Muestra destino, mascara y puerta de cada ruta.",
      "mostrar_rutas", "mostrar_rutas", 0, 0, 0, 0 },
    { "comprovar_conexion", "red",
      "Comprueba conectividad mediante eco.",
      "Envia ecos y muestra respuestas (seq, ttl, tiempo).",
      "comprovar_conexion [-c N] <ip>", "comprovar_conexion -c 4 10.0.2.2", 1, 3, 0, 0 },
    { "configurar_dhcp", "red",
      "Configuracion automatica por DHCP.",
      "Obtiene IP, mascara, puerta y DNS del servidor (renovar y liberar disponibles).",
      "configurar_dhcp [renovar|liberar]", "configurar_dhcp", 0, 1, 0, 0 },
    { "consultar_dns", "red",
      "Resuelve un nombre de dominio a IPv4.",
      "Pregunta al servidor DNS (tipo A) y muestra IP, TTL y tiempo.",
      "consultar_dns <dominio>", "consultar_dns example.com", 1, 1, 0, 0 },
    { "http", "red",
      "Trae una pagina web (HTTP/1.0, solo GET).",
      "Descarga por HTTP/1.0 y muestra codigo, cabeceras y cuerpo.",
      "http <url>", "http http://example.com/", 1, 1, 0, 0 },
    { "netsurf", "red",
      "Abre el navegador grafico NetSurf.",
      "Crea una ventana de NetSurf (motor hubbub/dom/css).",
      "netsurf [url]", "netsurf http://10.0.2.2:18080/pagina", 0, 1, 0, 0 },
    { "mostrar_dns", "red",
      "Muestra el servidor DNS configurado.",
      "Indica el servidor (DHCP o manual) y la ausencia de cache.",
      "mostrar_dns", "mostrar_dns", 0, 0, 0, 0 },
    { "mostrar_video", "sistema",
      "Muestra el modo de video real.",
      "Indica la resolucion, paso y profundidad que usa el adaptador.",
      "mostrar_video", "mostrar_video", 0, 0, 0, 0 },
    { "salir", "sistema",
      "Cierra la terminal.",
      "Cierra esta ventana de terminal.",
      "salir", "salir", 0, 0, 0, 0 },
    { "procesos", "sistema",
      "Lista los procesos actuales.",
      "Muestra pid, estado, rc, marcos y nombre de cada proceso.",
      "procesos", "procesos", 0, 0, 0, 0 },
    { "memoria", "sistema",
      "Resume la memoria del sistema.",
      "Muestra marcos totales, libres y usados, RAM util y entradas E820.",
      "memoria", "memoria", 0, 0, 0, 0 },
    { "formatear", "disco",
      "Inicializa el disco de datos (lo borra todo).",
      "Crea un volumen FACILOS2 vacio en el disco. Pide confirmacion: solo actua con 'formatear si'.",
      "formatear si", "formatear si", 1, 1, 0, 0 },
    { "verificar_disco", "disco",
      "Comprueba el disco de datos.",
      "Verifica firma, version, checksum, raiz y tramos (solo lectura).",
      "verificar_disco", "verificar_disco", 0, 0, 0, 0 },
    { "repetir", "sistema",
      "Repite un comando N veces.",
      "Ejecuta el comando indicado N veces seguidas (de 1 a 100, sin anidar).",
      "repetir <n> <comando>", "repetir 3 eco hola", 2, 4, 0, 0 },
    { "esperar", "sistema",
      "Espera los milisegundos indicados.",
      "Pausa la terminal (de 0 a 10000 ms). Util con | para demoras.",
      "esperar <ms>", "esperar 500", 1, 1, 0, 0 },
    { "ver_inicio", "texto",
      "Muestra las primeras lineas.",
      "Escribe las primeras N lineas de un archivo de texto (10 si no se dice).",
      "ver_inicio \"archivo\" [n]", "ver_inicio \"notas.txt\" 5", 1, 2, 0, 0 },
    { "ver_final", "texto",
      "Muestra las ultimas lineas.",
      "Escribe las ultimas N lineas de un archivo de texto (10 si no se dice).",
      "ver_final \"archivo\" [n]", "ver_final \"notas.txt\" 5", 1, 2, 0, 0 },
    { "buscar_texto", "texto",
      "Busca texto dentro de un archivo.",
      "Muestra las lineas que contienen el texto (con numeros=si indica la linea).",
      "buscar_texto \"texto\" \"archivo\" [numeros=si|no]",
      "buscar_texto \"FacilOS\" \"notas.txt\"", 2, 2, P_NUMEROS, 1 },
    { "contar", "texto",
      "Cuenta lineas, palabras o bytes.",
      "Cuenta el contenido de un archivo de texto (todo si no se dice modo).",
      "contar \"archivo\" [modo=lineas|palabras|bytes|todo]",
      "contar \"notas.txt\" modo=lineas", 1, 1, P_MODO, 1 },
    { "descargar_archivo", "red",
      "Descarga un archivo por HTTP.",
      "Trae una URL http (hasta 64K) y la guarda en un archivo. Sin https.",
      "descargar_archivo <url> <destino> [sobrescribir=si|no]",
      "descargar_archivo http://10.0.2.2:18080/texto pagina.txt", 2, 2, P_SOBRE, 1 },
    { "calendario", "sistema",
      "Muestra un calendario mensual.",
      "Dibuja el mes actual (o el indicado) con la semana de lunes a domingo.",
      "calendario [mes] [anio]", "calendario 11 2026", 0, 2, 0, 0 },
    { "apagar", "sistema",
      "Apaga el equipo.",
      "Apaga inmediatamente (si hay ACPI; si no, avisa).",
      "apagar", "apagar", 0, 0, 0, 0 },
    { "reiniciar", "sistema",
      "Reinicia el equipo.",
      "Reinicia inmediatamente por el 8042.",
      "reiniciar", "reiniciar", 0, 0, 0, 0 },
};
#define NCMDS (int)(sizeof(CMDS) / sizeof(CMDS[0]))

static int busca_cmd(const char *nom) {
    int i;
    for (i = 0; i < NCMDS; i++) {
        if (!u_strcmp(CMDS[i].nombre, nom)) return i;
    }
    return -1;
}

static int sugiere(const char *nom, char dst[4][32]);
static void ejecuta(ug_win_t *v, const char *ln);
static void ejecuta_uno(ug_win_t *v, const char *ln);
static int pop_construye(void);
static void hist_guardar(void);
static void pop_abre_uno(void);
static void pop_aplica(void);
static void op_ruta(const cmd_t *c);
static void op_editar(ug_win_t *v, const cmd_t *c);
static void adopta_dir(int dir);
static void ruta_actual(char *b, int max);
static void pon_ip(const char *tit, unsigned int v);
static int lee_ip(const char *s, unsigned int *v);
static ug_win_t *v_term = 0;   /* ventana actual (para modales) */
static void muestra_sal_fich(const char *ruta);
static void dibuja_term(ug_win_t *v);
static int espera_hijo(ug_win_t *v, int pid, int interactivo);
static void borra_antes(void);
static void inserta_cp(unsigned cp);

/* ---- parser (v2.2): comillas, posicionales y nombre=valor ---- */

static char tok_buf[NTOK][128];
static int ntok = 0;
static char par_nom[NPAR][32];
static char par_val[NPAR][96];
static int npar = 0;
static char pos_arg[8][96];
static int npos = 0;

static int es_esp(char c) { return c == ' ' || c == '\t'; }

/* Trocea la linea en tokens (respeta "..."). 0 ok, -1 comillas sin
   cerrar, -2 demasiados. */
static int trocea(const char *ln) {
    int p = 0, t = 0;
    ntok = 0;
    while (ln[p]) {
        int q = 0;
        while (es_esp(ln[p])) p++;
        if (!ln[p]) break;
        if (ntok >= NTOK) return -2;
        t = 0;
        if (ln[p] == '"') {
            p++;
            while (ln[p] && ln[p] != '"' && t < 127)
                tok_buf[ntok][t++] = ln[p++];
            if (ln[p] != '"') return -1;
            p++;
        } else {
            while (ln[p] && !es_esp(ln[p]) && t < 127)
                tok_buf[ntok][t++] = ln[p++];
        }
        tok_buf[ntok][t] = 0;
        ntok++;
    }
    return 0;
}

/* v2.4.3-browser: un token con '=' solo es parametro si el comando
   declara ese nombre. Asi las URLs con query (?q=..., ?query=...) se
   pasan como posicionales a netsurf/http/descargar_archivo. */
static int es_par_de(int id, const char *nom) {
    int j;
    if (id < 0 || id >= NCMDS) return 0;
    for (j = 0; j < CMDS[id].npars; j++) {
        if (!u_strcmp(CMDS[id].pars[j].nombre, nom)) return 1;
    }
    return 0;
}

/* Separa posicionales y parametros. i_cmd = indice del comando (0).
   Devuelve: 0 ok, 1 param sin =, 2 duplicado, 3 excede topes. */
static int separa(int *bad, int id) {
    int i;
    npos = 0;
    npar = 0;
    *bad = 0;
    for (i = 1; i < ntok; i++) {
        int e = 0, j;
        char nom_tok[32];
        while (tok_buf[i][e] && tok_buf[i][e] != '=') e++;
        if (!tok_buf[i][e]) {
            if (npos >= 8) return 3;
            u_strcpy(pos_arg[npos++], tok_buf[i]);
            continue;
        }
        {
            int k = 0;
            while (k < e && k < 31) {
                nom_tok[k] = tok_buf[i][k];
                k++;
            }
            nom_tok[k] = 0;
        }
        if (!es_par_de(id, nom_tok)) {
            /* URL u otro texto con '=': posicional tal cual. */
            if (npos >= 8) return 3;
            u_strcpy(pos_arg[npos++], tok_buf[i]);
            continue;
        }
        if (npar >= NPAR) return 3;
        {
            int k = 0;
            while (k < e && k < 31) {
                par_nom[npar][k] = tok_buf[i][k];
                k++;
            }
            par_nom[npar][k] = 0;
            if (!par_nom[npar][0]) {
                *bad = i;
                return 1;
            }
            for (j = 0; j < npar; j++) {
                if (!u_strcmp(par_nom[j], par_nom[npar])) {
                    *bad = i;
                    return 2;
                }
            }
            {
                int v = e + 1, w = 0;
                while (tok_buf[i][v] && w < 95)
                    par_val[npar][w++] = tok_buf[i][v++];
                par_val[npar][w] = 0;
            }
            npar++;
        }
    }
    return 0;
}

/* Valor de parametro o defecto del registro (0 si no existe). */
static const char *param_de(const cmd_t *c, const char *nom, int *dado) {
    int i;
    for (i = 0; i < npar; i++) {
        if (!u_strcmp(par_nom[i], nom)) {
            if (dado) *dado = 1;
            return par_val[i];
        }
    }
    for (i = 0; i < c->npars; i++) {
        if (!u_strcmp(c->pars[i].nombre, nom)) {
            if (dado) *dado = 0;
            return c->pars[i].defecto;
        }
    }
    if (dado) *dado = 0;
    return 0;
}

/* Comprueba que un valor esta en la lista a|b. */
static int valor_ok(const char *lista, const char *v) {
    int i = 0, j;
    char it[32];
    if (!lista || !lista[0]) return 1;
    while (lista[i]) {
        j = 0;
        while (lista[i] && lista[i] != '|' && j < 31)
            it[j++] = lista[i++];
        it[j] = 0;
        if (!u_strcmp(it, v)) return 1;
        if (lista[i] == '|') i++;
    }
    return 0;
}

/* Valida params contra el registro: 0 ok, else indice de parametro
   malo en *mal (+motivo: 1 desconocido, 2 valor). */
static int valida_pars(const cmd_t *c, int *mal, int *motivo) {
    int i, j;
    for (i = 0; i < npar; i++) {
        int hay = 0;
        for (j = 0; j < c->npars; j++) {
            if (!u_strcmp(par_nom[i], c->pars[j].nombre)) {
                hay = 1;
                if (!valor_ok(c->pars[j].valores, par_val[i])) {
                    *mal = i;
                    *motivo = 2;
                    return -1;
                }
                break;
            }
        }
        if (!hay) {
            *mal = i;
            *motivo = 1;
            return -1;
        }
    }
    return 0;
}

static int es_si(const char *v) { return !u_strcmp(v, "si"); }

/* ---- ayuda y manual (del registro) ---- */

/* imprime una seccion "Categoria:" con sus comandos. */
static void ayuda_seccion(const char *cat) {
    char b[96];
    int e2 = 0, q = 0, i;
    while (cat[q] && e2 < 90) {
        char ch = cat[q];
        if (!q && ch >= 'a' && ch <= 'z') ch -= 32;
        b[e2++] = ch;
        q++;
    }
    b[e2++] = ':';
    b[e2] = 0;
    pon(b);
    for (i = 0; i < NCMDS; i++) {
        if (!u_strcmp(CMDS[i].categoria, cat)) {
            int t2 = 0, t3 = 0;
            b[t2++] = ' ';
            b[t2++] = ' ';
            while (CMDS[i].nombre[t3] && t2 < 60)
                b[t2++] = CMDS[i].nombre[t3++];
            {
                const char *sep = " - ";
                int s2 = 0, q2 = 0;
                while (sep[s2] && t2 < 60) b[t2++] = sep[s2++];
                while (CMDS[i].breve[q2] && t2 < 94)
                    b[t2++] = CMDS[i].breve[q2++];
            }
            b[t2] = 0;
            pon(b);
        }
    }
}

static void cmd_ayuda(const char *arg) {
    int i;
    if (arg && arg[0]) {
        /* v2.5-ayuda: la categoria manda (un nombre puede ser
           comando y categoria a la vez, como "red"); el comando
           suelto sigue en "manual". */
        char min[32];
        int q = 0;
        while (arg[q] && q < 31) {
            char ch = arg[q];
            if (ch >= 'A' && ch <= 'Z') ch += 32;
            min[q] = ch;
            q++;
        }
        min[q] = 0;
        for (i = 0; i < NCMDS; i++) {
            if (!u_strcmp(CMDS[i].categoria, min)) {
                ayuda_seccion(min);
                return;
            }
        }
        {
            int id = busca_cmd(arg);
            if (id >= 0) {
                pon(CMDS[id].nombre);
                pon(CMDS[id].breve);
                pon("Uso:");
                pon(CMDS[id].uso);
                return;
            }
        }
        {
            char sug[4][32];
            int n = sugiere(arg, sug), k;
            char b[96];
            int t = 0;
            pon("No existe ningun comando ni categoria con ese nombre.");
            if (n) {
                pon("Quisiste decir:");
                for (k = 0; k < n; k++) {
                    t = 0;
                    b[t++] = '-';
                    b[t++] = ' ';
                    {
                        int qq = 0;
                        while (sug[k][qq] && t < 90) b[t++] = sug[k][qq++];
                    }
                    b[t] = 0;
                    pon(b);
                }
            }
            return;
        }
    }
    pon("FACILOS32 - AYUDA GENERAL");
    /* v2.5-ux: secciones por categoria en orden de registro
       (vale para categorias futuras sin tocar este codigo). */
    {
        char cats[12][16];
        int ncat = 0, ci;
        for (i = 0; i < NCMDS && ncat < 12; i++) {
            int j, hay = 0, k = 0;
            while (CMDS[i].categoria[k] && k < 15) {
                cats[ncat][k] = CMDS[i].categoria[k];
                k++;
            }
            cats[ncat][k] = 0;
            for (j = 0; j < ncat; j++) {
                int m = 0, ig = 1;
                while (cats[j][m] || cats[ncat][m]) {
                    if (cats[j][m] != cats[ncat][m]) {
                        ig = 0;
                        break;
                    }
                    m++;
                }
                if (ig) {
                    hay = 1;
                    break;
                }
            }
            if (!hay) ncat++;
        }
        for (ci = 0; ci < ncat; ci++)
            ayuda_seccion(cats[ci]);
    }
    pon("Para saber mas: manual nombre_del_comando");
    pon("Teclas: flechas editan, arriba/abajo historial,");
    pon("  repag/avpag y rueda desplazan la pantalla,");
    pon("  TAB completa (sigue a lo escrito), Ctrl+A/E inicio/fin,");
    pon("  Ctrl+W palabra, Ctrl+U/K borra atras/adelante, Ctrl+L limpia,");
    pon("  Ctrl+C cancela la linea o interrumpe el programa.");
}

static void cmd_manual(const char *arg) {
    int id = busca_cmd(arg), i;
    char b[128];
    int t;
    if (id < 0) {
        char sug[4][32];
        int n = sugiere(arg, sug), k;
        pon("No existe ningun comando con ese nombre.");
        if (n) {
            pon("Quisiste decir:");
            for (k = 0; k < n; k++) {
                t = 0;
                b[t++] = '-';
                b[t++] = ' ';
                {
                    int q = 0;
                    while (sug[k][q] && t < 120) b[t++] = sug[k][q++];
                }
                b[t] = 0;
                pon(b);
            }
        }
        return;
    }
    pon("MANUAL DE FACILOS32");
    pon(CMDS[id].nombre);
    t = 0;
    {
        const char *s = "Categor\xc3" "\xada: ";
        while (*s && t < 120) b[t++] = *s++;
    }
    {
        int q = 0;
        while (CMDS[id].categoria[q] && t < 120)
            b[t++] = CMDS[id].categoria[q++];
    }
    b[t] = 0;
    pon(b);
    pon("Descripci\xc3\xb3n:");
    pon(CMDS[id].detalle);
    pon("Sintaxis:");
    pon(CMDS[id].uso);
    if (CMDS[id].npars) {
        pon("Opciones:");
        for (i = 0; i < CMDS[id].npars; i++) {
            t = 0;
            {
                int q = 0;
                while (CMDS[id].pars[i].nombre[q] && t < 110)
                    b[t++] = CMDS[id].pars[i].nombre[q++];
            }
            {
                const char *s = " (valores: ";
                while (*s && t < 120) b[t++] = *s++;
            }
            {
                int q = 0;
                if (CMDS[id].pars[i].valores[0]) {
                    while (CMDS[id].pars[i].valores[q] && t < 100)
                        b[t++] = CMDS[id].pars[i].valores[q++];
                } else {
                    const char *s = "texto libre";
                    while (*s && t < 100) b[t++] = *s++;
                }
            }
            {
                const char *s = ", por defecto: ";
                while (*s && t < 120) b[t++] = *s++;
            }
            {
                int q = 0;
                while (CMDS[id].pars[i].defecto[q] && t < 120)
                    b[t++] = CMDS[id].pars[i].defecto[q++];
            }
            b[t++] = ')';
            b[t] = 0;
            pon(b);
        }
    } else {
        pon("Sin opciones.");
    }
    pon("Ejemplo:");
    pon(CMDS[id].ejemplo);
}

/* ---- operaciones reales ---- */

/* Construye ruta absoluta: si ya lo es la copia; si no, cuelga de
   la pila (camino actual). */
static void a_absoluta(const char *ruta, char *out) {
    int o = 0, k, j;
    if (ruta[0] == '/') {
        while (ruta[o] && o < 120) {
            out[o] = ruta[o];
            o++;
        }
        out[o] = 0;
        return;
    }
    out[o++] = '/';
    for (k = 0; k < prof && k < 8; k++) {
        j = 0;
        while (pila[k][j] && o < 110) out[o++] = pila[k][j++];
        out[o++] = '/';
    }
    j = 0;
    while (ruta[j] && o < 120) out[o++] = ruta[j++];
    out[o] = 0;
}

/* Ruta absoluta del DIRECTORIO resuelto: entrada cruda + base. */
static void abs_dir_de(const char *entrada, const char *base, char *out) {
    int o = 0;
    a_absoluta(entrada, out);
    if (base[0]) {
        /* quita el ultimo componente */
        int l = u_strlen(out);
        while (l > 1 && out[l - 1] == '/') l--;
        while (l > 0 && out[l - 1] != '/') l--;
        if (l <= 1) {
            out[0] = '/';
            out[1] = 0;
            return;
        }
        out[l - 1] = 0;
    }
    {
        int l = u_strlen(out);
        while (l > 1 && out[l - 1] == '/') l--;
        out[l] = 0;
    }
}

static void op_crear_carpeta(const cmd_t *c) {
    const char *v;
    int padres, dir;
    char base[32];
    if (npos < 1) {
        perr(10, "Falta indicar el nombre de la carpeta.");
        pon("Uso:");
        pon(c->uso);
        pon("Ejemplo:");
        pon(c->ejemplo);
        return;
    }
    v = param_de(c, "crear_padres", 0);
    padres = es_si(v);
    if (padres) {
        /* crea intermedios uno a uno con rutas absolutas */
        char cur[128];
        int i = (pos_arg[0][0] == '/') ? 1 : 0;
        char comp[32];
        if (pos_arg[0][0] == '/') {
            cur[0] = '/';
            cur[1] = 0;
        } else {
            a_absoluta("", cur);
        }
        for (;;) {
            int j = 0, cl;
            while (pos_arg[0][i] == '/') i++;
            if (!pos_arg[0][i]) break;
            while (pos_arg[0][i] && pos_arg[0][i] != '/' && j < 31)
                comp[j++] = pos_arg[0][i++];
            comp[j] = 0;
            if (!u_strcmp(comp, ".")) continue;
            if (!u_strcmp(comp, "..")) {
                perr(11, "crear_padres no sube con ..; indica la ruta.");
                return;
            }
            cl = u_strlen(cur);
            if (cl > 1) {
                cur[cl++] = '/';
                cur[cl] = 0;
            }
            j = 0;
            while (comp[j] && cl < 120) cur[cl++] = comp[j++];
            cur[cl] = 0;
            if (u_dir_crear(cur)) {
                int dd;
                char bs[32];
                if (resuelve(cur, &dd, bs) || bs[0]) {
                    perr(12, "No se pudo crear una intermedia.");
                    return;
                }
            }
        }
        pon("Carpeta creada.");
        return;
    }
    if (resuelve(pos_arg[0], &dir, base)) {
        perr(14, "Ruta no valida.");
        return;
    }
    if (!base[0]) {
        perr(10, "Falta indicar el nombre de la carpeta.");
        return;
    }
    {
        char ruta[128];
        int r, t2 = 0;
        int idx = busca_en(dir, base, &t2);
        if (idx >= 0) {
            perr(15, "Ya existe con ese nombre.");
            return;
        }
        a_absoluta(pos_arg[0], ruta);
        r = u_dir_crear(ruta);
        if (r) perr(17, "No se pudo crear (nombre o disco lleno).");
        else pon("Carpeta creada.");
    }
}

static void op_crear_archivo(const cmd_t *c) {
    char ruta[128];
    int dir, t2 = 0;
    char base[32];
    (void)c;
    if (npos < 1) {
        perr(10, "Falta indicar el nombre del archivo.");
        return;
    }
    if (resuelve(pos_arg[0], &dir, base) || !base[0]) {
        perr(14, "Ruta no valida.");
        return;
    }
    if (busca_en(dir, base, &t2) >= 0) {
        perr(15, "Ya existe con ese nombre.");
        return;
    }
    a_absoluta(pos_arg[0], ruta);
    {
        UFILE *f = u_fopen(ruta, "w");
        if (!f) perr(17, "No se pudo crear (nombre o disco lleno).");
        else {
            u_fclose(f);
            pon("Archivo creado.");
        }
    }
}

static void op_escribir_archivo(const cmd_t *c) {
    /* Lee la linea cruda: "escribir_archivo <ruta> <texto...>" donde
       el texto va tal cual (con espacios, =, comillas). Secuencias:
       \n salta, \\ es \, \" es ", \xHH es el byte HH. */
    char ruta[128];
    char sal[2048];
    int p = 0, o = 0;
    UFILE *f;
    (void)c;
    while (ln_cruda[p] == ' ' || ln_cruda[p] == '\t') p++;
    if (ln_cruda[p] == '"') {
        p++;
        while (ln_cruda[p] && ln_cruda[p] != '"') p++;
        if (ln_cruda[p] == '"') p++;
    } else {
        while (ln_cruda[p] && ln_cruda[p] != ' ' && ln_cruda[p] != '\t')
            p++;
    }
    while (ln_cruda[p] == ' ' || ln_cruda[p] == '\t') p++;
    {
        int q = 0;
        if (ln_cruda[p] == '"') {
            p++;
            while (ln_cruda[p] && ln_cruda[p] != '"' && q < 120) {
                if (ln_cruda[p] == '\\' && ln_cruda[p + 1] == '"') {
                    ruta[q++] = '"';
                    p += 2;
                } else {
                    ruta[q++] = ln_cruda[p++];
                }
            }
            if (ln_cruda[p] == '"') p++;
        } else {
            while (ln_cruda[p] && ln_cruda[p] != ' ' &&
                   ln_cruda[p] != '\t' && q < 120)
                ruta[q++] = ln_cruda[p++];
        }
        ruta[q] = 0;
    }
    while (ln_cruda[p] == ' ' || ln_cruda[p] == '\t') p++;
    if (!ruta[0] || !ln_cruda[p]) {
        perr(10, "Uso: escribir_archivo <ruta> <texto...> (\\n salta).");
        return;
    }
    {
        char nruta[128];
        int q;
        a_absoluta(ruta, nruta);
        for (q = 0; q < 128; q++) ruta[q] = nruta[q];
    }
    /* resto literal con escapes: \n salta, \\ es \, \" es ",
       \xHH es el byte HH. */
    while (ln_cruda[p] && o < 2000) {
        if (ln_cruda[p] == '\\' && ln_cruda[p + 1] == 'n') {
            sal[o++] = '\n';
            p += 2;
        } else if (ln_cruda[p] == '\\' && ln_cruda[p + 1] == '\\') {
            sal[o++] = '\\';
            p += 2;
        } else if (ln_cruda[p] == '\\' && ln_cruda[p + 1] == '"') {
            sal[o++] = '"';
            p += 2;
        } else if (ln_cruda[p] == '\\' &&
                   (ln_cruda[p + 1] == 'x' ||
                    ln_cruda[p + 1] == 'X')) {
            int h1 = ln_cruda[p + 2], h2 = ln_cruda[p + 3];
            int d1 = h1 >= '0' && h1 <= '9' ? h1 - '0'
                     : h1 >= 'a' && h1 <= 'f' ? h1 - 'a' + 10
                     : h1 >= 'A' && h1 <= 'F' ? h1 - 'A' + 10 : -1;
            int d2 = h2 >= '0' && h2 <= '9' ? h2 - '0'
                     : h2 >= 'a' && h2 <= 'f' ? h2 - 'a' + 10
                     : h2 >= 'A' && h2 <= 'F' ? h2 - 'A' + 10 : -1;
            if (d1 < 0 || d2 < 0) {
                sal[o++] = ln_cruda[p++];
            } else {
                sal[o++] = (char)(d1 * 16 + d2);
                p += 4;
            }
        } else {
            sal[o++] = ln_cruda[p++];
        }
    }
    if (o > 0 && sal[o - 1] != '\n' && o < 2000) sal[o++] = '\n';
    sal[o] = 0;
    f = u_fopen(ruta, "w");
    if (!f) {
        perr(17, "No se pudo escribir (nombre o disco lleno).");
        return;
    }
    u_fwrite(sal, o, f);
    u_fclose(f);
    pon("Archivo escrito.");
}

static void op_eliminar(const cmd_t *c, int quiere_dir) {
    int dir, t2 = 0, idx;
    char base[32];
    char ruta[128];
    (void)c;
    if (npos < 1) {
        perr(10, "Falta indicar el nombre.");
        return;
    }
    if (resuelve(pos_arg[0], &dir, base) || !base[0]) {
        perr(14, "Ruta no valida.");
        return;
    }
    idx = busca_en(dir, base, &t2);
    if (idx < 0) {
        perr(20, "No existe con ese nombre.");
        return;
    }
    if (quiere_dir && t2 != 1) {
        perr(21, "No es una carpeta (es un archivo).");
        return;
    }
    if (!quiere_dir && t2 != 2) {
        perr(22, "No es un archivo (es una carpeta).");
        return;
    }
    a_absoluta(pos_arg[0], ruta);
    {
        int r = u_remove(ruta);
        if (r == -2) perr(23, "La carpeta no esta vacia.");
        else if (r) perr(24, "No se pudo eliminar.");
        else pon(quiere_dir ? "Carpeta eliminada." : "Archivo eliminado.");
    }
}

static int vuelca_lista(int dir, char nombres[64][33], int tipos[64]) {
    int n = 0, k = 0, nn = 0;
    udir_t d;
    while (nn < 64 && lista_hijo(dir, k, &d) >= 0) {
        int q = 0;
        while (d.nombre[q] && q < 32) {
            nombres[nn][q] = d.nombre[q];
            q++;
        }
        nombres[nn][q] = 0;
        tipos[nn] = d.tipo;
        nn++;
        k++;
        if (k > 200) break;
    }
    return nn;
}

static void op_listar(const cmd_t *c) {
    const char *fmt, *ord;
    int dir = cwd_idx;
    char nombres[64][33];
    int tipos[64];
    int nn, i, j;
    fmt = param_de(c, "formato", 0);
    ord = param_de(c, "orden", 0);
    if (npos >= 1) {
        char base[32];
        int dd, t2 = 0, idx;
        if (resuelve(pos_arg[0], &dd, base)) {
            perr(14, "Ruta no valida.");
            return;
        }
        if (!base[0]) {
            dir = dd;
        } else {
            idx = busca_en(dd, base, &t2);
            if (idx < 0 || t2 != 1) {
                perr(20, "No existe esa carpeta.");
                return;
            }
            dir = idx;
        }
    }
    nn = vuelca_lista(dir, nombres, tipos);
    /* camino absoluto del dir listado (para tamanos reales) */
    if (npos >= 1) {
        char bb[32];
        int ddi;
        if (!resuelve(pos_arg[0], &ddi, bb)) abs_dir_de(pos_arg[0], bb, list_dirpath);
        else {
            list_dirpath[0] = '/';
            list_dirpath[1] = 0;
        }
    } else {
        int k, t = 1;
        list_dirpath[0] = '/';
        for (k = 0; k < prof && k < 8; k++) {
            int q = 0;
            while (pila[k][q] && t < 110) list_dirpath[t++] = pila[k][q++];
            list_dirpath[t++] = '/';
        }
        list_dirpath[t] = 0;
    }
    /* ordena (burbuja, max 64): real */
    for (i = 0; i < nn; i++) {
        for (j = i + 1; j < nn; j++) {
            int sw = 0;
            if (!u_strcmp(ord, "tipo")) {
                if (tipos[j] < tipos[i]) sw = 1;
                else if (tipos[j] == tipos[i] &&
                         u_strcmp(nombres[j], nombres[i]) < 0)
                    sw = 1;
            } else {
                if (u_strcmp(nombres[j], nombres[i]) < 0) sw = 1;
            }
            if (sw) {
                char tn[33];
                int tt;
                u_strcpy(tn, nombres[i]);
                u_strcpy(nombres[i], nombres[j]);
                u_strcpy(nombres[j], tn);
                tt = tipos[i];
                tipos[i] = tipos[j];
                tipos[j] = tt;
            }
        }
    }
    if (!nn) {
        pon("(vacia)");
        return;
    }
    for (i = 0; i < nn; i++) {
        if (!u_strcmp(fmt, "detallado")) {
            char b[96];
            int t = 0, q = 0;
            b[t++] = tipos[i] == 1 ? 'D' : tipos[i] == 3 ? 'C' : 'F';
            b[t++] = ' ';
            while (nombres[i][q] && t < 60) b[t++] = nombres[i][q++];
            if (tipos[i] == 2) {
                char nb[12];
                char ruta[128];
                int t9 = 0, w9 = 0;
                b[t++] = ' ';
                b[t++] = '(';
                while (list_dirpath[t9] && t9 < 110) {
                    ruta[t9] = list_dirpath[t9];
                    t9++;
                }
                if (t9 > 1) ruta[t9++] = '/';
                while (nombres[i][w9] && t9 < 126) {
                    ruta[t9] = nombres[i][w9];
                    w9++;
                }
                ruta[t9] = 0;
                {
                    UFILE *ff = u_fopen(ruta, "r");
                    if (ff) {
                        u_itoa(u_fsize(ff), nb);
                        u_fclose(ff);
                    } else {
                        u_itoa(0, nb);
                    }
                }
                {
                    int q2 = 0;
                    while (nb[q2] && t < 90) b[t++] = nb[q2++];
                }
                b[t++] = ')';
            }
            b[t] = 0;
            pon(b);
        } else {
            pon(nombres[i]);
        }
    }
}

/* Sube desde idx hasta la raiz devolviendo la pila de nombres.
   0 ok (prof_out = profundidad). */
static int nombres_hasta(int idx, char pila_out[8][32], int *prof_out) {
    int rev[8], rn = 0, cur = idx, k;
    while (cur != 0 && rn < 8) {
        int p, fnd = -1, n2;
        udir_t d2;
        for (p = 0; p < 64 && fnd < 0; p++) {
            n2 = 0;
            while (lista_hijo(p, n2, &d2) >= 0) {
                if (d2.idx == cur) {
                    fnd = p;
                    break;
                }
                n2++;
                if (n2 > 200) break;
            }
        }
        if (fnd < 0) return -1;
        rev[rn++] = cur;
        cur = fnd;
    }
    if (cur != 0) return -1;
    for (k = 0; k < rn; k++) {
        int want = rev[rn - 1 - k], p, fnd = 0, n2;
        udir_t d2;
        int padre = (k == 0) ? 0 : rev[rn - k];
        n2 = 0;
        while (lista_hijo(padre, n2, &d2) >= 0) {
            if (d2.idx == want) {
                int w = 0;
                while (d2.nombre[w] && w < 31) {
                    pila_out[k][w] = d2.nombre[w];
                    w++;
                }
                pila_out[k][w] = 0;
                fnd = 1;
                break;
            }
            n2++;
            if (n2 > 200) break;
        }
        if (!fnd) return -1;
    }
    *prof_out = rn;
    return 0;
}

/* ruta actual en b ("/" en la raiz). */
static void ruta_actual(char *b, int max) {
    int t = 0, k;
    if (!b || max < 2) return;
    b[t++] = '/';
    for (k = 0; k < prof && k < 8 && t < max - 1; k++) {
        int q = 0;
        if (k) {
            if (t < max - 1) b[t++] = '/';
        }
        while (pila[k][q] && t < max - 1) b[t++] = pila[k][q++];
    }
    b[t] = 0;
}

/* prompt en b ("FacilOS32> " en /, "FacilOS32/ruta> " dentro).
   Recorta la ruta por la izquierda si no cabe (max 40). Devuelve
   los bytes escritos (el dibujo cuenta por bytes). */
static int prompt(char *b, int max) {
    char r[128];
    int p = 0, n = 0, i = 0;
    const char *s = "FacilOS32";
    if (!b || max < 14) return 0;
    while (s[n] && p < max - 1) b[p++] = s[n++];
    ruta_actual(r, (int)sizeof(r));
    if (r[1]) {   /* fuera de /: anexa la ruta */
        while (r[i] && p < max - 1) b[p++] = r[i++];
        n = p - 9;   /* 9 = "FacilOS32" */
        if (n > 40) {
            int ini = 9 + n - 37, t = 12;
            while (ini < p && (b[ini] & 0xC0) == 0x80) ini++;
            b[9] = '.';
            b[10] = '.';
            b[11] = '.';
            while (ini < p && t < max - 1) b[t++] = b[ini++];
            p = t;
        }
    }
    if (p < max - 1) b[p++] = '>';
    if (p < max - 1) b[p++] = ' ';
    b[p] = 0;
    return p;
}

/* adopta el directorio dir como actual (pila y cwd). */
static void adopta_dir(int dir) {
    if (dir == 0) {
        prof = 0;
        cwd_idx = 0;
        pon("Estas en /.");
    } else {
        char npila[8][32];
        int nprof = 0, k;
        if (nombres_hasta(dir, npila, &nprof)) {
            perr(14, "Ruta no valida.");
            return;
        }
        for (k = 0; k < nprof; k++) {
            int q = 0;
            while (npila[k][q] && q < 31) {
                pila[k][q] = npila[k][q];
                q++;
            }
            pila[k][q] = 0;
        }
        prof = nprof;
        cwd_idx = dir;
        op_ruta(0);
    }
}

static void op_entrar(const cmd_t *c) {
    int dir;
    char base[32];
    (void)c;
    if (npos < 1) {
        perr(10, "Falta indicar la carpeta.");
        return;
    }
    if (resuelve(pos_arg[0], &dir, base)) {
        perr(14, "Ruta no valida.");
        return;
    }
    if (!base[0]) {
        /* es un directorio ya (acaba en / o es ..): adopta */
        adopta_dir(dir);
        return;
    }
    {
        int t2 = 0;
        int idx = busca_en(dir, base, &t2);
        if (idx < 0 || t2 != 1) {
            perr(20, "No existe esa carpeta.");
            return;
        }
        if (prof >= 8) {
            perr(25, "Demasiada profundidad (m\xc3\xa1ximo 8).");
            return;
        }
        {
            int q = 0;
            while (base[q] && q < 31) {
                pila[prof][q] = base[q];
                q++;
            }
            pila[prof][q] = 0;
            prof++;
        }
        cwd_idx = idx;
    }
}

/* editar_archivo: abre el editor grafico con la ruta absoluta.
   Sin modal (ventana propia, como desde el explorador); bloquea
   hasta cerrar el editor. Si no existe, el editor lo crea. */
static void op_editar(ug_win_t *v, const cmd_t *c) {
    char ruta[128], args[160], nb[12];
    int t = 0, q = 0, rc;
    (void)c;
    if (npos < 1) {
        perr(10, "Falta indicar el archivo.");
        return;
    }
    if (npos > 1) {
        perr(10, "Uso: editar_archivo \"nombre\".");
        return;
    }
    a_absoluta(pos_arg[0], ruta);
    u_itoa(v->srv, nb);
    while (nb[q] && t < 150) args[t++] = nb[q++];
    args[t++] = ' ';
    q = 0;
    while (ruta[q] && t < 158) args[t++] = ruta[q++];
    args[t] = 0;
    rc = u_ejecutar("editor", args);
    if (rc == -100 || rc == -101)
        perr(33, "Sin editor en disco.");
    else
        pon("Editor cerrado.");
}

static void op_ruta(const cmd_t *c) {
    char b[128];
    (void)c;
    ruta_actual(b, (int)sizeof(b));
    pon(b);
}

/* salir_carpeta: sube un nivel (equivale a entrar en ..). */
static void op_salir(const cmd_t *c) {
    int dir;
    char base[32];
    (void)c;
    if (prof <= 0) {
        pon("Ya estas en /.");
        return;
    }
    if (resuelve("..", &dir, base)) {
        perr(14, "Ruta no valida.");
        return;
    }
    adopta_dir(dir);
}

/* arbol estilo tree(1): trazos CP437 en bruto (el nucleo los
   pinta directos; UTF-8 valido nunca los combina porque tras un
   trazo solo vienen ' ', otro trazo o texto ASCII de nombre).
   "mask" marca con un bit los niveles con barra viva. */
static void op_arbol_rec(int dir, int nivel, unsigned mask,
                          int *nd, int *nf) {
    udir_t d;
    int n = 0, tot = 0;
    char b[96];
    int k;
    if (nivel > 8) return;
    while (tot < 200 && lista_hijo(dir, tot, &d) >= 0) tot++;
    while (n < tot && lista_hijo(dir, n, &d) >= 0) {
        int t = 0, j, ultimo = (n == tot - 1);
        for (k = 0; k < nivel && t < 60; k++) {
            if (mask & (1u << k)) {
                b[t++] = (char)0xB3;   /* │ */
                b[t++] = ' ';
                b[t++] = ' ';
                b[t++] = ' ';
            } else {
                b[t++] = ' ';
                b[t++] = ' ';
                b[t++] = ' ';
                b[t++] = ' ';
            }
        }
        if (t + 4 < 90) {
            b[t++] = ultimo ? (char)0xC0 : (char)0xC3;  /* └ ├ */
            b[t++] = (char)0xC4;   /* ─ */
            b[t++] = (char)0xC4;   /* ─ */
            b[t++] = ' ';
        }
        if (d.tipo == 1) {
            for (j = 0; d.nombre[j] && t < 90; j++)
                b[t++] = d.nombre[j];
            b[t++] = '/';
            b[t] = 0;
            pon(b);
            (*nd)++;
            op_arbol_rec(d.idx, nivel + 1,
                         ultimo ? mask : mask | (1u << nivel),
                         nd, nf);
        } else {
            for (j = 0; d.nombre[j] && t < 92; j++)
                b[t++] = d.nombre[j];
            b[t] = 0;
            pon(b);
            (*nf)++;
        }
        n++;
    }
}

static void op_arbol(const cmd_t *c) {
    int dir = cwd_idx, nd = 0, nf = 0;
    char b[64], nb[12];
    int t = 0, q = 0;
    (void)c;
    if (npos >= 1) {
        char base[32];
        int dd, t2 = 0, idx;
        if (resuelve(pos_arg[0], &dd, base)) {
            perr(14, "Ruta no valida.");
            return;
        }
        if (!base[0]) {
            dir = dd;
        } else {
            idx = busca_en(dd, base, &t2);
            if (idx < 0 || t2 != 1) {
                perr(20, "No existe esa carpeta.");
                return;
            }
            dir = idx;
        }
    }
    op_arbol_rec(dir, 0, 0, &nd, &nf);
    u_itoa(nd, nb);
    while (nb[q] && t < 40) b[t++] = nb[q++];
    {
        const char *s = " carpetas, ";
        while (*s && t < 60) b[t++] = *s++;
    }
    q = 0;
    u_itoa(nf, nb);
    while (nb[q] && t < 70) b[t++] = nb[q++];
    {
        const char *s = " archivos.";
        while (*s && t < 84) b[t++] = *s++;
    }
    b[t] = 0;
    pon(b);
}

static void op_ver(const cmd_t *c) {
    int dir, t2 = 0, idx;
    char base[32];
    char ruta[128];
    UFILE *f;
    char b[128];
    int n, total = 0;
    (void)c;
    if (npos < 1) {
        perr(10, "Falta indicar el archivo.");
        return;
    }
    if (resuelve(pos_arg[0], &dir, base) || !base[0]) {
        perr(14, "Ruta no valida.");
        return;
    }
    idx = busca_en(dir, base, &t2);
    if (idx < 0 || t2 != 2) {
        perr(20, "No existe ese archivo.");
        return;
    }
    a_absoluta(pos_arg[0], ruta);
    f = u_fopen(ruta, "r");
    if (!f) {
        perr(24, "No se pudo abrir.");
        return;
    }
    while (total < 6000 && (n = u_fread(b, 100, f)) > 0) {
        int i = 0;
        while (i < n && total < 6000) {
            char ln[100];
            int k = 0;
            while (i < n && b[i] != '\n' && k < NCOL - 1) ln[k++] = b[i++];
            ln[k] = 0;
            pon(ln);
            if (i < n && b[i] == '\n') i++;
            total += k + 1;
        }
    }
    u_fclose(f);
}

static void op_copiar(const cmd_t *c) {
    const char *sb, *vf;
    int sob, ver;
    int ddir, dt2 = 0, didx;
    char dbase[32];
    int sdir, st2 = 0, sidx;
    char sbase[32];
    char sruta[128], druta[128];
    UFILE *fo, *fd;
    char buf[256];
    int n, mal = 0;
    unsigned sum1 = 0, sum2 = 0;
    if (npos < 2) {
        perr(10, "Faltan origen y destino.");
        pon("Uso:");
        pon(c->uso);
        return;
    }
    sb = param_de(c, "sobrescribir", 0);
    vf = param_de(c, "verificar", 0);
    sob = es_si(sb);
    ver = es_si(vf);
    if (resuelve(pos_arg[0], &sdir, sbase) || !sbase[0]) {
        perr(14, "Origen no valido.");
        return;
    }
    sidx = busca_en(sdir, sbase, &st2);
    if (sidx < 0 || st2 != 2) {
        perr(20, "No existe ese archivo de origen.");
        return;
    }
    if (resuelve(pos_arg[1], &ddir, dbase)) {
        perr(14, "Destino no valido.");
        return;
    }
    if (!dbase[0]) {
        /* destino es carpeta: conserva nombre */
        int q = 0;
        while (sbase[q] && q < 31) {
            dbase[q] = sbase[q];
            q++;
        }
        dbase[q] = 0;
    } else {
        didx = busca_en(ddir, dbase, &dt2);
        if (didx >= 0 && dt2 == 1) {
            /* destino es carpeta escrita sin /: entra */
            int q = 0;
            ddir = didx;
            while (sbase[q] && q < 31) {
                dbase[q] = sbase[q];
                q++;
            }
            dbase[q] = 0;
            didx = -1;
        }
        if (didx >= 0 && !sob) {
            perr(15, "El destino ya existe (usa sobrescribir=si).");
            return;
        }
    }
    a_absoluta(pos_arg[0], sruta);
    /* destino: si es carpeta existente, conserva el nombre */
    a_absoluta(pos_arg[1], druta);
    if (!dbase[0] || (didx >= 0 && dt2 == 1)) {
        int l = u_strlen(druta), w = 0;
        while (l > 1 && druta[l - 1] == '/') l--;
        if (druta[l - 1] != '/') druta[l++] = '/';
        while (sbase[w] && l < 120) druta[l++] = sbase[w++];
        druta[l] = 0;
    }
    fo = u_fopen(sruta, "r");
    if (!fo) {
        perr(24, "No se pudo abrir el origen.");
        return;
    }
    fd = u_fopen(druta, "w");
    if (!fd) {
        u_fclose(fo);
        perr(17, "No se pudo crear el destino.");
        return;
    }
    while (!mal && (n = u_fread(buf, sizeof(buf), fo)) > 0) {
        int i;
        for (i = 0; i < n; i++) sum1 += (unsigned char)buf[i];
        if (u_fwrite(buf, n, fd) != n) mal = 1;
    }
    u_fclose(fo);
    u_fclose(fd);
    if (mal) {
        u_remove(druta);
        perr(24, "Error al copiar.");
        return;
    }
    if (ver) {
        UFILE *fv = u_fopen(druta, "r");
        if (!fv) {
            perr(24, "No se pudo verificar.");
            return;
        }
        while ((n = u_fread(buf, sizeof(buf), fv)) > 0) {
            int i;
            for (i = 0; i < n; i++) sum2 += (unsigned char)buf[i];
        }
        u_fclose(fv);
        if (sum1 != sum2) {
            perr(26, "La copia no coincide (sumas distintas).");
            return;
        }
    }
    pon("Archivo copiado.");
}

static void op_mover(const cmd_t *c) {
    int sdir, st2 = 0, ddir, dt2 = 0, didx;
    char sbase[32], dbase[32];
    char sruta[128], druta[128];
    (void)c;
    if (npos < 2) {
        perr(10, "Faltan origen y destino.");
        return;
    }
    if (resuelve(pos_arg[0], &sdir, sbase) || !sbase[0]) {
        perr(14, "Origen no valido.");
        return;
    }
    if (busca_en(sdir, sbase, &st2) < 0) {
        perr(20, "No existe ese origen.");
        return;
    }
    if (resuelve(pos_arg[1], &ddir, dbase)) {
        perr(14, "Destino no valido.");
        return;
    }
    if (!dbase[0]) {
        int q = 0;
        while (sbase[q] && q < 31) {
            dbase[q] = sbase[q];
            q++;
        }
        dbase[q] = 0;
    } else {
        didx = busca_en(ddir, dbase, &dt2);
        if (didx >= 0 && dt2 == 1) {
            int q = 0;
            ddir = didx;
            while (sbase[q] && q < 31) {
                dbase[q] = sbase[q];
                q++;
            }
            dbase[q] = 0;
            didx = -1;
        }
    }
    a_absoluta(pos_arg[0], sruta);
    if (ddir == sdir) {
        int r = u_renombrar(sruta, dbase);
        if (r == -2) perr(15, "Ya existe con ese nombre.");
        else if (r) perr(24, "No se pudo mover.");
        else pon("Movido.");
        return;
    }
    /* otra carpeta: copiar y eliminar (no sobrescribe) */
    {
        char dd2[128];
        abs_dir_de(pos_arg[1], dbase, dd2);
        {
            int w = 0;
            char dst[128];
            int k = 0;
            while (dd2[k] && k < 110) {
                dst[k] = dd2[k];
                k++;
            }
            if (k > 1) dst[k++] = '/';
            while (dbase[w] && k < 126) dst[k++] = dbase[w++];
            dst[k] = 0;
            {
                UFILE *fo = u_fopen(sruta, "r");
                UFILE *fd;
                char buf[256];
                int n, mal = 0;
                if (!fo) {
                    perr(24, "No se pudo abrir el origen.");
                    return;
                }
                /* no sobrescribe: comprueba */
                {
                    UFILE *fx = u_fopen(dst, "r");
                    if (fx) {
                        u_fclose(fx);
                        u_fclose(fo);
                        perr(15, "El destino ya existe.");
                        return;
                    }
                }
                fd = u_fopen(dst, "w");
                if (!fd) {
                    u_fclose(fo);
                    perr(17, "No se pudo crear el destino.");
                    return;
                }
                while (!mal && (n = u_fread(buf, sizeof(buf), fo)) > 0) {
                    if (u_fwrite(buf, n, fd) != n) mal = 1;
                }
                u_fclose(fo);
                u_fclose(fd);
                if (mal) {
                    u_remove(dst);
                    perr(24, "Error al mover.");
                    return;
                }
                if (u_remove(sruta)) {
                    perr(24, "Copiado pero no se pudo borrar el origen.");
                    return;
                }
                pon("Movido.");
            }
        }
    }
}

static void op_renombrar(const cmd_t *c) {
    int dir;
    char base[32], nuevo[32];
    char ruta[128];
    int t2 = 0;
    (void)c;
    if (npos < 2) {
        perr(10, "Faltan el nombre actual y el nuevo.");
        return;
    }
    if (resuelve(pos_arg[0], &dir, base) || !base[0]) {
        perr(14, "Ruta no valida.");
        return;
    }
    {
        int q = 0;
        while (pos_arg[1][q] && pos_arg[1][q] != '/' && q < 31) {
            nuevo[q] = pos_arg[1][q];
            q++;
        }
        nuevo[q] = 0;
        if (pos_arg[1][q]) {
            perr(27, "El nuevo nombre no lleva ruta (misma carpeta).");
            return;
        }
    }
    if (busca_en(dir, base, &t2) < 0) {
        perr(20, "No existe con ese nombre.");
        return;
    }
    a_absoluta(pos_arg[0], ruta);
    {
        int r = u_renombrar(ruta, nuevo);
        if (r == -2) perr(15, "Ya existe con ese nombre.");
        else if (r) perr(24, "No se pudo cambiar el nombre.");
        else pon("Nombre cambiado.");
    }
}

static void op_limpiar(const cmd_t *c) {
    (void)c;
    nlin = 0;
}

/* v2.5: salir del escritorio a la shell de texto, solo a peticion
 * expresa (ESC ya no termina el servidor). La shell de texto
 * recupera el escritorio con el comando escritorio. */
static void op_consola(ug_win_t *v, const cmd_t *c) {
    (void)c;
    pon("Saliendo del escritorio a la shell de texto...");
    pon("Para volver al escritorio, escribe: escritorio");
    if (v && v->srv > 0) u_ipc_enviar(v->srv, "SALIR", 6);
}

static void op_info(const cmd_t *c, ug_win_t *v) {
    unsigned int m[8];
    char b[80];
    int t = 0, q;
    char nb[12];
    uproc_t ps[24];
    int n, i, vivos = 0;
    (void)c;
    if (u_info_memoria2(m)) {
        perr(30, "No se pudo leer la memoria.");
    } else {
        const char *s = "memoria libres=";
        while (*s && t < 70) b[t++] = *s++;
        u_itoa((int)m[0], nb);
        q = 0;
        while (nb[q] && t < 70) b[t++] = nb[q++];
        b[t] = 0;
        pon(b);
    }
    n = u_listar(ps, 24);
    if (n >= 0) {
        for (i = 0; i < n; i++) {
            if (ps[i].estado != 4) vivos++;
        }
        {
            const char *s = "procesos=";
            t = 0;
            while (*s && t < 70) b[t++] = *s++;
            u_itoa(vivos, nb);
            q = 0;
            while (nb[q] && t < 70) b[t++] = nb[q++];
            b[t] = 0;
            pon(b);
        }
    }
    {
        const char *s = "ventana=";
        t = 0;
        while (*s && t < 70) b[t++] = *s++;
        u_itoa(v->w, nb);
        q = 0;
        while (nb[q] && t < 70) b[t++] = nb[q++];
        b[t++] = 'x';
        u_itoa(v->h, nb);
        q = 0;
        while (nb[q] && t < 70) b[t++] = nb[q++];
        b[t] = 0;
        pon(b);
    }
}

static void op_fecha(const cmd_t *c) {
    unsigned int v[6];
    char b[32];
    int t = 0;
    (void)c;
    if (u_reloj(v)) {
        perr(31, "No se pudo leer el reloj.");
        return;
    }
    dos2(b, &t, v[2]);
    b[t++] = '/';
    dos2(b, &t, v[1]);
    b[t++] = '/';
    {
        char nb[12];
        unsigned yr = v[0] < 100 ? v[0] + 2000 : v[0] % 10000;
        u_itoa((int)yr, nb);
        {
            int k = 0;
            while (k < 4 - (int)u_strlen(nb) && t < 28) {
                b[t++] = '0';
                k++;
            }
            k = 0;
            while (nb[k] && t < 28) b[t++] = nb[k++];
        }
    }
    b[t] = 0;
    pon(b);
}

static void op_hora(const cmd_t *c) {
    unsigned int v[6];
    char b[16];
    int t = 0;
    (void)c;
    if (u_reloj(v)) {
        perr(31, "No se pudo leer el reloj.");
        return;
    }
    dos2(b, &t, v[3]);
    b[t++] = ':';
    dos2(b, &t, v[4]);
    b[t++] = ':';
    dos2(b, &t, v[5]);
    b[t] = 0;
    pon(b);
}

static void op_teclado(const cmd_t *c) {
    int id;
    (void)c;
    if (npos < 1) {
        id = sys_teclado_dist(0, 0);
        if (id == 2) pon("Teclado actual: catalan.");
        else if (id == 1) pon("Teclado actual: espanol.");
        else pon("Teclado actual: americano.");
        return;
    }
    if (!u_strcmp(pos_arg[0], "es")) id = 1;
    else if (!u_strcmp(pos_arg[0], "ca")) id = 2;
    else if (!u_strcmp(pos_arg[0], "us")) id = 0;
    else {
        perr(32, "Distribucion desconocida (es, ca, us).");
        return;
    }
    if (sys_teclado_dist(1, id)) perr(24, "No se pudo cambiar.");
    else pon("Distribucion cambiada.");
}

static void op_historial(const cmd_t *c) {
    int i;
    (void)c;
    for (i = 0; i < nhist; i++) {
        char b[300];
        int t = 0, q = 0;
        char nb[12];
        u_itoa(i + 1, nb);
        while (nb[q] && t < 280) b[t++] = nb[q++];
        b[t++] = ' ';
        b[t++] = ' ';
        q = 0;
        while (hist[i][q] && t < 290) b[t++] = hist[i][q++];
        b[t] = 0;
        pon(b);
    }
    if (!nhist) pon("(vacio)");
}

static void op_eco(const cmd_t *c) {
    char b[400];
    int t = 0, i;
    (void)c;
    for (i = 0; i < npos; i++) {
        int q = 0;
        if (i) b[t++] = ' ';
        while (pos_arg[i][q] && t < 390) b[t++] = pos_arg[i][q++];
    }
    b[t] = 0;
    pon(b);
}

static void op_procesos(const cmd_t *c) {
    uproc_t ps[24];
    int n, i;
    char b[80], nb[12];
    int t, q;
    (void)c;
    n = u_listar(ps, 24);
    if (n < 0) { perr(33, "No se pudo listar procesos."); return; }
    pon(" pid  estado      rc  marcos  nombre");
    for (i = 0; i < n; i++) {
        const char *e;
        t = 0;
        b[t++] = ' ';
        u_itoa(ps[i].pid, nb);
        q = 0;
        while (nb[q] && t < 70) b[t++] = nb[q++];
        b[t++] = ' ';
        b[t++] = ' ';
        e = u_estado_nombre(ps[i].estado);
        q = 0;
        while (e[q] && t < 70) b[t++] = e[q++];
        b[t++] = ' ';
        b[t++] = ' ';
        u_itoa(ps[i].rc, nb);
        q = 0;
        while (nb[q] && t < 70) b[t++] = nb[q++];
        b[t++] = ' ';
        b[t++] = ' ';
        u_itoa(ps[i].marcos, nb);
        q = 0;
        while (nb[q] && t < 70) b[t++] = nb[q++];
        b[t++] = ' ';
        b[t++] = ' ';
        q = 0;
        while (ps[i].nombre[q] && t < 78) b[t++] = ps[i].nombre[q++];
        b[t] = 0;
        pon(b);
    }
    {
        t = 0;
        {
            const char *s = "yo soy pid ";
            while (*s && t < 60) b[t++] = *s++;
        }
        u_itoa(u_mi_pid(), nb);
        q = 0;
        while (nb[q] && t < 70) b[t++] = nb[q++];
        b[t] = 0;
        pon(b);
    }
}

static void op_memoria(const cmd_t *c) {
    unsigned int m[5];
    char b[80], nb[12];
    int t = 0, q;
    (void)c;
    if (u_info_memoria(m)) {
        perr(30, "No se pudo leer la memoria.");
        return;
    }
    {
        const char *s = "marcos totales=";
        while (*s && t < 60) b[t++] = *s++;
    }
    u_itoa((int)m[0], nb);
    q = 0;
    while (nb[q] && t < 70) b[t++] = nb[q++];
    b[t] = 0;
    pon(b);
    t = 0;
    {
        const char *s = "marcos libres=";
        while (*s && t < 60) b[t++] = *s++;
    }
    u_itoa((int)m[1], nb);
    q = 0;
    while (nb[q] && t < 70) b[t++] = nb[q++];
    b[t] = 0;
    pon(b);
    t = 0;
    {
        const char *s = "marcos usados=";
        while (*s && t < 60) b[t++] = *s++;
    }
    u_itoa((int)m[2], nb);
    q = 0;
    while (nb[q] && t < 70) b[t++] = nb[q++];
    b[t] = 0;
    pon(b);
    t = 0;
    {
        const char *s = "RAM util=";
        while (*s && t < 60) b[t++] = *s++;
    }
    u_itoa((int)(m[3] / 1024), nb);
    q = 0;
    while (nb[q] && t < 70) b[t++] = nb[q++];
    {
        const char *s = " KB E820=";
        while (*s && t < 70) b[t++] = *s++;
    }
    u_itoa((int)m[4], nb);
    q = 0;
    while (nb[q] && t < 70) b[t++] = nb[q++];
    b[t] = 0;
    pon(b);
}

static void op_mostrar_video(const cmd_t *c) {
    unsigned int v[4];
    char b[64], nb[16];
    int t = 0, q = 0, i;
    (void)c;
    for (i = 0; i < 4; i++) v[i] = 0;
    if (u_video_info(v)) {
        perr(24, "No se pudo leer el modo.");
        return;
    }
    {
        const char *s = "pantalla: ";
        while (*s && t < 50) b[t++] = *s++;
    }
    u_itoa((int)v[0], nb);
    while (nb[q] && t < 54) b[t++] = nb[q++];
    b[t++] = 'x';
    q = 0;
    u_itoa((int)v[1], nb);
    while (nb[q] && t < 58) b[t++] = nb[q++];
    b[t++] = 'x';
    q = 0;
    u_itoa((int)v[3], nb);
    while (nb[q] && t < 62) b[t++] = nb[q++];
    {
        const char *s = ", paso ";
        while (*s && t < 70) b[t++] = *s++;
    }
    q = 0;
    u_itoa((int)v[2], nb);
    while (nb[q] && t < 80) b[t++] = nb[q++];
    b[t] = 0;
    pon(b);
}

static void op_esperar(const cmd_t *c) {
    int ms;
    (void)c;
    ms = u_atoi(pos_arg[0]);
    if (ms < 0 || ms > 10000) {
        perr(48, "Espera de 0 a 10000 ms.");
        return;
    }
    u_dormir(ms);
}

/* v2.5-disco: formatear pide "si" explicito (destruye TODO).
   Tras formatear, la carpeta actual vuelve a /. */
static void op_formatear(const cmd_t *c) {
    int rc;
    (void)c;
    if (npos < 1 || u_strcmp(pos_arg[0], "si")) {
        perr(10, "Esto borra TODO el disco. Repite: formatear si");
        return;
    }
    rc = u_formatear_disco();
    if (rc == -10) {
        perr(14, "Sin disco de datos.");
        return;
    }
    if (rc) {
        perr(33, "No se pudo formatear.");
        return;
    }
    prof = 0;
    cwd_idx = 0;
    pon("Disco formateado (vacio).");
}

static void op_verificar(const cmd_t *c) {
    int rc;
    (void)c;
    rc = u_verificar_disco();
    if (!rc) {
        pon("Disco verificado: firma, tabla y datos correctos.");
        return;
    }
    if (rc == -10) perr(14, "Sin disco de datos.");
    else if (rc == -2) perr(14, "Sin firma FACILOS2 (sin formatear).");
    else if (rc == -3) perr(14, "Version no soportada.");
    else if (rc == -4) perr(14, "Checksum distinto (disco corrupto).");
    else if (rc == -5) perr(14, "Raiz danada.");
    else if (rc == -6) perr(14, "Tramos danados.");
    else if (rc == -12) perr(33, "Fallo al leer el disco.");
    else perr(33, "No se pudo verificar.");
}

static void op_repetir(const cmd_t *c) {
    int n, i;
    char sub[NENTB + 1];
    int t = 0;
    (void)c;
    n = u_atoi(pos_arg[0]);
    if (n < 1 || n > 100) {
        perr(48, "Repite de 1 a 100 veces.");
        return;
    }
    for (i = 1; i < npos; i++) {
        int q = 0, j, esp = 0;
        if (t) sub[t++] = ' ';
        for (j = 0; pos_arg[i][j]; j++) {
            if (pos_arg[i][j] == ' ') { esp = 1; break; }
        }
        if (esp && t < NENTB) sub[t++] = '"';
        while (pos_arg[i][q] && t < NENTB) sub[t++] = pos_arg[i][q++];
        if (esp && t < NENTB) sub[t++] = '"';
    }
    sub[t] = 0;
    {
        /* sin anidar repetir/salir dentro de repetir */
        char nm[32];
        int w = 0, k = 0;
        while (sub[k] == ' ') k++;
        while (sub[k] && sub[k] != ' ' && w < 31) nm[w++] = sub[k++];
        nm[w] = 0;
        if (!u_strcmp(nm, "repetir") || !u_strcmp(nm, "salir")) {
            perr(48, "No se puede anidar repetir ni salir.");
            return;
        }
    }
    for (i = 0; i < n; i++) ejecuta_uno(v_term, sub);
}

/* ===== v2.5-terminal: texto/red/sistema propios ===== */

/* abre un archivo existente de lectura; deja la ruta absoluta lista */
static int txt_abre_lectura(const char *nom, char *ruta) {
    int dir, t2 = 0, idx;
    char base[32];
    if (resuelve(nom, &dir, base) || !base[0]) {
        perr(14, "Ruta no valida.");
        return -1;
    }
    idx = busca_en(dir, base, &t2);
    if (idx < 0 || t2 != 2) {
        perr(20, "No existe ese archivo.");
        return -1;
    }
    a_absoluta(nom, ruta);
    return 0;
}

/* lee una linea (hasta \n); devuelve chars guardados o -1 en EOF.
   Termina en NUL; si la linea supera cap-1, la trunca y sigue
   hasta el \n. */
static int txt_linea(UFILE *f, char *sal, int cap) {
    int n = 0;
    char ch;
    if (cap < 2) return -1;
    for (;;) {
        if (u_fread(&ch, 1, f) != 1) {
            sal[n < cap ? n : cap - 1] = 0;
            return n > 0 ? n : -1;
        }
        if (ch == '\n') {
            sal[n] = 0;
            return n;
        }
        if (ch == '\r') continue;
        if (n + 1 < cap) sal[n++] = ch;
    }
}

static void op_ver_inicio(const cmd_t *c) {
    char ruta[128], lin[128];
    UFILE *f;
    int n, i, total = 0;
    (void)c;
    if (npos < 1) {
        perr(10, "Falta indicar el archivo.");
        return;
    }
    n = 10;
    if (npos >= 2) {
        n = u_atoi(pos_arg[1]);
        if (n < 1 || n > 200) {
            perr(48, "Lineas de 1 a 200.");
            return;
        }
    }
    if (txt_abre_lectura(pos_arg[0], ruta)) return;
    f = u_fopen(ruta, "r");
    if (!f) {
        perr(24, "No se pudo abrir.");
        return;
    }
    for (i = 0; i < n; i++) {
        if (txt_linea(f, lin, (int)sizeof(lin)) < 0) break;
        pon(lin);
        total++;
    }
    u_fclose(f);
    if (!total) pon("(Archivo vacio.)");
}

static void op_ver_final(const cmd_t *c) {
    char ruta[128];
    UFILE *f;
    int n, ini = 0, cnt = 0, i, j, k;
    char *anillo;
    char lin[128];
    (void)c;
    if (npos < 1) {
        perr(10, "Falta indicar el archivo.");
        return;
    }
    n = 10;
    if (npos >= 2) {
        n = u_atoi(pos_arg[1]);
        if (n < 1 || n > 200) {
            perr(48, "Lineas de 1 a 200.");
            return;
        }
    }
    if (txt_abre_lectura(pos_arg[0], ruta)) return;
    f = u_fopen(ruta, "r");
    if (!f) {
        perr(24, "No se pudo abrir.");
        return;
    }
    anillo = (char *)u_malloc(n * 128);
    if (!anillo) {
        perr(50, "Sin memoria.");
        u_fclose(f);
        return;
    }
    for (i = 0; i < n * 128; i++) anillo[i] = 0;
    while (txt_linea(f, lin, (int)sizeof(lin)) >= 0) {
        for (j = 0; j < 128; j++) {
            k = 0;
            while (lin[k]) k++;
            anillo[(cnt % n) * 128 + j] = j <= k ? lin[j] : 0;
        }
        cnt++;
    }
    u_fclose(f);
    if (!cnt) {
        u_free(anillo);
        pon("(Archivo vacio.)");
        return;
    }
    if (cnt > n) ini = cnt - n;
    for (i = ini; i < cnt; i++) pon(anillo + (i % n) * 128);
    u_free(anillo);
}

static void op_buscar_texto(const cmd_t *c) {
    char ruta[128], lin[160];
    UFILE *f;
    char aguja[65];
    int i, la, nlin = 0, hall = 0, nums = 0;
    const char *ag;
    int dado = 0;
    (void)c;
    if (npos < 2) {
        perr(10, "Falta texto y archivo.");
        return;
    }
    for (i = 0; pos_arg[0][i] && i < 64; i++) aguja[i] = pos_arg[0][i];
    aguja[i] = 0;
    la = i;
    if (!la) {
        perr(48, "Texto de 1 a 64 letras.");
        return;
    }
    ag = param_de(c, "numeros", &dado);
    if (ag && es_si(ag)) nums = 1;
    if (txt_abre_lectura(pos_arg[1], ruta)) return;
    f = u_fopen(ruta, "r");
    if (!f) {
        perr(24, "No se pudo abrir.");
        return;
    }
    while (txt_linea(f, lin, 128) >= 0) {
        int j, q, ok = 0, m = 0;
        nlin++;
        while (lin[m]) m++;
        for (j = 0; j + la <= m; j++) {
            q = 0;
            while (q < la && lin[j + q] == aguja[q]) q++;
            if (q == la) {
                ok = 1;
                break;
            }
        }
        if (ok) {
            hall++;
            if (nums) {
                char b[160], nb[12];
                int t = 0;
                u_itoa(nlin, nb);
                q = 0;
                while (nb[q] && t < 140) b[t++] = nb[q++];
                b[t++] = ':';
                b[t++] = ' ';
                for (j = 0; lin[j] && t < 150; j++) b[t++] = lin[j];
                b[t] = 0;
                pon(b);
            } else {
                pon(lin);
            }
        }
    }
    u_fclose(f);
    if (!hall) pon("(Sin coincidencias.)");
}

static void op_contar(const cmd_t *c) {
    char ruta[128];
    UFILE *f;
    long nl = 0, np = 0, nby = 0;
    int en_pal = 0;
    const char *md;
    int dado = 0, que = 0;
    char ch, b[64], nbs[16];
    int t = 0, q = 0;
    (void)c;
    if (npos < 1) {
        perr(10, "Falta indicar el archivo.");
        return;
    }
    md = param_de(c, "modo", &dado);
    if (!md) md = "todo";
    if (!u_strcmp(md, "lineas")) que = 1;
    else if (!u_strcmp(md, "palabras")) que = 2;
    else if (!u_strcmp(md, "bytes")) que = 3;
    else que = 0;
    if (txt_abre_lectura(pos_arg[0], ruta)) return;
    f = u_fopen(ruta, "r");
    if (!f) {
        perr(24, "No se pudo abrir.");
        return;
    }
    while (u_fread(&ch, 1, f) == 1) {
        nby++;
        if (ch == '\n') {
            nl++;
            en_pal = 0;
        } else if (ch == ' ' || ch == '\t' || ch == '\r') {
            en_pal = 0;
        } else if (!en_pal) {
            en_pal = 1;
            np++;
        }
    }
    u_fclose(f);
    if (que == 1 || que == 0) {
        t = 0;
        {
            const char *s = "lineas: ";
            while (*s && t < 50) b[t++] = *s++;
        }
        u_itoa((int)nl, nbs);
        while (nbs[q] && t < 62) b[t++] = nbs[q++];
        b[t] = 0;
        pon(b);
    }
    if (que == 2 || que == 0) {
        t = 0;
        q = 0;
        {
            const char *s = "palabras: ";
            while (*s && t < 50) b[t++] = *s++;
        }
        u_itoa((int)np, nbs);
        while (nbs[q] && t < 62) b[t++] = nbs[q++];
        b[t] = 0;
        pon(b);
    }
    if (que == 3 || que == 0) {
        t = 0;
        q = 0;
        {
            const char *s = "bytes: ";
            while (*s && t < 50) b[t++] = *s++;
        }
        u_itoa((int)nby, nbs);
        while (nbs[q] && t < 62) b[t++] = nbs[q++];
        b[t] = 0;
        pon(b);
    }
}
static int es_http_url(const char *s) {
    const char *p = "http://";
    int i = 0;
    if (!s) return 0;
    while (p[i] && s[i] == p[i]) i++;
    return p[i] == 0;
}

static int es_https_url(const char *s) {
    const char *p = "https://";
    int i = 0;
    if (!s) return 0;
    while (p[i] && s[i] == p[i]) i++;
    return p[i] == 0;
}

static void op_descargar(const cmd_t *c) {
    char ruta[128];
    u_http_res_t r;
    unsigned char *cpo;
    int k, dir, t2 = 0;
    char base[32];
    const char *sb;
    int dado = 0;
    UFILE *f;
    unsigned int total = 0;
    char b[96], nb[16];
    int t = 0, q = 0;
    (void)c;
    if (npos < 2) {
        perr(10, "Falta URL y destino.");
        return;
    }
    if (es_https_url(pos_arg[0])) {
        perr(52, "Solo http (sin https). Usa el navegador para https.");
        return;
    }
    if (!es_http_url(pos_arg[0])) {
        perr(53, "La URL debe empezar por http://");
        return;
    }
    if (resuelve(pos_arg[1], &dir, base) || !base[0]) {
        perr(14, "Ruta de destino no valida.");
        return;
    }
    if (busca_en(dir, base, &t2) >= 0) {
        sb = param_de(c, "sobrescribir", &dado);
        if (t2 != 2) {
            perr(22, "El destino es una carpeta.");
            return;
        }
        if (!sb || !es_si(sb)) {
            perr(15, "Ya existe (usa sobrescribir=si).");
            return;
        }
    }
    cpo = (unsigned char *)u_malloc(65536);
    if (!cpo) {
        perr(50, "Sin memoria.");
        return;
    }
    k = u_http_trae(pos_arg[0], &r, cpo, 65536, 20000);
    if (k) {
        u_free(cpo);
        perr(54, "No se pudo descargar (red, URL o pasa de 64K).");
        return;
    }
    if (r.codigo < 200 || r.codigo > 299) {
        u_free(cpo);
        perr(55, "El servidor no dio OK.");
        return;
    }
    a_absoluta(pos_arg[1], ruta);
    f = u_fopen(ruta, "w");
    if (!f) {
        u_free(cpo);
        perr(17, "No se pudo crear el destino.");
        return;
    }
    while (total < r.cuerpo_n) {
        int trozo = (int)(r.cuerpo_n - total);
        if (trozo > 8192) trozo = 8192;
        if (u_fwrite(cpo + total, trozo, f) != trozo) {
            u_fclose(f);
            u_free(cpo);
            perr(56, "Fallo al escribir.");
            return;
        }
        total += (unsigned int)trozo;
    }
    u_fclose(f);
    u_free(cpo);
    {
        const char *s = "Descargados ";
        while (*s && t < 70) b[t++] = *s++;
    }
    u_itoa((int)total, nb);
    while (nb[q] && t < 85) b[t++] = nb[q++];
    {
        const char *s = " bytes.";
        while (*s && t < 94) b[t++] = *s++;
    }
    b[t] = 0;
    pon(b);
}

/* Zeller: 0 = sabado. Se pasa a lunes = 0. */
static int cal_ini(int mes, int ano) {
    int m = mes, a = ano, q = 1, K, J, h;
    if (m < 3) {
        m += 12;
        a -= 1;
    }
    K = a % 100;
    J = a / 100;
    h = (q + 13 * (m + 1) / 5 + K + K / 4 + J / 4 + 5 * J) % 7;
    return (h + 5) % 7;
}

static int cal_bisiesto(int a) {
    return (a % 4 == 0 && a % 100 != 0) || a % 400 == 0;
}

static void op_calendario(const cmd_t *c) {
    unsigned int v[6];
    int mes, ano, dim, ini, d, col;
    char b[64], nb[16];
    int t = 0, q = 0;
    static const char *nombres[] = {
        "enero", "febrero", "marzo", "abril", "mayo", "junio",
        "julio", "agosto", "septiembre", "octubre", "noviembre",
        "diciembre"
    };
    static const int dias[] = {
        31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31
    };
    (void)c;
    if (u_reloj(v)) {
        perr(31, "No se pudo leer el reloj.");
        return;
    }
    mes = (int)v[1];
    ano = (int)v[0] < 100 ? (int)v[0] + 2000 : (int)v[0];
    if (mes < 1 || mes > 12) mes = 1;
    if (ano < 1900 || ano > 2100) ano = 2000;
    if (npos >= 1) {
        mes = u_atoi(pos_arg[0]);
        if (mes < 1 || mes > 12) {
            perr(48, "Mes de 1 a 12.");
            return;
        }
    }
    if (npos >= 2) {
        ano = u_atoi(pos_arg[1]);
        if (ano < 1900 || ano > 2100) {
            perr(48, "Anio de 1900 a 2100.");
            return;
        }
    }
    dim = dias[mes - 1];
    if (mes == 2 && cal_bisiesto(ano)) dim = 29;
    ini = cal_ini(mes, ano);
    {
        const char *s = nombres[mes - 1];
        while (*s && t < 40) b[t++] = *s++;
    }
    b[t++] = ' ';
    b[t++] = 'd';
    b[t++] = 'e';
    b[t++] = ' ';
    u_itoa(ano, nb);
    while (nb[q] && t < 60) b[t++] = nb[q++];
    b[t] = 0;
    pon(b);
    pon("lu ma mi ju vi sa do");
    t = 0;
    for (col = 0; col < ini; col++) {
        b[t++] = ' ';
        b[t++] = ' ';
        b[t++] = ' ';
    }
    for (d = 1; d <= dim; d++) {
        if (col == 7) {
            b[t] = 0;
            pon(b);
            t = 0;
            col = 0;
        }
        if (d < 10) b[t++] = ' ';
        u_itoa(d, nb);
        q = 0;
        while (nb[q] && t < 62) b[t++] = nb[q++];
        b[t++] = ' ';
        col++;
    }
    if (t) {
        b[t] = 0;
        pon(b);
    }
}

static void op_apagar(const cmd_t *c) {
    (void)c;
    pon("Apagando...");
    u_apagar();
    perr(57, "Sin ACPI: apaga a mano.");
}

static void op_reiniciar(const cmd_t *c) {
    (void)c;
    pon("Reiniciando...");
    u_reiniciar();
    perr(58, "El 8042 no responde.");
}

/* ---- red propia (v2.3-red F1) ---- */
static void red_pon_num(const char *tit, unsigned int v) {
    char b[64], nb[12];
    int t = 0, q = 0;
    while (tit[q] && t < 50) b[t++] = tit[q++];
    b[t++] = '=';
    u_utoa(v, nb, 10);
    q = 0;
    while (nb[q] && t < 62) b[t++] = nb[q++];
    b[t] = 0;
    pon(b);
}

static void op_mostrar_interfaz(const cmd_t *c) {
    red_if_t f;
    int i, rc;
    (void)c;
    for (i = 0; i < 32; i++) ((unsigned char *)&f)[i] = 0;
    rc = u_red_interfaz(&f);
    if (rc || !f.presente) {
        pon("Red no disponible: sin adaptador.");
        pon("Arranque sin red (conecta una RTL8139).");
        return;
    }
    pon("Adaptador Ethernet (RTL8139).");
    pon("Estado: activo.");
    {
        char b[32];
        int t = 0, i;
        b[t++] = 'M';
        b[t++] = 'A';
        b[t++] = 'C';
        b[t++] = ':';
        b[t++] = ' ';
        for (i = 0; i < 6 && t < 28; i++) {
            unsigned char v = f.mac[i];
            unsigned char hi = (unsigned char)(v >> 4);
            unsigned char lo = (unsigned char)(v & 15);
            b[t++] = hi < 10 ? (char)('0' + hi) : (char)('A' + hi - 10);
            b[t++] = lo < 10 ? (char)('0' + lo) : (char)('A' + lo - 10);
            if (i < 5) b[t++] = ':';
        }
        b[t] = 0;
        pon(b);
    }
    red_pon_num("MTU", f.mtu);
    red_pon_num("Tramas enviadas", f.tx_ok);
    red_pon_num("Tramas recibidas", f.rx_ok);
    red_pon_num("Errores envio", f.tx_err);
    red_pon_num("Errores recepcion", f.rx_err);
    {
        red_cfg_t c0;
        int i;
        for (i = 0; i < 16; i++) ((unsigned char *)&c0)[i] = 0;
        if (!u_red_configurar_leer(&c0) &&
            (c0.ip || c0.mascara || c0.puerta || c0.dns)) {
            pon_ip("IP", c0.ip);
            pon_ip("Mascara", c0.mascara);
            pon_ip("Puerta", c0.puerta);
            pon_ip("DNS", c0.dns);
        } else {
            pon("IPv4 sin configurar.");
        }
    }
    pon("TTL: 64");
    red_pon_num("Entradas ARP en cache", (unsigned int)f.rsv[0]);
    red_pon_num("ICMP ok", (unsigned int)f.rsv[1]);
    red_pon_num("ICMP errores", (unsigned int)f.rsv[2]);
    red_pon_num("UDP recibidos", (unsigned int)f.rsv[3]);
}

static void op_red(const cmd_t *c) {
    (void)c;
    if (npos > 0 && u_strcmp(pos_arg[0], "estado")) {
        perr(10, "Uso: red [estado].");
        return;
    }
    if (npos == 0) {
        red_if_t f;
        int i;
        for (i = 0; i < 32; i++) ((unsigned char *)&f)[i] = 0;
        if (u_red_interfaz(&f) || !f.presente) {
            pon("Red: sin adaptador.");
            return;
        }
        pon("Red: adaptador activo.");
        return;
    }
    op_mostrar_interfaz(c);
}

/* ---- IPv4 manual (F2): parsea a.b.c.d a u32 (byte bajo = a). */
static int lee_ip(const char *s, unsigned int *v) {
    unsigned int b[4];
    int i, q = 0;
    for (i = 0; i < 4; i++) {
        unsigned int n = 0;
        int dig = 0;
        while (s[q] >= '0' && s[q] <= '9') {
            n = n * 10 + (unsigned int)(s[q] - '0');
            if (n > 255) return 0;
            q++;
            dig = 1;
        }
        if (!dig) return 0;
        b[i] = n;
        if (i < 3) {
            if (s[q] != '.') return 0;
            q++;
        }
    }
    if (s[q]) return 0;
    *v = b[0] | (b[1] << 8) | (b[2] << 16) | (b[3] << 24);
    return 1;
}

static void pon_ip(const char *tit, unsigned int v) {
    char b[64];
    int t = 0, q = 0, i;
    while (tit[q] && t < 40) b[t++] = tit[q++];
    b[t++] = ':';
    b[t++] = ' ';
    for (i = 0; i < 4; i++) {
        unsigned int o = (v >> (i * 8)) & 0xFFu;
        char nb[12];
        int k = 0;
        u_utoa(o, nb, 10);
        while (nb[k] && t < 60) b[t++] = nb[k++];
        if (i < 3) b[t++] = '.';
    }
    b[t] = 0;
    pon(b);
}

static void op_configurar_ip(const cmd_t *c) {
    red_cfg_t c0;
    int i;
    (void)c;
    for (i = 0; i < 16; i++) ((unsigned char *)&c0)[i] = 0;
    if (npos == 0) {
        if (u_red_configurar_leer(&c0)) {
            perr(10, "No se pudo leer la configuracion.");
            return;
        }
        if (!c0.ip && !c0.mascara && !c0.puerta && !c0.dns)
            pon("IPv4 sin configurar.");
        else {
            pon_ip("IP", c0.ip);
            pon_ip("Mascara", c0.mascara);
            pon_ip("Puerta", c0.puerta);
            pon_ip("DNS", c0.dns);
        }
        return;
    }
    if (npos == 1) {
        unsigned int v;
        if (!lee_ip(pos_arg[0], &v)) {
            perr(10, "IP invalida (usa a.b.c.d).");
            return;
        }
        if (u_red_fijar(1, v)) perr(33, "No se pudo fijar la IP.");
        else pon("IP fijada.");
        return;
    }
    if (npos == 2) {
        unsigned int v;
        int campo = 0;
        if (!u_strcmp(pos_arg[0], "mascara")) campo = 2;
        else if (!u_strcmp(pos_arg[0], "puerta")) campo = 3;
        else if (!u_strcmp(pos_arg[0], "dns")) campo = 4;
        else {
            perr(10, "Uso: configurar_ip [mascara|puerta|dns] <ip>.");
            return;
        }
        if (!lee_ip(pos_arg[1], &v)) {
            perr(10, "IP invalida (usa a.b.c.d).");
            return;
        }
        if (u_red_fijar(campo, v)) perr(33, "No se pudo fijar.");
        else pon("Valor fijado.");
        return;
    }
    perr(10, "Uso: configurar_ip [ip] | [mascara|puerta|dns] <ip>.");
}

static void op_mostrar_rutas(const cmd_t *c) {
    unsigned char rutas[96];
    int n, i;
    (void)c;
    for (i = 0; i < 96; i++) rutas[i] = 0;
    n = u_red_rutas(rutas, 96);
    if (n < 0) {
        perr(33, "No se pudo leer la tabla de rutas.");
        return;
    }
    if (!n) {
        pon("Sin rutas: configura una IP.");
        return;
    }
    pon("Destino          Mascara          Puerta");
    for (i = 0; i + 12 <= n; i += 12) {
        char b[72];
        int t = 0, k, o;
        unsigned int v;
        v = (unsigned int)rutas[i] |
            ((unsigned int)rutas[i + 1] << 8) |
            ((unsigned int)rutas[i + 2] << 16) |
            ((unsigned int)rutas[i + 3] << 24);
        for (o = 0; o < 4; o++) {
            char nb[12];
            int q2 = 0;
            u_utoa((v >> (o * 8)) & 0xFFu, nb, 10);
            while (nb[q2] && t < 16) b[t++] = nb[q2++];
            b[t++] = o < 3 ? '.' : ' ';
        }
        while (t < 18) b[t++] = ' ';
        v = (unsigned int)rutas[i + 4] |
            ((unsigned int)rutas[i + 5] << 8) |
            ((unsigned int)rutas[i + 6] << 16) |
            ((unsigned int)rutas[i + 7] << 24);
        for (o = 0; o < 4; o++) {
            char nb[12];
            int q2 = 0;
            u_utoa((v >> (o * 8)) & 0xFFu, nb, 10);
            while (nb[q2] && t < 36) b[t++] = nb[q2++];
            b[t++] = o < 3 ? '.' : ' ';
        }
        while (t < 38) b[t++] = ' ';
        v = (unsigned int)rutas[i + 8] |
            ((unsigned int)rutas[i + 9] << 8) |
            ((unsigned int)rutas[i + 10] << 16) |
            ((unsigned int)rutas[i + 11] << 24);
        if (!v) {
            const char *s = "directa";
            while (*s && t < 60) b[t++] = *s++;
        } else {
            for (o = 0; o < 4; o++) {
                char nb[12];
                int q2 = 0;
                u_utoa((v >> (o * 8)) & 0xFFu, nb, 10);
                while (nb[q2] && t < 60) b[t++] = nb[q2++];
                if (o < 3) b[t++] = '.';
            }
        }
        b[t] = 0;
        pon(b);
        (void)k;
    }
}

static void op_comprovar_conexion(const cmd_t *c) {
    red_peticion_t pet;
    unsigned char resp[60];
    red_cfg_t cfg;
    unsigned int ip = 0;
    int i, n = 4, r;
    (void)c;
    /* Sintaxis: comprovar_conexion [-c N] <ip> (F3: solo IPv4). */
    if (npos >= 1 && !u_strcmp(pos_arg[0], "-c")) {
        if (npos != 3) {
            perr(10, "Uso: comprovar_conexion [-c N] <ip>.");
            return;
        }
        n = u_atoi(pos_arg[1]);
        if (n < 1 || n > 10) {
            perr(10, "N debe estar entre 1 y 10.");
            return;
        }
        if (!lee_ip(pos_arg[2], &ip)) {
            perr(10, "IP invalida (usa a.b.c.d).");
            return;
        }
    } else if (npos == 1) {
        if (!lee_ip(pos_arg[0], &ip)) {
            perr(10, "IP invalida (usa a.b.c.d). Nombres en F4.");
            return;
        }
    } else {
        perr(10, "Uso: comprovar_conexion [-c N] <ip>.");
        return;
    }
    for (i = 0; i < 16; i++) ((unsigned char *)&cfg)[i] = 0;
    if (u_red_configurar_leer(&cfg) || !cfg.ip) {
        perr(10, "Sin IP: configura una IP o DHCP primero.");
        return;
    }
    pet.ip = ip;
    pet.n = (unsigned short)n;
    pet.espera = 1000;
    pet.ttl = 0;
    pet.res = 0;
    pet.res2 = 0;
    for (i = 0; i < 60; i++) resp[i] = 0;
    r = u_red_comprobar(&pet, (red_respuesta_t *)resp,
                        (int)sizeof(resp));
    if (r < 0) {
        if (r == -1) perr(33, "Red no disponible: sin adaptador.");
        else if (r == -3) perr(33, "Sin IP configurada.");
        else perr(33, "No se pudo comprobar.");
        return;
    }
    {
        int ok = 0, k;
        for (k = 0; k + 6 <= r; k += 6) {
            unsigned int seq = ((unsigned int)resp[k] << 8) | resp[k + 1];
            unsigned int ms = ((unsigned int)resp[k + 2] << 8) | resp[k + 3];
            if (resp[k + 4]) {
                char b[80];
                int t = 0, q = 0;
                const char *s = "respuesta de ";
                unsigned int v = ip;
                int o;
                while (s[q] && t < 60) b[t++] = s[q++];
                for (o = 0; o < 4; o++) {
                    char nb[12];
                    int w = 0;
                    u_utoa((v >> (o * 8)) & 0xFFu, nb, 10);
                    while (nb[w] && t < 60) b[t++] = nb[w++];
                    if (o < 3) b[t++] = '.';
                }
                b[t++] = ':';
                b[t++] = ' ';
                b[t] = 0;
                pon(b);
                {
                    char b3[64];
                    int t3 = 0;
                    char nb[12];
                    int w3 = 0;
                    const char *s3 = "seq=";
                    while (s3[w3] && t3 < 50) b3[t3++] = s3[w3++];
                    u_utoa(seq, nb, 10);
                    w3 = 0;
                    while (nb[w3] && t3 < 50) b3[t3++] = nb[w3++];
                    {
                        const char *s4 = "  ttl=";
                        int w4 = 0;
                        while (s4[w4] && t3 < 50) b3[t3++] = s4[w4++];
                    }
                    u_utoa(resp[k + 5], nb, 10);
                    w3 = 0;
                    while (nb[w3] && t3 < 50) b3[t3++] = nb[w3++];
                    {
                        const char *s4 = "  tiempo=";
                        int w4 = 0;
                        while (s4[w4] && t3 < 50) b3[t3++] = s4[w4++];
                    }
                    u_utoa(ms, nb, 10);
                    w3 = 0;
                    while (nb[w3] && t3 < 50) b3[t3++] = nb[w3++];
                    {
                        const char *s5 = " ms";
                        int w5 = 0;
                        while (s5[w5] && t3 < 50) b3[t3++] = s5[w5++];
                    }
                    b3[t3] = 0;
                    pon(b3);
                }
                ok++;
            } else {
                char b[48];
                int t = 0, q = 0;
                const char *s = "sin respuesta (seq=";
                char nb[12];
                int w = 0;
                while (s[q] && t < 40) b[t++] = s[q++];
                u_utoa(seq, nb, 10);
                while (nb[w] && t < 40) b[t++] = nb[w++];
                b[t++] = ')';
                b[t] = 0;
                pon(b);
            }
        }
        {
            char b[48];
            int t = 0;
            char nb[12];
            int w = 0;
            u_utoa((unsigned int)ok, nb, 10);
            while (nb[w] && t < 40) b[t++] = nb[w++];
            {
                const char *s = " de ";
                int q = 0;
                while (s[q] && t < 40) b[t++] = s[q++];
            }
            u_utoa((unsigned int)n, nb, 10);
            w = 0;
            while (nb[w] && t < 40) b[t++] = nb[w++];
            {
                const char *s = " respuestas.";
                int q = 0;
                while (s[q] && t < 40) b[t++] = s[q++];
            }
            b[t] = 0;
            pon(b);
        }
    }
}

static void op_configurar_dhcp(const cmd_t *c) {
    char args[32];
    int t = 0, rc, pid;
    char rb[32];
    (void)c;
    if (npos > 1) {
        perr(10, "Uso: configurar_dhcp [renovar|liberar].");
        return;
    }
    if (npos == 1) {
        if (u_strcmp(pos_arg[0], "renovar") &&
            u_strcmp(pos_arg[0], "liberar")) {
            perr(10, "Uso: configurar_dhcp [renovar|liberar].");
            return;
        }
        while (pos_arg[0][t] && t < 30) {
            args[t] = pos_arg[0][t];
            t++;
        }
        args[t] = 0;
    } else {
        args[0] = 0;
    }
    pid = u_crear("dhcp", args);
    if (pid <= 0) rc = pid;
    else rc = espera_hijo(v_term, pid, 0);
    muestra_sal_fich("/dhcsal.txt");
    {
        char nb[12];
        int w = 0, q = 0;
        rb[w++] = 'r';
        rb[w++] = 'c';
        rb[w++] = '=';
        u_itoa(rc, nb);
        while (nb[q] && w < 30) rb[w++] = nb[q++];
        rb[w] = 0;
    }
    pon(rb);
    if (rc == 0) pon("DHCP aplicado correctamente.");
    else if (rc == -9) pon("Interrumpido (Ctrl+C).");
    else if (rc < -100) perr(33, "No se pudo lanzar (nombre o formato).");
    else perr(33, "DHCP sin respuesta (revisa la red).");
}

static void op_consultar_dns(const cmd_t *c) {
    char args[256];
    int t = 0, i, rc, pid;
    char rb[32];
    (void)c;
    if (npos != 1) {
        perr(10, "Uso: consultar_dns <dominio>.");
        return;
    }
    for (i = 0; pos_arg[0][i] && t < 254; i++) args[t++] = pos_arg[0][i];
    args[t] = 0;
    pid = u_crear("dns", args);
    if (pid <= 0) rc = pid;
    else rc = espera_hijo(v_term, pid, 0);
    muestra_sal_fich("/dnssal.txt");
    {
        char nb[12];
        int w = 0, q = 0;
        rb[w++] = 'r';
        rb[w++] = 'c';
        rb[w++] = '=';
        u_itoa(rc, nb);
        while (nb[q] && w < 30) rb[w++] = nb[q++];
        rb[w] = 0;
    }
    pon(rb);
    if (rc == 0) pon("DNS resuelta correctamente.");
    else if (rc == -9) pon("Interrumpido (Ctrl+C).");
    else if (rc == 1) perr(33, "DNS sin respuesta (revisa la red).");
    else if (rc == 3) perr(33, "DNS: el nombre no existe (NXDOMAIN).");
    else if (rc == 4) perr(33, "DNS: error del servidor o sin registros.");
    else if (rc < -100) perr(33, "No se pudo lanzar (nombre o formato).");
    else perr(33, "DNS no disponible (revisa red y servidor DNS).");
}

static void op_http(const cmd_t *c) {
    char args[256];
    int t = 0, i, rc, pid;
    char rb[32];
    (void)c;
    if (npos != 1) {
        perr(10, "Uso: http <url>.");
        return;
    }
    for (i = 0; pos_arg[0][i] && t < 254; i++) args[t++] = pos_arg[0][i];
    args[t] = 0;
    pid = u_crear("http", args);
    if (pid <= 0) rc = pid;
    else rc = espera_hijo(v_term, pid, 0);
    muestra_sal_fich("/httpsal.txt");
    {
        char nb[12];
        int w = 0, q = 0;
        rb[w++] = 'r';
        rb[w++] = 'c';
        rb[w++] = '=';
        u_itoa(rc, nb);
        while (nb[q] && w < 30) rb[w++] = nb[q++];
        rb[w] = 0;
    }
    pon(rb);
    if (rc == 0) pon("HTTP traido correctamente.");
    else if (rc == -9) pon("Interrumpido (Ctrl+C).");
    else if (rc == 1) perr(33, "HTTP sin respuesta (revisa la red).");
    else if (rc == 2) perr(33, "HTTP: URL invalida (solo http://).");
    else if (rc == 3) perr(33, "HTTP: el nombre no existe (NXDOMAIN).");
    else if (rc == 4) perr(33, "HTTP: respuesta no valida o no soportada.");
    else if (rc < -100) perr(33, "No se pudo lanzar (nombre o formato).");
    else perr(33, "HTTP no disponible (revisa la red).");
}

static void op_netsurf(ug_win_t *v, const cmd_t *c) {
    char args[272 + 256];
    int t = 0, i, pid;
    char rb[32];
    (void)c;
    if (npos > 1) {
        perr(10, "Uso: netsurf [url].");
        return;
    }
    u_itoa(v->srv, args);
    while (args[t]) t++;
    if (npos == 1) {
        if (t < 500) args[t++] = ' ';
        i = 0;
        while (pos_arg[0][i] && t < 520) args[t++] = pos_arg[0][i++];
    }
    args[t] = 0;
    pid = u_crear("netsurf", args);
    {
        char nb[12];
        int w = 0, q = 0;
        rb[w++] = 'p';
        rb[w++] = 'i';
        rb[w++] = 'd';
        rb[w++] = '=';
        u_itoa(pid, nb);
        while (nb[q] && w < 30) rb[w++] = nb[q++];
        rb[w] = 0;
    }
    pon(rb);
    if (pid > 0) pon("NetSurf abierto en una ventana nueva.");
    else perr(33, "No se pudo abrir NetSurf.");
}

static void op_mostrar_dns(const cmd_t *c) {
    red_cfg_t cfg;
    int i;
    (void)c;
    for (i = 0; i < 16; i++) ((unsigned char *)&cfg)[i] = 0;
    if (u_red_configurar_leer(&cfg)) {
        perr(33, "No se pudo leer la configuracion.");
        return;
    }
    if (cfg.dns) pon_ip("Servidor DNS", cfg.dns);
    else pon("Sin servidor DNS (DHCP o configurar_ip dns).");
    pon("Cache DNS F6-D: 32 entradas por proceso con TTL (tope 1 dia,");
    pon("TTL 0 no se guarda); CNAME hasta 8 saltos; TCP si TC=1.");
    pon("Ver /dnssal.txt tras consultar_dns (origen y transporte).");
}

static int termina_en_f32(const char *r) {
    int l = u_strlen(r);
    if (l < 4) return 0;
    return r[l - 4] == '.' &&
           (r[l - 3] == 'f' || r[l - 3] == 'F') &&
           (r[l - 2] == '3') &&
           (r[l - 1] == '2');
}

static int tiene_punto(const char *r) {
    int i = 0;
    while (r[i]) {
        if (r[i] == '.') return 1;
        i++;
    }
    return 0;
}

/* Espera interrumpible del hijo (v2.4-terminal): sustituye al
   modal+u_ejecutar bloqueante. Sin modal (el escritorio sigue vivo
   y la ventana se repinta), bombea mensajes: DRAW repinta, Ctrl+C
   mata al hijo (syscall 66, misma funcion que en cualquier SO),
   la rueda desplaza, y el hijo interactivo (f32/adivina, con
   "--gui=PID") recibe su linea por IPC y manda salida en vivo.
   Devuelve el rc del hijo (-9 = interrumpido por Ctrl+C). */
static int hijo_pide = 0;        /* el hijo espera linea (CENT) */
static unsigned ultima_sync = 0; /* ultimo SYNC de salida en vivo */
static char cout_pend[256];      /* cola de salida sin \n final */
static int cout_n = 0;

static int lee_num_m(const char *b, int r, int *k) {
    int neg = 0, v = 0;
    while (*k < r && b[*k] != '-' &&
           (b[*k] < '0' || b[*k] > '9'))
        (*k)++;
    if (*k < r && b[*k] == '-') {
        neg = 1;
        (*k)++;
    }
    while (*k < r && b[*k] >= '0' && b[*k] <= '9') {
        v = v * 10 + (b[*k] - '0');
        (*k)++;
    }
    return neg ? -v : v;
}

/* Vuelca el texto del hijo: lo completo hasta el ultimo \n va a la
   ventana; el resto espera (los trozos COUT parten por bytes). */
static void vuelca_hijo(const char *s) {
    int i = 0, ult = -1, j;
    char b[512];
    while (s[i] && cout_n < 250) {
        cout_pend[cout_n++] = s[i++];
    }
    cout_pend[cout_n] = 0;
    for (j = 0; j < cout_n; j++) {
        if (cout_pend[j] == '\n') ult = j;
    }
    if (ult < 0) return;
    for (j = 0; j <= ult && j < 511; j++) b[j] = cout_pend[j];
    b[ult + 1] = 0;
    pon(b);
    {
        int q = 0;
        for (j = ult + 1; j < cout_n; j++) cout_pend[q++] = cout_pend[j];
        cout_n = q;
        cout_pend[cout_n] = 0;
    }
}

/* Envia una linea al hijo en trozos CLIN+/CLIN (sin partir UTF-8).
   Si el buzon esta lleno espera cediendo; si el hijo murio, vuelve. */
static void manda_linea(int pid, const char *s) {
    int i = 0, n = u_strlen(s);
    unsigned int st[5];
    for (;;) {
        char m[64];
        int t = 0, resto = n - i, trozo = resto > 58 ? 58 : resto;
        int fin;
        while (trozo > 0 && (s[i + trozo] & 0xC0) == 0x80) trozo--;
        /* UTF-8 roto (no deberia pasar: el editor solo inserta
           valido): no atascarse; manda el resto tal cual. */
        if (trozo <= 0) trozo = resto > 58 ? 58 : resto;
        fin = (i + trozo >= n);
        m[t++] = 'C';
        m[t++] = 'L';
        m[t++] = 'I';
        m[t++] = 'N';
        m[t++] = fin ? ' ' : '+';
        {
            int k;
            for (k = 0; k < trozo; k++) m[t++] = s[i + k];
        }
        m[t] = 0;
        for (;;) {
            int r = u_ipc_enviar(pid, m, t + 1);
            if (r == 0) break;
            if (u_proc_stat(pid, st) || st[0] == 4) return;
            u_ceder();
        }
        i += trozo;
        if (fin) return;
    }
}

static int espera_hijo(ug_win_t *v, int pid, int interactivo) {
    hijo_pide = 0;
    cout_n = 0;
    cout_pend[0] = 0;
    for (;;) {
        unsigned int st[5];
        int pinto = 0;
        if (u_proc_stat(pid, st)) {
            ug_sync(v);   /* el estado final se tiene que ver */
            return u_esperar(pid);
        }
        if (st[0] == 4) {
            if (cout_n > 0) {
                cout_pend[cout_n] = 0;
                pon(cout_pend);
                cout_n = 0;
            }
            ug_sync(v);   /* sin esto la ventana quedaba rancia */
            return u_esperar(pid);
        }
        while (u_ipc_hay()) {
            char b[64];
            int de = 0, r = u_ipc_recibir(b, 64, &de);
            int k;
            if (r < 0) break;
            if (de == v->srv) {
                if (r >= 4 && b[0] == 'D' && b[1] == 'R' &&
                    b[2] == 'A') {
                    int w, h;
                    k = 4;
                    v->x = lee_num_m(b, r, &k);
                    v->y = lee_num_m(b, r, &k);
                    if (k < r) {
                        w = lee_num_m(b, r, &k);
                        h = k < r ? lee_num_m(b, r, &k) : -1;
                        if (w > 0) v->w = w;
                        if (h > 0) v->h = h;
                    }
                    dibuja_term(v);
                    pinto = 0;
                } else if (r >= 3 && b[0] == 'K' && b[1] == 'E' &&
                           b[2] == 'Y') {
                    int code;
                    k = 3;
                    code = lee_num_m(b, r, &k);
                    if (code == 0xE102 || code == 0xE202) {
                        /* Ctrl+C: senal de interrupcion al hijo en
                           primer plano (igual que en otros SO). */
                        if (u_matar(pid) == 0) {
                            pon("^C");
                            pinto = 1;
                        }
                        hijo_pide = 0;
                    } else if (interactivo && hijo_pide) {
                        /* Intro con linea vacia justo al pedirla: es
                           espurio (llega solo, sin teclear); se ignora.
                           Con texto se manda al hijo. */
                        if (code == 13 && nent > 0) {
                            manda_linea(pid, ent);
                            pon(ent);
                            ent[0] = 0;
                            nent = 0;
                            pos = 0;
                            hijo_pide = 0;
                            pinto = 1;
                        } else if (code == 8) {
                            borra_antes();
                            pinto = 1;
                        } else if (code == TEC_IZQ_U) {
                            pos = ut_anterior(ent, pos);
                            pinto = 1;
                        } else if (code == TEC_DER_U) {
                            pos = ut_siguiente(ent, pos);
                            if (pos > nent) pos = nent;
                            pinto = 1;
                        } else if (code >= 32 && code != 0x7F &&
                                   !(code >= 0x101 &&
                                     code <= 0x10A) &&
                                   !(code >= 0xE000 &&
                                     code <= 0xE004) &&
                                   !(code >= 0xE100 &&
                                     code <= 0xE219) &&
                                   !(code >= 0x300 &&
                                     code <= 0x7FF)) {
                            inserta_cp((unsigned)code);
                            pinto = 1;
                        }
                    }
                } else if (r >= 3 && b[0] == 'M' && b[1] == 'O' &&
                           b[2] == 'U') {
                    int giro;
                    k = 3;
                    lee_num_m(b, r, &k);
                    lee_num_m(b, r, &k);
                    lee_num_m(b, r, &k);
                    giro = k < r ? lee_num_m(b, r, &k) : 0;
                    if (giro > 0) desplaza += giro * 3;
                    else if (giro < 0) {
                        desplaza += giro * 3;
                        if (desplaza < 0) desplaza = 0;
                    }
                    if (giro) {
                        dibuja_term(v);
                        pinto = 0;
                    }
                } else if (r >= 5 && b[0] == 'F' && b[1] == 'O' &&
                           b[2] == 'C') {
                    k = 5;
                    v->foco = lee_num_m(b, r, &k) ? 1 : 0;
                } else if (r >= 4 && b[0] == 'Q' && b[1] == 'U') {
                    v->vivo = 0;
                    u_matar(pid);
                    u_ipc_enviar(v->srv, "BYE", 4);
                    return u_esperar(pid);
                }
            } else if (interactivo && de == pid) {
                if (r >= 5 && b[0] == 'C' && b[1] == 'O' &&
                    b[2] == 'U' && b[3] == 'T' && b[4] == ' ') {
                    vuelca_hijo(b + 5);
                    pinto = 1;
                } else if (r >= 4 && b[0] == 'C' && b[1] == 'E' &&
                           b[2] == 'N' && b[3] == 'T') {
                    ent[0] = 0;
                    nent = 0;
                    pos = 0;
                    hijo_pide = 1;
                    pinto = 1;
                }
            }
        }
        /* Salida en vivo sin DRAW propio: se pide SYNC (el
           servidor repinta con DRAW y la terminal dibuja por el
           camino normal). Como mucho cada ~150 ms. */
        if (pinto &&
            (unsigned)u_ticks() - ultima_sync > 15) {
            ug_sync(v);
            ultima_sync = (unsigned)u_ticks();
            pinto = 0;
        }
        u_dormir(10);
    }
}

/* Captura Ring3 (sin pipes en ABI): el hijo modal duplica su
   salida a un fichero temporal; la terminal la vuelca en la
   ventana tras el hijo. Sin este volcado, en escritorio solo se
   veria rc=N. */
static void muestra_sal_fich(const char *ruta) {
    UFILE *f = u_fopen(ruta, "r");
    char buf[513];
    int n, total = 0;
    if (!f) return;
    while (total < 8192 && (n = u_fread(buf, 512, f)) > 0) {
        buf[n] = 0;
        pon(buf);
        total += n;
    }
    u_fclose(f);
    u_remove(ruta);
}

static void op_ejecutar(ug_win_t *v, const cmd_t *c) {
    char args[256];
    int t = 0, i, rc, pid;
    char rb[32];
    char ruta[128];
    int es_f32 = 0;
    /* Hijo interactivo (consola por IPC con la ventana): entrada y
       salida visibles + Ctrl+C. El resto corre igual pero sin
       entrada (Ctrl+C tambien lo interrumpe). */
    int interactivo = 0;
    char ag[300];
    (void)c;
    if (npos < 1) {
        perr(10, "Falta indicar el programa o archivo .f32.");
        pon("Uso:");
        pon("ejecutar <programa> [args]");
        return;
    }
    /* Rama .f32 (F32 Lang v0.1): el argumento es un script, no un
       programa F32X. Sin extension se prueba anadiendo .f32. */
    if (termina_en_f32(pos_arg[0])) {
        es_f32 = 1;
        a_absoluta(pos_arg[0], ruta);
    } else if (!tiene_punto(pos_arg[0])) {
        char con_ext[128];
        int q = 0;
        UFILE *pr;
        while (pos_arg[0][q] && q < 120) {
            con_ext[q] = pos_arg[0][q];
            q++;
        }
        con_ext[q++] = '.';
        con_ext[q++] = 'f';
        con_ext[q++] = '3';
        con_ext[q++] = '2';
        con_ext[q] = 0;
        a_absoluta(con_ext, ruta);
        pr = u_fopen(ruta, "r");
        if (pr) {
            u_fclose(pr);
            es_f32 = 1;
        }
    }
    if (es_f32) {
        if (npos > 1) {
            perr(10, "ejecutar archivo.f32 no admite argumentos.");
            return;
        }
        /* --gui=PID: el hijo pide la entrada a esta ventana por IPC
           (visible); sin esto leia a ciegas de la cola cruda. */
        {
            char nb[12];
            int w = 0, q = 0;
            ag[w++] = '-';
            ag[w++] = '-';
            ag[w++] = 'g';
            ag[w++] = 'u';
            ag[w++] = 'i';
            ag[w++] = '=';
            u_itoa(u_mi_pid(), nb);
            while (nb[q] && w < 290) ag[w++] = nb[q++];
            if (w < 299) ag[w++] = ' ';
            q = 0;
            while (ruta[q] && w < 299) ag[w++] = ruta[q++];
            ag[w] = 0;
        }
        pid = u_crear("f32", ag);
        if (pid <= 0) {
            perr(33, "No se pudo lanzar (nombre o formato).");
            return;
        }
        rc = espera_hijo(v, pid, 1);
        muestra_sal_fich("/f32sal.tmp");
        {
            char nb[12];
            int w = 0, q = 0;
            rb[w++] = 'r';
            rb[w++] = 'c';
            rb[w++] = '=';
            u_itoa(rc, nb);
            while (nb[q] && w < 30) rb[w++] = nb[q++];
            rb[w] = 0;
        }
        pon(rb);
        if (rc == 0) pon("Programa finalizado correctamente.");
        else if (rc == -9) pon("Interrumpido (Ctrl+C).");
        else if (rc < -100) perr(33, "No se pudo lanzar (nombre o formato).");
        return;
    }
    for (i = 1; i < npos; i++) {
        int q = 0;
        if (t) args[t++] = ' ';
        while (pos_arg[i][q] && t < 250) args[t++] = pos_arg[i][q++];
    }
    args[t] = 0;
    interactivo = !u_strcmp(pos_arg[0], "f32") ||
                 !u_strcmp(pos_arg[0], "adivina");
    if (interactivo) {
        char nb[12];
        int w = 0, q = 0;
        ag[w++] = '-';
        ag[w++] = '-';
        ag[w++] = 'g';
        ag[w++] = 'u';
        ag[w++] = 'i';
        ag[w++] = '=';
        u_itoa(u_mi_pid(), nb);
        while (nb[q] && w < 290) ag[w++] = nb[q++];
        if (t && w < 299) {
            ag[w++] = ' ';
            q = 0;
            while (args[q] && w < 299) ag[w++] = args[q++];
        }
        ag[w] = 0;
        pid = u_crear(pos_arg[0], ag);
    } else {
        pid = u_crear(pos_arg[0], args);
    }
    if (pid <= 0) {
        perr(33, "No se pudo lanzar (nombre o formato).");
        return;
    }
    rc = espera_hijo(v, pid, interactivo);
    if (!u_strcmp(pos_arg[0], "f32")) muestra_sal_fich("/f32sal.tmp");
    {
        char nb[12];
        int w = 0, q = 0;
        rb[w++] = 'r';
        rb[w++] = 'c';
        rb[w++] = '=';
        u_itoa(rc, nb);
        while (nb[q] && w < 30) rb[w++] = nb[q++];
        rb[w] = 0;
    }
    pon(rb);
    if (rc == -9) {
        pon("Interrumpido (Ctrl+C).");
    } else if (rc < -100) {
        perr(33, "No se pudo lanzar (nombre o formato).");
    }
}

/* Sugerencias: prefijo primero, luego contenido (max 4). */
static int sugiere(const char *nom, char dst[4][32]) {
    int n = 0, i;
    for (i = 0; i < NCMDS && n < 4; i++) {
        int k = 0;
        while (nom[k] && CMDS[i].nombre[k] == nom[k]) k++;
        if (nom[k] == 0 && CMDS[i].nombre[k]) {
            u_strcpy(dst[n++], CMDS[i].nombre);
        }
    }
    if (n) return n;
    for (i = 0; i < NCMDS && n < 4; i++) {
        const char *s = CMDS[i].nombre;
        int k = 0, ok = 0;
        if (!u_strcmp(s, nom)) continue;
        while (s[k]) {
            int j = 0;
            while (nom[j] && s[k + j] == nom[j]) j++;
            if (nom[j] == 0 && j > 0) {
                ok = 1;
                break;
            }
            k++;
        }
        if (ok) u_strcpy(dst[n++], CMDS[i].nombre);
    }
    return n;
}

/* Aplica el item seleccionado: sustituye el token actual. */
static void pop_aplica(void) {
    int ts = pos;
    char *it;
    int extra = 0;
    if (!pop_abierto || pop_n <= 0) return;
    if (pop_sel < 0) pop_sel = 0;
    if (pop_sel >= pop_n) pop_sel = pop_n - 1;
    it = pop_items[pop_sel];
    while (ts > 0 && ent[ts - 1] != ' ' && ent[ts - 1] != '\t') ts--;
    /* comillas: si el token empezaba con ", se conserva y se cierra;
       si el item lleva espacios y no habia comilla, se envuelve. */
    {
        int j = 0, solo_esp = 1, citado = 0, con_esp = 0;
        for (j = 0; j < ts; j++) {
            if (ent[j] != ' ' && ent[j] != '\t') {
                solo_esp = 0;
                break;
            }
        }
        if (ent[ts] == '"') {
            citado = 1;
            ts++;
        }
        {
            int li = u_strlen(it), k;
            for (k = 0; k < li; k++) {
                if (it[k] == ' ') {
                    con_esp = 1;
                    break;
                }
            }
            if (solo_esp) extra = 1;
            else if (citado) extra = 2;
            else if (con_esp) extra = 3;
            else if (li > 0 && it[li - 1] != '/' && it[li - 1] != '=') {
                extra = 1;
            }
        }
    }
    {
        int li = u_strlen(it);
        int resto = nent - pos;
        if (ts + li + extra + resto >= NENTB - 1) return;
        {
            int i;
            for (i = resto - 1; i >= 0; i--) ent[ts + li + extra + i] = ent[pos + i];
        }
        {
            int i;
            for (i = 0; i < li; i++) ent[ts + i] = it[i];
        }
        if (extra == 1) {
            ent[ts + li] = ' ';
        } else if (extra == 2) {
            ent[ts + li] = '"';
            ent[ts + li + 1] = ' ';
        } else if (extra == 3) {
            /* envuelve: comilla de apertura antes del item */
            int i;
            for (i = resto + li + 2; i > 0; i--) ent[ts + i] = ent[ts + i - 1];
            ent[ts] = '"';
            ent[ts + li + 1] = '"';
            ent[ts + li + 2] = ' ';
        }
        nent = ts + li + extra + resto;
        ent[nent] = 0;
        pos = ts + li + extra;
    }
    pop_abierto = 0;
}

static void pop_abre(void) {
    int n = pop_construye();
    if (n <= 0) {
        pop_abierto = 1;
        pop_n = 0;
        u_strcpy(pop_titulo, "SIN COINCIDENCIAS");
        pop_sel = 0;
        pop_ini = 0;
        return;
    }
    if (n == 1) {
        pop_n = n;
        pop_sel = 0;
        pop_abierto = 0;
        pop_abre_uno();
        return;
    }
    pop_abierto = 1;
    pop_n = n;
    pop_sel = 0;
    pop_ini = 0;
}

static void pop_abre_uno(void) {
    /* completa directamente la unica coincidencia */
    pop_abierto = 1;
    pop_aplica();
}

/* v2.4-edicion: re-filtra el popup con lo escrito (sin aplicar:
   la unica coincidencia espera su propio TAB). */
static void pop_refresca(void) {
    int n = pop_construye();
    pop_reabre = 0;
    if (n <= 0) {
        pop_abierto = 0;
        pop_n = 0;
        pop_sel = 0;
        pop_ini = 0;
        return;
    }
    pop_abierto = 1;
    pop_n = n;
    pop_sel = 0;
    pop_ini = 0;
}

static void hist_guarda_ent(void) {
    int l = u_strlen(ent), i;
    if (!l) return;
    if (nhist > 0 && !u_strcmp(hist[nhist - 1], ent)) {
        hh = nhist;
        return;
    }
    if (nhist < NHIST) {
        u_strcpy(hist[nhist++], ent);
    } else {
        for (i = 0; i < NHIST - 1; i++) u_strcpy(hist[i], hist[i + 1]);
        u_strcpy(hist[NHIST - 1], ent);
    }
    hist_guardar();
    hh = nhist;
}

static void hist_recupera(void) {
    if (hh >= 0 && hh < nhist) {
        u_strcpy(ent, hist[hh]);
        nent = u_strlen(ent);
        pos = nent;
    } else {
        ent[0] = 0;
        nent = 0;
        pos = 0;
    }
}

/* v2.5-historial: persiste en /historial.txt (una linea por comando).
   Sin disco vive solo la sesion, como todo lo demas. */
#define HIST_RUTA "/historial.txt"

static void hist_guardar(void) {
    UFILE *f;
    int i;
    f = u_fopen(HIST_RUTA, "w");
    if (!f) return;
    for (i = 0; i < nhist; i++) {
        int q = 0;
        while (hist[i][q]) q++;
        if (!q) continue;
        u_fwrite(hist[i], q, f);
        u_fwrite("\n", 1, f);
    }
    u_fclose(f);
}

static void hist_cargar(void) {
    static char buf[NHIST * (NENTB + 1)];
    UFILE *f;
    int tam, n, p = 0, t;
    nhist = 0;
    hh = 0;
    f = u_fopen(HIST_RUTA, "r");
    if (!f) return;
    tam = u_fsize(f);
    if (tam < 0) {
        u_fclose(f);
        return;
    }
    if (tam > (int)sizeof(buf) - 1) tam = (int)sizeof(buf) - 1;
    n = u_fread(buf, tam, f);
    u_fclose(f);
    if (n <= 0) return;
    while (p < n && nhist < NHIST) {
        t = 0;
        while (p < n && buf[p] != '\n' && t < NENTB - 1)
            hist[nhist][t++] = buf[p++];
        hist[nhist][t] = 0;
        while (p < n && buf[p] != '\n') p++;
        if (p < n) p++;
        if (t) nhist++;
    }
    hh = nhist;
}

static void inserta_cp(unsigned cp) {
    char tmp[5];
    int w = ut_enc(tmp, 5, cp), i;
    if (!w) return;
    if (nent + w >= NENTB - 1) return;
    for (i = nent; i >= pos; i--) ent[i + w] = ent[i];
    for (i = 0; i < w; i++) ent[pos + i] = tmp[i];
    nent += w;
    pos += w;
}

static void borra_antes(void) {
    if (pos <= 0) return;
    {
        int a = ut_anterior(ent, pos), i;
        for (i = a; i <= nent; i++) ent[i] = ent[i + (pos - a)];
        nent -= pos - a;
        pos = a;
    }
}

static void borra_en(void) {
    int s;
    if (pos >= nent) return;
    s = ut_siguiente(ent, pos);
    {
        int i;
        for (i = pos; i <= nent; i++) ent[i] = ent[i + (s - pos)];
        nent -= s - pos;
    }
}

/* v2.4-edicion: atajos propios con UTF-8 (nunca parten caracteres). */
static int es_blanco_ed(char c) {
    return c == ' ' || c == '\t';
}

/* Ctrl+W: borra la palabra anterior al cursor. */
static void borra_palabra_antes(void) {
    int fin = pos, n, i;
    while (fin > 0) {
        int a = ut_anterior(ent, fin);
        if (!es_blanco_ed(ent[a])) break;
        fin = a;
    }
    while (fin > 0) {
        int a = ut_anterior(ent, fin);
        if (es_blanco_ed(ent[a])) break;
        fin = a;
    }
    n = pos - fin;
    if (n <= 0) return;
    for (i = fin; i <= nent; i++) ent[i] = ent[i + n];
    nent -= n;
    pos = fin;
}

/* Ctrl+U: borra desde el inicio hasta el cursor. */
static void borra_hasta_ini(void) {
    int i, n = pos;
    if (n <= 0) return;
    for (i = 0; i <= nent; i++) ent[i] = ent[i + n];
    nent -= n;
    pos = 0;
}

/* Ctrl+K: borra desde el cursor hasta el final. */
static void borra_hasta_fin(void) {
    if (pos < nent) {
        ent[pos] = 0;
        nent = pos;
    }
}

/* Caracteres en s[0..pos): columna del cursor de edicion. */
static int cuenta_hasta(const char *s, int pos) {
    int n = 0, p = 0;
    if (pos < 0) pos = 0;
    while (p < pos && s[p]) {
        p = ut_siguiente(s, p);
        n++;
    }
    return n;
}

/* Lineas de historial que caben en la ventana (filas de pantalla). */
static int vis_lineas(ug_win_t *v) {
    int vis = (v->h - UG_CHROME - 24) / UG_FH;
    return vis < 1 ? 1 : vis;
}

/* Columnas de texto que caben por fila (margenes de 4 px). */
static int ancho_cols(ug_win_t *v) {
    int c = (v->w - 8) / UG_FW;
    return c < 8 ? 8 : c;
}

/* Columnas (caracteres, no bytes) de s. */
static int cuenta_cols(const char *s) {
    int n = 0, p = 0;
    while (s[p]) {
        p = ut_siguiente(s, p);
        n++;
    }
    return n;
}

/* Filas de pantalla que ocupa s envuelta a cols columnas. */
static int filas_de(const char *s, int cols) {
    int n = cuenta_cols(s);
    int f = (n + cols - 1) / cols;
    return f < 1 ? 1 : f;
}

/* Pinta s envuelta a cols columnas desde (x0, *py); avanza *py por
   fila. Como en bash: la continuacion empieza en x0. Sin partir
   multibyte ni superar el tope de ug_texto. */
static void pinta_envuelto(ug_win_t *v, const char *s, int x0, int *py,
                           int cols, int color) {
    int bi = 0;
    if (!s[0]) {
        *py += UG_FH;
        return;
    }
    while (s[bi]) {
        char fila[208];
        int t = 0, c = 0;
        while (s[bi] && c < cols && t < 200) {
            int av = 0;
            ut_dec(s + bi, 4, &av);
            if (av <= 0) av = 1;
            if (c + 1 > cols || t + av > 200) break;
            {
                int k;
                for (k = 0; k < av; k++) fila[t++] = s[bi + k];
            }
            bi += av;
            c++;
        }
        fila[t] = 0;
        ug_texto(v, x0, *py, fila, color);
        *py += UG_FH;
    }
}

static void dibuja_term(ug_win_t *v) {
    int vis = vis_lineas(v), li;
    int cols = ancho_cols(v);
    /* linea de edicion = prompt + entrada (una sola cadena) */
    char pli[NENTB + 64];
    int plen, q = 0, tot_cols, fil_ent, hist_rows, ini;
    ug_comienza(v);
    ug_limpia(v, T_VENT_FONDO);
    if (vis < 1) vis = 1;
    plen = prompt(pli, (int)sizeof(pli));
    while (ent[q] && plen < (int)sizeof(pli) - 1) pli[plen++] = ent[q++];
    pli[plen] = 0;
    tot_cols = cuenta_cols(pli);
    fil_ent = (tot_cols + cols - 1) / cols;
    if (fil_ent < 1) fil_ent = 1;
    hist_rows = vis - fil_ent + 1;
    if (hist_rows < 0) hist_rows = 0;
    {
        /* Ventana de historial por FILAS de pantalla: retrocede desde
           el fondo hasta llenar hist_rows (antes eran lineas
           completas y el prompt se salia por abajo). */
        int tot = 0, k;
        for (k = 0; k < nlin; k++) tot += filas_de(pant[k], cols);
        {
            int maxdes = tot > hist_rows ? tot - hist_rows : 0;
            if (desplaza > maxdes) desplaza = maxdes;
            if (desplaza < 0) desplaza = 0;
        }
        /* salta lineas enteras desde el fondo hasta el desplazamiento */
        ini = nlin;
        tot = 0;
        while (ini > 0 && tot + filas_de(pant[ini - 1], cols) <=
               hist_rows + desplaza) {
            tot += filas_de(pant[ini - 1], cols);
            ini--;
        }
        /* si el hueco no cuadra por lineas enteras, avanza una mas */
        if (ini > 0 && tot < hist_rows + desplaza) {
            ini--;
        }
    }
    {
        int y = 4, usado = 0;
        /* salta las filas desplazadas dentro de la primera linea:
           la seleccion cubre las ultimas (hist_rows+desplaza) filas;
           se ocultan las desplaza del fondo y se dibujan hist_rows. */
        int salto = 0, k;
        {
            int tot = 0;
            for (k = ini; k < nlin; k++) tot += filas_de(pant[k], cols);
            if (tot > hist_rows + desplaza)
                salto = tot - (hist_rows + desplaza);
        }
        for (li = ini; li < nlin && usado < hist_rows; li++) {
            int f = filas_de(pant[li], cols);
            if (salto >= f) {
                salto -= f;
                continue;
            }
            if (salto > 0) {
                /* empieza a mitad de linea: pinta desde esa fila */
                const char *s = pant[li];
                int bi = 0, omite = salto;
                while (omite > 0 && s[bi]) {
                    int cc = 0;
                    while (s[bi] && cc < cols) {
                        int av = 0;
                        ut_dec(s + bi, 4, &av);
                        if (av <= 0) av = 1;
                        bi += av;
                        cc++;
                    }
                    omite--;
                }
                {
                    int yy = y;
                    pinta_envuelto(v, s + bi, 4, &yy, cols, C_GRIS);
                    usado += yy - y ? (yy - y) / UG_FH : 0;
                    y = yy;
                }
                salto = 0;
                continue;
            }
            {
                int yy = y;
                pinta_envuelto(v, pant[li], 4, &yy, cols, C_GRIS);
                usado += (yy - y) / UG_FH;
                y = yy;
            }
        }
        /* linea de edicion (prompt + entrada, con ajuste) */
        {
            int yb = y;
            pinta_envuelto(v, pli, 4, &yb, cols, C_BLANCO);
            /* el prompt hereda su verde: se repinta encima
               (puede ocupar varias filas si es largo) */
            {
                char pr[64];
                int c = 0, bi = 0, yy = y;
                prompt(pr, (int)sizeof(pr));
                while (pr[bi]) {
                    char fila[68];
                    int t = 0, cc = 0;
                    while (pr[bi] && cc < cols - c && t < 60) {
                        fila[t++] = pr[bi++];
                        cc++;
                    }
                    fila[t] = 0;
                    if (t > 0)
                        ug_texto(v, 4 + c * UG_FW, yy, fila,
                                 C_VERDE_CLARO);
                    c += cc;
                    if (pr[bi]) {
                        yy += UG_FH;
                        c = 0;
                    }
                }
            }
            if (v->foco && !pop_abierto) {
                /* columna absoluta del cursor: prompt + edicion */
                char pr[64];
                int plc, ce, ab, fr, fc;
                prompt(pr, (int)sizeof(pr));
                plc = cuenta_cols(pr);
                ce = cuenta_hasta(ent, pos);
                ab = plc + ce;
                fr = cols ? ab / cols : 0;
                fc = cols ? ab % cols : 0;
                ug_relleno(v, 4 + fc * UG_FW, y + fr * UG_FH, 2,
                           UG_FH, C_BLANCO);
            }
        }
    }

    /* selector TAB */
    if (pop_abierto) {
        int filas = (v->h - 60) / UG_FH - 2;
        int x0 = 4, w0 = v->w - 8, nvis, r;
        if (filas > 6) filas = 6;
        if (filas < 2) filas = 2;
        {
            int yb = v->h - UG_CHROME - (filas + 2) * UG_FH - 4;
            if (yb < 20) yb = 20;
            ug_relleno(v, x0, yb, w0, (filas + 2) * UG_FH, C_NEGRO);
            ug_rect(v, x0, yb, w0, (filas + 2) * UG_FH, C_CYAN);
            ug_texto(v, x0 + 4, yb + 2, pop_titulo, C_AMARILLO);
            if (pop_sel < pop_ini) pop_ini = pop_sel;
            if (pop_sel >= pop_ini + filas) pop_ini = pop_sel - filas + 1;
            nvis = pop_n - pop_ini;
            if (nvis > filas) nvis = filas;
            for (r = 0; r < nvis; r++) {
                int yy = yb + UG_FH + r * UG_FH;
                if (pop_ini + r == pop_sel)
                    ug_relleno(v, x0 + 1, yy, w0 - 2, UG_FH, C_AZUL);
                ug_texto(v, x0 + 8, yy,
                         pop_ini + r == pop_sel ? "> " : "  ", C_BLANCO);
                ug_texto(v, x0 + 24, yy, pop_items[pop_ini + r],
                         C_BLANCO);
            }
            if (pop_n > filas)
                ug_texto(v, x0 + w0 - 40, yb + 2, "...", C_GRIS);
        }
    }
    ug_fin(v);
}

int main(void) {
    const char *a = u_args();
    ug_win_t v;
    ug_ev_t ev;
    int srv = 0;
    while (*a == ' ') a++;
    srv = u_atoi(a);
    if (srv <= 0) return 99;
    ent[0] = 0;
    if (ug_abre(&v, srv, 480, 320, "terminal")) return 98;
    ug_edit(&v, 1);   /* TAB y ESC para autocompletar */
    hist_cargar();
    pon("Terminal FacilOS32 (escribe ayuda)");
    for (;;) {
        int t = ug_evento(&v, &ev, 1);
        int i;
        if (t == UG_EV_SALIR) return 0;
        if (t == UG_EV_TECLA) {
            int k = ev.tecla;
            /* v2.4-edicion: atajos Ctrl propios (el driver los trae
               como 0xE100+letra, con May 0xE200+letra). Solo se
               atienden los definidos; el resto se ignora. */
            if ((k >= 0xE100 && k <= 0xE119) ||
                (k >= 0xE200 && k <= 0xE219)) {
                int idx = k >= 0xE200 ? k - 0xE200 : k - 0xE100;
                if (idx == 0 || idx == 4 || idx == 22 ||
                    idx == 20 || idx == 10 || idx == 2 || idx == 11)
                    pop_abierto = 0;
                if (idx == 0) pos = 0;          /* Ctrl+A inicio */
                else if (idx == 4) pos = nent;  /* Ctrl+E fin */
                else if (idx == 11) {           /* Ctrl+L limpia */
                    op_limpiar(0);
                    desplaza = 0;
                }
                else if (idx == 22) borra_palabra_antes();
                else if (idx == 20) borra_hasta_ini();
                else if (idx == 10) borra_hasta_fin();
                else if (idx == 2) {
                    /* Ctrl+C sin hijo: cancela la linea (como en
                       cualquier SO: ^C y linea nueva). */
                    ent[0] = 0;
                    nent = 0;
                    pos = 0;
                    pop_reabre = 0;
                    pon("^C");
                }
            }
            /* v2.2-editor: teclas con modificador del driver:
               ctrl+letra y ctrl+retroceso se ignoran aqui
               (salvo los atajos de arriba);
               may+especial = base. */
            if ((k >= 0xE100 && k <= 0xE219) || k == 0x7F) continue;
            if ((k >= 0x301 && k <= 0x30A) ||
                (k >= 0x501 && k <= 0x50A) ||
                (k >= 0x701 && k <= 0x70A))
                k &= 0x1FF;
            if (pop_abierto) {
                if (k == TEC_ARRIBA_U) {
                    if (pop_sel > 0) pop_sel--;
                    continue;
                } else if (k == TEC_ABAJO_U) {
                    if (pop_sel < pop_n - 1) pop_sel++;
                    continue;
                } else if (k == 13) {
                    if (pop_n > 0) pop_aplica();
                    else pop_abierto = 0;
                    continue;
                } else if (k == 27) {
                    pop_abierto = 0;
                    continue;
                } else if (k == 9) {
                    /* v2.4-edicion: con una sola opcion la aplica;
                       con varias sigue ciclando. */
                    if (pop_n == 1) pop_aplica();
                    else if (pop_n > 1) {
                        pop_sel++;
                        if (pop_sel >= pop_n) pop_sel = 0;
                    }
                    continue;
                } else if (k == 8 || k == TEC_SUPR_U) {
                    /* v2.4-edicion: el popup sigue a lo escrito */
                    pop_reabre = 1;
                    pop_abierto = 0;
                } else if (k == TEC_IZQ_U || k == TEC_DER_U ||
                           k == TEC_INICIO_U ||
                           k == TEC_FIN_U) {
                    pop_abierto = 0;
                } else if (k >= 32) {
                    /* v2.4-edicion: el popup sigue a lo escrito */
                    pop_reabre = 1;
                    pop_abierto = 0;
                } else {
                    continue;
                }
            }
            if (k == 13) {
                char eco[NENTB + 64];
                char prb[64];
                int e = 0, q = 0, qp;
                qp = prompt(prb, (int)sizeof(prb));
                while (q < qp && e < NENTB + 62) eco[e++] = prb[q++];
                for (i = 0; i < nent && e < NENTB + 62; i++)
                    eco[e++] = ent[i];
                eco[e] = 0;
                pon(eco);
                hist_guarda_ent();
                {
                    char ln[NENTB + 1];
                    for (i = 0; i <= nent; i++) ln[i] = ent[i];
                    ejecuta(&v, ln);
                    if (!v.vivo) return 0;
                }
                ent[0] = 0;
                nent = 0;
                pos = 0;
                hay_borrador = 0;
                pop_reabre = 0;
            } else if (k == 8) {
                borra_antes();
                if (pop_reabre) pop_refresca();
            } else if (k == TEC_SUPR_U) {
                borra_en();
                if (pop_reabre) pop_refresca();
            } else if (k == TEC_IZQ_U) {
                pos = ut_anterior(ent, pos);
            } else if (k == TEC_DER_U) {
                pos = ut_siguiente(ent, pos);
                if (pos > nent) pos = nent;
            } else if (k == TEC_INICIO_U) {
                pos = 0;
            } else if (k == TEC_FIN_U) {
                pos = nent;
            } else if (k == TEC_ARRIBA_U) {
                if (hh > 0) {
                    if (hh == nhist && !hay_borrador) {
                        u_strcpy(borrador, ent);
                        hay_borrador = 1;
                    }
                    hh--;
                    u_strcpy(ent, hist[hh]);
                    nent = u_strlen(ent);
                    pos = nent;
                }
            } else if (k == TEC_ABAJO_U) {
                if (hh < nhist) {
                    hh++;
                    if (hh == nhist) {
                        if (hay_borrador) {
                            u_strcpy(ent, borrador);
                            hay_borrador = 0;
                        } else {
                            ent[0] = 0;
                        }
                        nent = u_strlen(ent);
                        pos = nent;
                    } else {
                        hist_recupera();
                    }
                }
            } else if (k == TEC_REPAG_U) {
                /* Sube una pagina del historial de salida. */
                desplaza += vis_lineas(&v);
            } else if (k == TEC_AVPA_U) {
                /* Baja hacia lo mas reciente. */
                desplaza -= vis_lineas(&v);
                if (desplaza < 0) desplaza = 0;
            } else if (k == 9) {
                pop_abre();
            } else if (k == 27) {
                ent[0] = 0;
                nent = 0;
                pos = 0;
                pop_reabre = 0;
            } else if (k >= 32 && k != 0x7F &&
                       !(k >= 0x101 && k <= 0x10A) &&
                       !(k >= 0xE000 && k <= 0xE004) &&
                       !(k >= 0xE100 && k <= 0xE219) &&
                       !(k >= 0x300 && k <= 0x7FF)) {
                inserta_cp((unsigned)k);
                if (pop_reabre) pop_refresca();
            }
        } else if (t == UG_EV_RATON) {
            /* Rueda: desplaza el historial (3 lineas por paso). */
            if (ev.rueda > 0) desplaza += ev.rueda * 3;
            else if (ev.rueda < 0) {
                desplaza += ev.rueda * 3;
                if (desplaza < 0) desplaza = 0;
            }
        } else if (t == UG_EV_DRAW) {
            dibuja_term(&v);
        } else if (t == UG_EV_FOCO) {
            /* el cursor se dibuja segun foco en DRAW */
        }
        (void)i;
    }
}

/* ---- autocompletado visual TAB (v2.2) ---- */

static int empieza_con(const char *s, const char *pref) {
    int i = 0;
    while (pref[i] && s[i] == pref[i]) i++;
    return !pref[i];
}

/* Construye el popup segun ent[0..pos]. Devuelve nº° items (0=cierra). */
static int pop_construye(void) {
    int ts = pos, ti = 0, i;
    char tok[128];
    int tl = 0;
    while (ts > 0 && ent[ts - 1] != ' ' && ent[ts - 1] != '\t') ts--;
    /* indice del token: cuenta separadores antes de ts */
    for (i = 0; i < ts; i++) {
        if ((ent[i] == ' ' || ent[i] == '\t') &&
            (i + 1 >= ts || (ent[i + 1] != ' ' && ent[i + 1] != '\t')))
            ti++;
    }
    while (tl < 127 && ts + tl < pos) {
        tok[tl] = ent[ts + tl];
        tl++;
    }
    tok[tl] = 0;
    /* quita comilla inicial para el prefijo */
    {
        char pref[128];
        int p = 0, q = (tok[0] == '"') ? 1 : 0;
        while (tok[q] && p < 127) pref[p++] = tok[q++];
        pref[p] = 0;
        if (ti == 0) {
            int n = 0;
            u_strcpy(pop_titulo, "COMANDOS");
            for (i = 0; i < NCMDS && n < NPOP; i++) {
                if (!pref[0] || empieza_con(CMDS[i].nombre, pref)) {
                    u_strcpy(pop_items[n++], CMDS[i].nombre);
                }
            }
            return n;
        }
        /* comando de la linea */
        {
            char cn[32];
            int c = 0, wskip = 0;
            while (ent[wskip] == ' ' || ent[wskip] == '\t') wskip++;
            while (ent[wskip] && ent[wskip] != ' ' && ent[wskip] != '\t' &&
                   c < 31)
                cn[c++] = ent[wskip++];
            cn[c] = 0;
            {
                int id = busca_cmd(cn);
                int eq = -1;
                for (i = 0; pref[i]; i++) {
                    if (pref[i] == '=') eq = i;
                }
                if (eq >= 0) {
                    /* nombre=valor: completa valores o nada */
                    char nn2[32];
                    int k = 0;
                    while (k < eq && k < 31) {
                        nn2[k] = pref[k];
                        k++;
                    }
                    nn2[k] = 0;
                    if (id >= 0) {
                        int j;
                        for (j = 0; j < CMDS[id].npars; j++) {
                            if (!u_strcmp(CMDS[id].pars[j].nombre, nn2)) {
                                const char *vv = CMDS[id].pars[j].valores;
                                const char *vpref = pref + eq + 1;
                                int n = 0;
                                u_strcpy(pop_titulo, "VALORES");
                                while (*vv && n < NPOP) {
                                    int w = 0;
                                    char it[32];
                                    while (*vv && *vv != '|' && w < 31)
                                        it[w++] = *vv++;
                                    it[w] = 0;
                                    if (*vv == '|') vv++;
                                    if (empieza_con(it, vpref))
                                        u_strcpy(pop_items[n++], it);
                                }
                                return n;
                            }
                        }
                    }
                    return 0;
                }
                /* ¿es prefijo de parametro (letras, sin / ni espacios)? */
                {
                    int verspre = 1, k;
                    for (k = 0; pref[k]; k++) {
                        char ch = pref[k];
                        if (!(ch == '_' || (ch >= 'a' && ch <= 'z'))) {
                            verspre = 0;
                            break;
                        }
                    }
                    if (verspre && id >= 0 && CMDS[id].npars > 0) {
                        int n = 0, j;
                        u_strcpy(pop_titulo, "OPCIONES");
                        for (j = 0; j < CMDS[id].npars && n < NPOP; j++) {
                            if (empieza_con(CMDS[id].pars[j].nombre,
                                            pref)) {
                                int t = 0, w = 0;
                                while (CMDS[id].pars[j].nombre[w] &&
                                       t < 60) {
                                    pop_items[n][t] =
                                        CMDS[id].pars[j].nombre[w];
                                    t++;
                                    w++;
                                }
                                pop_items[n][t++] = '=';
                                pop_items[n][t] = 0;
                                n++;
                            }
                        }
                        if (n) return n;
                    }
                }
                if (id < 0) return 0;
                /* manual/ayuda completan comandos (y ayuda,
                   ademas, categorias) */
                if (!u_strcmp(cn, "manual") || !u_strcmp(cn, "ayuda")) {
                    int n = 0;
                    u_strcpy(pop_titulo, "COMANDOS");
                    for (i = 0; i < NCMDS && n < NPOP; i++) {
                        if (empieza_con(CMDS[i].nombre, pref))
                            u_strcpy(pop_items[n++], CMDS[i].nombre);
                    }
                    if (!u_strcmp(cn, "ayuda")) {
                        int j;
                        u_strcpy(pop_titulo, "AYUDA");
                        for (i = 0; i < NCMDS && n < NPOP; i++) {
                            int hay = 0;
                            for (j = 0; j < n; j++) {
                                if (!u_strcmp(pop_items[j],
                                              CMDS[i].categoria)) {
                                    hay = 1;
                                    break;
                                }
                            }
                            if (!hay &&
                                empieza_con(CMDS[i].categoria,
                                            pref))
                                u_strcpy(pop_items[n++],
                                         CMDS[i].categoria);
                        }
                    }
                    return n;
                }
                /* rutas: separa dir/prefijo por ultimo / */
                {
                    int slash = -1, k;
                    for (k = 0; pref[k]; k++) {
                        if (pref[k] == '/') slash = k;
                    }
                    if (slash >= 0) {
                        char part[128];
                        char pf[64];
                        int dd;
                        char bb[32];
                        for (k = 0; k <= slash && k < 127; k++)
                            part[k] = pref[k];
                        part[k] = 0;
                        {
                            int w = 0;
                            k = slash + 1;
                            while (pref[k] && w < 63) pf[w++] = pref[k++];
                            pf[w] = 0;
                        }
                        if (resuelve(part, &dd, bb)) return 0;
                        {
                            /* part es dir (acaba en /): lista ahi */
                            int ddx = dd, t2 = 0;
                            if (bb[0]) {
                                int ix = busca_en(dd, bb, &t2);
                                if (ix < 0 || t2 != 1) return 0;
                                ddx = ix;
                            }
                            u_strcpy(pop_titulo, "RUTA");
                            {
                                int nn2 = 0, kk = 0, n2 = 0;
                                udir_t d2;
                                int lp = 0;
                                while (pf[lp]) lp++;
                                while (nn2 < NPOP &&
                                       lista_hijo(ddx, kk, &d2) >= 0) {
                                    int m = 0;
                                    while (m < lp && d2.nombre[m] == pf[m])
                                        m++;
                                    if (m == lp) {
                                        int t = 0;
                                        for (k = 0; k <= slash && t < 40; k++)
                                            pop_items[nn2][t++] = pref[k];
                                        {
                                            int w = 0;
                                            while (d2.nombre[w] && t < 60) {
                                                pop_items[nn2][t++] =
                                                    d2.nombre[w++];
                                            }
                                        }
                                        if (d2.tipo == 1 && t < 62)
                                            pop_items[nn2][t++] = '/';
                                        pop_items[nn2][t] = 0;
                                        nn2++;
                                    }
                                    kk++;
                                    if (kk > 200) break;
                                }
                                (void)n2;
                                return nn2;
                            }
                        }
                    }
                    /* sin /: completa en el dir del contexto */
                    {
                        /* para el primer posicional de comandos de
                           archivo/carpeta, o valores de ruta */
                        int dctx = cwd_idx;
                        u_strcpy(pop_titulo, "RUTA");
                        {
                            int nn2 = 0, kk = 0;
                            udir_t d2;
                            int lp = 0;
                            while (pref[lp]) lp++;
                            while (nn2 < NPOP &&
                                   lista_hijo(dctx, kk, &d2) >= 0) {
                                int m = 0;
                                while (m < lp && d2.nombre[m] == pref[m])
                                    m++;
                                if (m == lp) {
                                    int t = 0;
                                    while (d2.nombre[t] && t < 60) {
                                        pop_items[nn2][t] = d2.nombre[t];
                                        t++;
                                    }
                                    if (d2.tipo == 1 && t < 62)
                                        pop_items[nn2][t++] = '/';
                                    pop_items[nn2][t] = 0;
                                    nn2++;
                                }
                                kk++;
                                if (kk > 200) break;
                            }
                            return nn2;
                        }
                    }
                }
            }
        }
    }
    return 0;
}

/* ---- despacho ---- */

static void ejecuta(ug_win_t *v, const char *ln) {
    /* Varios comandos con | (secuencial, sin tuberia de datos: cada
       uno escribe a consola en orden). Respeta "...". Un salir en
       la cadena es el ultimo efecto. */
    char seg[NENTB + 1];
    int p = 0, ini = 0, com = 0;
    v_term = v;
    for (;;) {
        char c = ln[p];
        if (c == '"') com = !com;
        if ((c == '|' && !com) || !c) {
            int k, t = 0, es_salir = 0, j = 0;
            char nm[32];
            for (k = ini; k < p && t < NENTB; k++) seg[t++] = ln[k];
            seg[t] = 0;
            while (seg[j] == ' ' || seg[j] == '\t') j++;
            {
                int w = 0;
                while (seg[j] && seg[j] != ' ' && seg[j] != '\t' &&
                       w < 31)
                    nm[w++] = seg[j++];
                nm[w] = 0;
            }
            if (nm[0]) {
                es_salir = !u_strcmp(nm, "salir");
                ejecuta_uno(v, seg);
                if (es_salir) return;
            }
            if (!c) break;
            ini = p + 1;
        }
        if (!ln[p]) break;
        p++;
    }
}

static void ejecuta_uno(ug_win_t *v, const char *ln) {
    int id, bad = 0, mal = 0, motivo = 0;
    char cmd[32];
    int i = 0;
    v_term = v;
    while (ln[i] == ' ') i++;
    {
        int j = 0;
        while (ln[i] && ln[i] != ' ' && j < 31) cmd[j++] = ln[i++];
        cmd[j] = 0;
    }
    if (!cmd[0]) return;
    id = busca_cmd(cmd);
    if (id >= 0 && !u_strcmp(CMDS[id].nombre, "escribir_archivo")) {
        /* Texto libre (puede llevar =, comillas y \n): se deriva en
           crudo sin trocear ni validar parametros. */
        int q = 0;
        while (ln[q] && q < NENTB) {
            ln_cruda[q] = ln[q];
            q++;
        }
        ln_cruda[q] = 0;
        op_escribir_archivo(&CMDS[id]);
        return;
    }
    if (id < 0) {
        char sug[4][32];
        int n = sugiere(cmd, sug), k;
        char b[96];
        perr(40, "No se reconoce el comando.");
        if (n) {
            pon("Quisiste decir:");
            for (k = 0; k < n; k++) {
                int t = 0, q = 0;
                b[t++] = '-';
                b[t++] = ' ';
                while (sug[k][q] && t < 90) b[t++] = sug[k][q++];
                b[t] = 0;
                pon(b);
            }
        } else {
            pon("Prueba con ayuda.");
        }
        return;
    }
    {
        int r = trocea(ln);
        if (r == -1) {
            perr(41, "Comillas sin cerrar.");
            return;
        }
        if (r == -2) {
            perr(42, "Demasiados argumentos (m\xc3\xa1ximo 11).");
            return;
        }
    }
    {
        int r = separa(&bad, id);
        if (r == 1) {
            perr(43, "Par\xc3\xa1metro sin nombre antes del =.");
            return;
        }
        if (r == 2) {
            perr(44, "Par\xc3\xa1metro duplicado.");
            return;
        }
        if (r == 3) {
            perr(42, "Demasiados argumentos.");
            return;
        }
    }
    if (npos < CMDS[id].min_pos) {
        perr(10, "Faltan argumentos.");
        pon("Uso:");
        pon(CMDS[id].uso);
        pon("Ejemplo:");
        pon(CMDS[id].ejemplo);
        return;
    }
    if (npos > CMDS[id].max_pos) {
        perr(45, "Sobran argumentos.");
        pon("Uso:");
        pon(CMDS[id].uso);
        return;
    }
    if (valida_pars(&CMDS[id], &mal, &motivo)) {
        if (motivo == 1) {
            char b[96];
            int t = 0, q = 0;
            const char *s = "Par\xc3\xa1metro desconocido: ";
            while (*s && t < 80) b[t++] = *s++;
            while (par_nom[mal][q] && t < 90) b[t++] = par_nom[mal][q++];
            b[t] = 0;
            perr(46, b);
            pon("Uso:");
            pon(CMDS[id].uso);
        } else {
            char b[96];
            int t = 0, q = 0;
            const char *s = "Valor no admitido en ";
            while (*s && t < 70) b[t++] = *s++;
            while (par_nom[mal][q] && t < 90) b[t++] = par_nom[mal][q++];
            b[t] = 0;
            perr(47, b);
        }
        return;
    }
    if (id == 0) {
        if (npos) cmd_ayuda(pos_arg[0]);
        else cmd_ayuda(0);
    } else if (id == 1) {
        cmd_manual(pos_arg[0]);
    } else if (!u_strcmp(cmd, "crear_carpeta")) {
        op_crear_carpeta(&CMDS[id]);
    } else if (!u_strcmp(cmd, "crear_archivo")) {
        op_crear_archivo(&CMDS[id]);
    } else if (!u_strcmp(cmd, "escribir_archivo")) {
        op_escribir_archivo(&CMDS[id]);
    } else if (!u_strcmp(cmd, "eliminar_archivo")) {
        op_eliminar(&CMDS[id], 0);
    } else if (!u_strcmp(cmd, "eliminar_carpeta")) {
        op_eliminar(&CMDS[id], 1);
    } else if (!u_strcmp(cmd, "listar_archivos")) {
        op_listar(&CMDS[id]);
    } else if (!u_strcmp(cmd, "entrar_carpeta")) {
        op_entrar(&CMDS[id]);
    } else if (!u_strcmp(cmd, "salir_carpeta")) {
        op_salir(&CMDS[id]);
    } else if (!u_strcmp(cmd, "mostrar_ruta")) {
        op_ruta(&CMDS[id]);
    } else if (!u_strcmp(cmd, "arbol")) {
        op_arbol(&CMDS[id]);
    } else if (!u_strcmp(cmd, "mostrar_contenido")) {
        op_ver(&CMDS[id]);
    } else if (!u_strcmp(cmd, "editar_archivo")) {
        op_editar(v, &CMDS[id]);
    } else if (!u_strcmp(cmd, "copiar_archivo")) {
        op_copiar(&CMDS[id]);
    } else if (!u_strcmp(cmd, "mover_archivo")) {
        op_mover(&CMDS[id]);
    } else if (!u_strcmp(cmd, "cambiar_nombre")) {
        op_renombrar(&CMDS[id]);
    } else if (!u_strcmp(cmd, "limpiar_pantalla")) {
        op_limpiar(&CMDS[id]);
    } else if (!u_strcmp(cmd, "informacion_sistema")) {
        op_info(&CMDS[id], v);
    } else if (!u_strcmp(cmd, "mostrar_fecha")) {
        op_fecha(&CMDS[id]);
    } else if (!u_strcmp(cmd, "mostrar_hora")) {
        op_hora(&CMDS[id]);
    } else if (!u_strcmp(cmd, "teclado")) {
        op_teclado(&CMDS[id]);
    } else if (!u_strcmp(cmd, "historial")) {
        op_historial(&CMDS[id]);
    } else if (!u_strcmp(cmd, "consola")) {
        op_consola(v, &CMDS[id]);
    } else if (!u_strcmp(cmd, "eco")) {
        op_eco(&CMDS[id]);
    } else if (!u_strcmp(cmd, "ejecutar")) {
        op_ejecutar(v, &CMDS[id]);
    } else if (!u_strcmp(cmd, "red")) {
        op_red(&CMDS[id]);
    } else if (!u_strcmp(cmd, "mostrar_interfaz")) {
        op_mostrar_interfaz(&CMDS[id]);
    } else if (!u_strcmp(cmd, "configurar_ip")) {
        op_configurar_ip(&CMDS[id]);
    } else if (!u_strcmp(cmd, "mostrar_rutas")) {
        op_mostrar_rutas(&CMDS[id]);
    } else if (!u_strcmp(cmd, "comprovar_conexion")) {
        op_comprovar_conexion(&CMDS[id]);
    } else if (!u_strcmp(cmd, "configurar_dhcp")) {
        op_configurar_dhcp(&CMDS[id]);
    } else if (!u_strcmp(cmd, "consultar_dns")) {
        op_consultar_dns(&CMDS[id]);
    } else if (!u_strcmp(cmd, "http")) {
        op_http(&CMDS[id]);
    } else if (!u_strcmp(cmd, "netsurf")) {
        op_netsurf(v, &CMDS[id]);
    } else if (!u_strcmp(cmd, "mostrar_dns")) {
        op_mostrar_dns(&CMDS[id]);
    } else if (!u_strcmp(cmd, "mostrar_video")) {
        op_mostrar_video(&CMDS[id]);
    } else if (!u_strcmp(cmd, "salir")) {
        ug_cierra(v);
    } else if (!u_strcmp(cmd, "procesos")) {
        op_procesos(&CMDS[id]);
    } else if (!u_strcmp(cmd, "memoria")) {
        op_memoria(&CMDS[id]);
    } else if (!u_strcmp(cmd, "formatear")) {
        op_formatear(&CMDS[id]);
    } else if (!u_strcmp(cmd, "verificar_disco")) {
        op_verificar(&CMDS[id]);
    } else if (!u_strcmp(cmd, "repetir")) {
        op_repetir(&CMDS[id]);
    } else if (!u_strcmp(cmd, "esperar")) {
        op_esperar(&CMDS[id]);
    } else if (!u_strcmp(cmd, "ver_inicio")) {
        op_ver_inicio(&CMDS[id]);
    } else if (!u_strcmp(cmd, "ver_final")) {
        op_ver_final(&CMDS[id]);
    } else if (!u_strcmp(cmd, "buscar_texto")) {
        op_buscar_texto(&CMDS[id]);
    } else if (!u_strcmp(cmd, "contar")) {
        op_contar(&CMDS[id]);
    } else if (!u_strcmp(cmd, "descargar_archivo")) {
        op_descargar(&CMDS[id]);
    } else if (!u_strcmp(cmd, "calendario")) {
        op_calendario(&CMDS[id]);
    } else if (!u_strcmp(cmd, "apagar")) {
        op_apagar(&CMDS[id]);
    } else if (!u_strcmp(cmd, "reiniciar")) {
        op_reiniciar(&CMDS[id]);
    }
    (void)i;
}
