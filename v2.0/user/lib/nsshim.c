/* nsshim.c: libc minima freestanding para NetSurf en F32 OS.
 * Firmas ANSI (ver nslibc/*.h); todo delega en u_* o es bucle propio.
 * Sin UNIX/BSD/Linux/Windows: ni CRT, ni POSIX, ni libstdc++. */
#include "ulib.h"
#include "sys.h"
#include "setjmp.h"
#include "time.h"
#include <stdarg.h>

/* ---- heap ---- */
void *malloc(unsigned n) { return u_malloc((int)n); }
void *calloc(unsigned nm, unsigned tam) {
    unsigned long long t = (unsigned long long)nm * tam;
    if (tam && t / tam != nm) return 0;
    return u_calloc((int)nm, (int)tam);
}
void *realloc(void *p, unsigned n) { return u_realloc(p, (int)n); }
void free(void *p) { u_free(p); }
void abort(void) {
    u_print("F32-NetSurf: abort\n");
    sys_salir(99);
    for (;;) {
    }
}
void ns_abort(void) { abort(); }

/* ---- cadenas/memoria ---- */
void *memcpy(void *d, const void *s, unsigned n) {
    return u_memcpy(d, s, (int)n);
}
void *memmove(void *d, const void *s, unsigned n) {
    return u_memmove(d, s, (int)n);
}
int memcmp(const void *a, const void *b, unsigned n) {
    return u_memcmp(a, b, (int)n);
}
void *memset(void *d, int c, unsigned n) {
    return u_memset(d, c, (int)n);
}
void *memchr(const void *s, int c, unsigned n) {
    const unsigned char *p = (const unsigned char *)s;
    unsigned i;
    for (i = 0; i < n; i++)
        if (p[i] == (unsigned char)c) return (void *)(p + i);
    return 0;
}
unsigned strlen(const char *s) { return (unsigned)u_strlen(s); }
int strcmp(const char *a, const char *b) { return u_strcmp(a, b); }
int strncmp(const char *a, const char *b, unsigned n) {
    return u_strncmp(a, b, (int)n);
}
char *strncpy(char *d, const char *s, unsigned n) {
    u_strncpy(d, s, (int)n);
    return d;
}
static int baja(unsigned c) {
    return (c >= 'A' && c <= 'Z') ? (int)(c + ('a' - 'A')) : (int)c;
}
int strncasecmp(const char *a, const char *b, unsigned n) {
    unsigned i;
    for (i = 0; i < n; i++) {
        int ca = baja((unsigned char)a[i]);
        int cb = baja((unsigned char)b[i]);
        if (ca != cb) return ca - cb;
        if (!ca) return 0;
    }
    return 0;
}
int strcasecmp(const char *a, const char *b) {
    return strncasecmp(a, b, 0x7fffffffu);
}
int tolower(int c) { return baja((unsigned)c); }
int toupper(int c) {
    return (c >= 'a' && c <= 'z') ? c - ('a' - 'A') : c;
}
char *strdup(const char *s) {
    unsigned n = 0;
    char *d;
    if (!s) return 0;
    while (s[n]) n++;
    d = (char *)malloc(n + 1u);
    if (!d) return 0;
    for (n = 0; s[n]; n++) d[n] = s[n];
    d[n] = 0;
    return d;
}
char *strchr(const char *s, int c) {
    if (!s) return 0;
    while (*s) {
        if (*s == (char)c) return (char *)s;
        s++;
    }
    return (char)c ? 0 : (char *)s;
}

/* strtol/strtoul 32 bit (long i386 = 32). Base 0 autodetecta. */
static unsigned long xdig(char c, int base, int *ok) {
    unsigned v;
    if (c >= '0' && c <= '9') v = (unsigned)(c - '0');
    else if (c >= 'a' && c <= 'z') v = (unsigned)(c - 'a') + 10u;
    else if (c >= 'A' && c <= 'Z') v = (unsigned)(c - 'A') + 10u;
    else { *ok = 0; return 0; }
    if (v >= (unsigned)base) { *ok = 0; return 0; }
    *ok = 1;
    return v;
}
unsigned long strtoul(const char *s, char **fin, int base) {
    unsigned long v = 0;
    const char *ini = s;
    int neg = 0, dig;
    if (!s) {
        if (fin) *fin = (char *)s;
        return 0;
    }
    while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r') s++;
    if (*s == '-') { neg = 1; s++; }
    else if (*s == '+') s++;
    if (!base) {
        if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) base = 16;
        else if (s[0] == '0') base = 8;
        else base = 10;
    }
    if (base == 16 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    dig = 0;
    while (*s) {
        int good = 0;
        unsigned d = xdig(*s, base, &good);
        if (!good) break;
        if (v > (0xfffffffful - d) / (unsigned)base) {
            v = 0xfffffffful;
            dig = 1;
            while (*++s) {
                xdig(*s, base, &good);
                if (!good) break;
            }
            break;
        }
        v = v * (unsigned)base + d;
        dig = 1;
        s++;
    }
    if (!dig) s = ini;   /* sin digitos: no avanza */
    if (fin) *fin = (char *)s;
    return neg ? 0u - v : v;
}
long strtol(const char *s, char **fin, int base) {
    int neg = 0;
    const char *p = s;
    unsigned long v;
    if (!s) {
        if (fin) *fin = (char *)s;
        return 0;
    }
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
    if (*p == '-') neg = 1;
    v = strtoul(s, fin, base);
    if (neg) {
        if (v > 0x80000000ul) return (long)0x80000000ul;
        return -(long)v;
    }
    if (v > 0x7ffffffful) return 0x7fffffffl;
    return (long)v;
}
int abs(int v) { return v < 0 ? -v : v; }

/* ---- busqueda binaria (aliases) y reloj (time() para BearSSL) ---- */
long long time(long long *t) {
    unsigned int v6[6];
    long y, m, d, hh, mi, ss, era, yoe, doy, doe, days;
    long long secs;
    if (u_reloj(v6)) return -1;
    y = (long)v6[0];
    m = (long)v6[1];
    d = (long)v6[2];
    hh = (long)v6[3];
    mi = (long)v6[4];
    ss = (long)v6[5];
    /* El CMOS da el ano con 2 digitos (ver sc_44): 2000-2099. */
    if (y < 100) y += 2000;
    if (y < 1970 || y > 2105 || m < 1 || m > 12 || d < 1 || d > 31 ||
        hh < 0 || hh > 23 || mi < 0 || mi > 59 || ss < 0 || ss > 60)
        return -1;
    /* days_from_civil (Hinnant), todo 32 bits con signo. */
    y -= m <= 2;
    era = (y >= 0 ? y : y - 399) / 400;
    yoe = y - era * 400;
    doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    days = era * 146097 + doe - 719468;
    secs = (long long)days * 86400LL + (long long)hh * 3600LL +
           (long long)mi * 60LL + (long long)ss;
    if (t) *t = secs;
    return secs;
}

/* ---- gettimeofday para libnsutils (fallback gettimeofday) ----
 * tv_sec via time(); tv_usec via u_ticks (100 Hz -> 10 ms). */
struct F32NS_tv {
    long tv_sec;
    long tv_usec;
};
int gettimeofday(struct F32NS_tv *tv, void *tz) {
    long long s;
    (void)tz;
    if (!tv) return -1;
    s = time(0);
    if (s < 0) return -1;
    tv->tv_sec = (long)s;
    tv->tv_usec = (long)((u_ticks() % 100) * 10000);
    return 0;
}

void *bsearch(const void *key, const void *base, unsigned n,
              unsigned tam,
              int (*cmp)(const void *, const void *)) {
    unsigned lo = 0, hi = n;
    const unsigned char *b = (const unsigned char *)base;
    while (lo < hi) {
        unsigned mid = lo + (hi - lo) / 2u;
        int r = cmp(key, b + mid * tam);
        if (r < 0)
            hi = mid;
        else if (r > 0)
            lo = mid + 1;
        else
            return (void *)(b + mid * tam);
    }
    return 0;
}

/* ---- salida minima (solo debug NDEBUG-fuera; el codigo
   productivo no la usa) ---- */
typedef struct {
    int _ns_fd;
} FILE;

static FILE ns_out;
static FILE ns_err;
FILE *__ns_stdout = &ns_out;
FILE *__ns_stderr = &ns_err;

static void pon_u(unsigned v, unsigned base, int mayus) {
    char b[12];
    int i = 0;
    if (!v) {
        u_print("0");
        return;
    }
    while (v && i < 11) {
        unsigned d = v % base;
        b[i++] = (char)(d < 10 ? '0' + d : (mayus ? 'A' : 'a') + d - 10);
        v /= base;
    }
    while (i > 0) {
        char c[2];
        i--;
        c[0] = b[i];
        c[1] = 0;
        u_print(c);
    }
}

static void pon_txt(const char *s, int n) {
    int i;
    for (i = 0; i < n && s[i]; i++) {
        char c[2];
        c[0] = s[i];
        c[1] = 0;
        u_print(c);
    }
}

int printf(const char *fmt, ...) {
    __builtin_va_list ap;
    int i = 0;
    if (!fmt) return -1;
    __builtin_va_start(ap, fmt);
    while (fmt[i]) {
        if (fmt[i] != '%') {
            char c[2];
            c[0] = fmt[i++];
            c[1] = 0;
            u_print(c);
            continue;
        }
        i++;
        if (fmt[i] == 's') {
            const char *s = __builtin_va_arg(ap, const char *);
            u_print(s ? s : "(null)");
            i++;
        } else if (fmt[i] == 'd' || fmt[i] == 'i') {
            int v = __builtin_va_arg(ap, int);
            if (v < 0) {
                u_print("-");
                v = -v;
            }
            pon_u((unsigned)v, 10u, 0);
            i++;
        } else if (fmt[i] == 'u') {
            pon_u(__builtin_va_arg(ap, unsigned), 10u, 0);
            i++;
        } else if (fmt[i] == 'x') {
            pon_u(__builtin_va_arg(ap, unsigned), 16u, 0);
            i++;
        } else if (fmt[i] == 'X') {
            pon_u(__builtin_va_arg(ap, unsigned), 16u, 1);
            i++;
        } else if (fmt[i] == 'c') {
            char c[2];
            c[0] = (char)__builtin_va_arg(ap, int);
            c[1] = 0;
            u_print(c);
            i++;
        } else if (fmt[i] == 'p') {
            u_print("0x");
            pon_u(__builtin_va_arg(ap, unsigned), 16u, 0);
            i++;
        } else if (fmt[i] == '.' && fmt[i + 1] == '*' &&
                   fmt[i + 2] == 's') {
            int n = __builtin_va_arg(ap, int);
            const char *s = __builtin_va_arg(ap, const char *);
            pon_txt(s ? s : "", n);
            i += 3;
        } else if (fmt[i] == '%') {
            u_print("%");
            i++;
        } else {
            char c[2];
            c[0] = '%';
            c[1] = 0;
            u_print(c);
            if (fmt[i]) {
                c[0] = fmt[i++];
                u_print(c);
            }
        }
    }
    __builtin_va_end(ap);
    return 0;
}

int fprintf(FILE *f, const char *fmt, ...) {
    __builtin_va_list ap;
    int i = 0;
    (void)f;
    if (!fmt) return -1;
    __builtin_va_start(ap, fmt);
    while (fmt[i]) {
        if (fmt[i] != '%') {
            char c[2];
            c[0] = fmt[i++];
            c[1] = 0;
            u_print(c);
            continue;
        }
        i++;
        if (fmt[i] == 's') {
            const char *s = __builtin_va_arg(ap, const char *);
            u_print(s ? s : "(null)");
            i++;
        } else if (fmt[i] == 'd' || fmt[i] == 'i') {
            int v = __builtin_va_arg(ap, int);
            if (v < 0) {
                u_print("-");
                v = -v;
            }
            pon_u((unsigned)v, 10u, 0);
            i++;
        } else if (fmt[i] == 'u') {
            pon_u(__builtin_va_arg(ap, unsigned), 10u, 0);
            i++;
        } else if (fmt[i] == 'x') {
            pon_u(__builtin_va_arg(ap, unsigned), 16u, 0);
            i++;
        } else if (fmt[i] == 'c') {
            char c[2];
            c[0] = (char)__builtin_va_arg(ap, int);
            c[1] = 0;
            u_print(c);
            i++;
        } else if (fmt[i] == 'p') {
            u_print("0x");
            pon_u(__builtin_va_arg(ap, unsigned), 16u, 0);
            i++;
        } else if (fmt[i] == '%') {
            u_print("%");
            i++;
        } else {
            u_print("%");
            if (fmt[i]) {
                char c[2];
                c[0] = fmt[i++];
                u_print(c);
            }
        }
    }
    __builtin_va_end(ap);
    return 0;
}

/* ---- stdin/errno dummy (flex/lex y nsutils los nombran) ---- */
static FILE ns_in;
FILE *__ns_stdin = &ns_in;
int errno = 0;
void exit(int n) {
    u_print("F32-NetSurf: exit\n");
    sys_salir(n);
    for (;;) {
    }
}
int getc(FILE *f) {
    /* El lexer solo escanea cadenas; leer de fichero no existe. */
    (void)f;
    abort();
    return -1;
}

/* ---- snprintf/vsnprintf/sprintf (buffer; %d%i%u%x%X%s%c%%,
   ancho con espacios, .N/.* para %s, modificador l) ----
   Devuelve la longitud que habria escrito (como ANSI) aunque
   trunque o d sea 0/NULL; escribe NUL si n > 0.
   fread/ferror/clearerr: solo para que enlace el lexer flex
   (lee de cadena; si alguna vez leyera de fichero, aborta). */
unsigned fread(void *b, unsigned tam, unsigned n, FILE *f) {
    (void)b;
    (void)tam;
    (void)n;
    (void)f;
    abort();
    return 0;
}
unsigned fwrite(const void *p, unsigned tam, unsigned n, FILE *f) {
    /* Solo consola (stdout/stderr); otro FILE se descarta.
       Existe para el ECHO por defecto del lexer flex. */
    if ((f == __ns_stdout || f == __ns_stderr) && p && tam && n) {
        unsigned i, tot = tam * n;
        for (i = 0; i < tot; i++) {
            char c[2];
            c[0] = ((const char *)p)[i];
            c[1] = 0;
            u_print(c);
        }
        return n;
    }
    return 0;
}
int ferror(FILE *f) {
    (void)f;
    return 0;
}
void clearerr(FILE *f) { (void)f; }
static void bv_ch(char *d, unsigned n, unsigned *t, char c) {
    if (n > *t + 1u) d[*t] = c;
    (*t)++;
}
static void bv_txt(char *d, unsigned n, unsigned *t, const char *s,
                   int max) {
    int i = 0;
    if (!s) s = "(null)";
    while (s[i] && (max < 0 || i < max)) {
        bv_ch(d, n, t, s[i]);
        i++;
    }
}
static void bv_un(char *d, unsigned n, unsigned *t, unsigned v,
                  unsigned base, int mayus, int ancho) {
    char b[12];
    int i = 0, k;
    if (!v) b[i++] = '0';
    while (v && i < 11) {
        unsigned x = v % base;
        b[i++] = (char)(x < 10 ? '0' + x : (mayus ? 'A' : 'a') + x - 10);
        v /= base;
    }
    while (i < ancho && i < 11) b[i++] = ' ';
    for (k = i - 1; k >= 0; k--) bv_ch(d, n, t, b[k]);
}
int vsnprintf(char *d, unsigned n, const char *fmt,
              __builtin_va_list ap) {
    unsigned t = 0;
    int i = 0;
    if (!fmt) return -1;
    while (fmt[i]) {
        if (fmt[i] != '%') {
            bv_ch(d, n, &t, fmt[i++]);
            continue;
        }
        i++;
        {
            int ancho = 0, prec = -1, es_l = 0;
            while (fmt[i] >= '0' && fmt[i] <= '9') {
                ancho = ancho * 10 + (fmt[i] - '0');
                i++;
            }
            if (fmt[i] == '.') {
                i++;
                if (fmt[i] == '*') {
                    prec = __builtin_va_arg(ap, int);
                    i++;
                } else {
                    prec = 0;
                    while (fmt[i] >= '0' && fmt[i] <= '9') {
                        prec = prec * 10 + (fmt[i] - '0');
                        i++;
                    }
                }
            }
            while (fmt[i] == 'l') { es_l = 1; i++; }
            (void)es_l;   /* long i386 = 32 bit: igual que int */
            if (fmt[i] == 's') {
                bv_txt(d, n, &t, __builtin_va_arg(ap, const char *),
                       prec);
                i++;
            } else if (fmt[i] == 'd' || fmt[i] == 'i') {
                int v = __builtin_va_arg(ap, int);
                if (v < 0) {
                    bv_ch(d, n, &t, '-');
                    v = -v;
                }
                bv_un(d, n, &t, (unsigned)v, 10u, 0, ancho);
                i++;
            } else if (fmt[i] == 'u') {
                bv_un(d, n, &t, __builtin_va_arg(ap, unsigned), 10u,
                      0, ancho);
                i++;
            } else if (fmt[i] == 'x') {
                bv_un(d, n, &t, __builtin_va_arg(ap, unsigned), 16u,
                      0, ancho);
                i++;
            } else if (fmt[i] == 'X') {
                bv_un(d, n, &t, __builtin_va_arg(ap, unsigned), 16u,
                      1, ancho);
                i++;
            } else if (fmt[i] == 'c') {
                bv_ch(d, n, &t, (char)__builtin_va_arg(ap, int));
                i++;
            } else if (fmt[i] == '%') {
                bv_ch(d, n, &t, '%');
                i++;
            } else {
                bv_ch(d, n, &t, '%');
                if (fmt[i]) bv_ch(d, n, &t, fmt[i++]);
            }
        }
    }
    if (n > 0u) d[t < n ? t : n - 1u] = 0;
    return (int)t;
}
int snprintf(char *d, unsigned n, const char *fmt, ...) {
    __builtin_va_list ap;
    int r;
    __builtin_va_start(ap, fmt);
    r = vsnprintf(d, n, fmt, ap);
    __builtin_va_end(ap);
    return r;
}
int sprintf(char *d, const char *fmt, ...) {
    __builtin_va_list ap;
    int r;
    __builtin_va_start(ap, fmt);
    r = vsnprintf(d, 0x7fffffffu, fmt, ap);
    __builtin_va_end(ap);
    return r;
}

/* ---- division 64 bit (el link de programas no lleva -lgcc;
   solo aritmetica del compilador, sin llamadas al SO).
   Divisor 0 = 0 (en F32 OS no hay SIGFPE). ---- */
unsigned long long __udivdi3(unsigned long long a,
                             unsigned long long b) {
    unsigned long long q = 0, r = 0;
    int i;
    if (!b) return 0;
    for (i = 63; i >= 0; i--) {
        r = (r << 1) | ((a >> i) & 1u);
        if (r >= b) {
            r -= b;
            q |= (1ull << i);
        }
    }
    return q;
}
unsigned long long __umoddi3(unsigned long long a,
                             unsigned long long b) {
    unsigned long long r = 0;
    int i;
    if (!b) return 0;
    for (i = 63; i >= 0; i--) {
        r = (r << 1) | ((a >> i) & 1u);
        if (r >= b) r -= b;
    }
    return r;
}
long long __divdi3(long long a, long long b) {
    int neg = 0;
    unsigned long long q;
    if (a < 0) { neg = !neg; a = -a; }
    if (b < 0) { neg = !neg; b = -b; }
    q = __udivdi3((unsigned long long)a, (unsigned long long)b);
    return neg ? -(long long)q : (long long)q;
}
long long __moddi3(long long a, long long b) {
    int neg = 0;
    unsigned long long r;
    if (a < 0) { neg = 1; a = -a; }
    if (b < 0) b = -b;
    r = __umoddi3((unsigned long long)a, (unsigned long long)b);
    return neg ? -(long long)r : (long long)r;
}
unsigned long long __divmoddi4(unsigned long long a, unsigned long long b,
                               unsigned long long *rp) {
    if (rp) *rp = __umoddi3(a, b);
    return __udivdi3(a, b);
}

/* ---- v2.5 JS (Duktape): setjmp/longjmp, tiempo UTC, strtod/sscanf
 * y matematicas x87. Sin libm del anfitrion ni libgcc: las primitivas
 * de coma flotante son instrucciones x87 directas (CR0.EM=0 en todo
 * el sistema, tambien en anillo 3). ---- */

__asm__(
    ".globl _setjmp\n"
    "_setjmp:\n"
    "movl 4(%esp), %ecx\n"
    "movl %ebx, 0(%ecx)\n"
    "movl %esi, 4(%ecx)\n"
    "movl %edi, 8(%ecx)\n"
    "movl %ebp, 12(%ecx)\n"
    "movl %esp, 16(%ecx)\n"
    "movl (%esp), %eax\n"
    "movl %eax, 20(%ecx)\n"
    "xorl %eax, %eax\n"
    "ret\n"
    ".globl _longjmp\n"
    "_longjmp:\n"
    "movl 4(%esp), %ecx\n"
    "movl 8(%esp), %eax\n"
    "movl 0(%ecx), %ebx\n"
    "movl 4(%ecx), %esi\n"
    "movl 8(%ecx), %edi\n"
    "movl 12(%ecx), %ebp\n"
    "movl 16(%ecx), %esp\n"
    "addl $4, %esp\n"
    "jmp *20(%ecx)\n"
);

/* ---- tiempo (UTC): inversas de time() de arriba ---- */
static long long f32_dias_civil(long y, unsigned m, unsigned d) {
    long long era;
    unsigned yoe, doy, doe;
    y -= (m <= 2);
    era = (y >= 0 ? y : y - 399) / 400;
    yoe = (unsigned)(y - era * 400);
    doy = (153 * (m + (m > 2 ? -3u : 9u)) + 2) / 5 + d - 1;
    doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097LL + (long long)doe - 719468LL;
}

static void f32_civil_dias(long long z, long *yy, unsigned *mm,
                           unsigned *dd) {
    long long era, doe;
    unsigned yoe, doy, mp;
    long y;
    z += 719468;
    era = (z >= 0 ? z : z - 146096) / 146097;
    doe = (unsigned long long)(z - era * 146097);
    yoe = (unsigned)((doe - doe / 1460 + doe / 36524 - doe / 146096) / 365);
    y = (long)yoe + era * 400;
    doy = (unsigned)(doe - (365 * yoe + yoe / 4 - yoe / 100));
    mp = (5 * doy + 2) / 153;
    *dd = doy - (153 * mp + 2) / 5 + 1;
    *mm = mp + (mp < 10 ? 3 : (unsigned)-9);
    *yy = y + (*mm <= 2);
}

static struct tm *f32_rellena_tm(struct tm *t, const time_t *tt) {
    long long secs = *tt, dias = secs / 86400LL, resto = secs % 86400LL;
    long y, ydi;
    unsigned m, d;
    if (resto < 0) {
        resto += 86400LL;
        dias--;
    }
    f32_civil_dias(dias, &y, &m, &d);
    t->tm_year = (int)(y - 1900);
    t->tm_mon = (int)m - 1;
    t->tm_mday = (int)d;
    t->tm_hour = (int)(resto / 3600);
    t->tm_min = (int)((resto % 3600) / 60);
    t->tm_sec = (int)(resto % 60);
    t->tm_wday = (int)(((dias + 4) % 7 + 7) % 7);   /* 1970-01-01 = jue(4) */
    ydi = (long)(dias - f32_dias_civil(y, 1, 1));
    t->tm_yday = (int)ydi;
    t->tm_isdst = 0;
    return t;
}

struct tm *gmtime(const time_t *t) {
    static struct tm tmv;
    if (!t) return 0;
    return f32_rellena_tm(&tmv, t);
}

struct tm *localtime(const time_t *t) {
    static struct tm tmv;
    if (!t) return 0;
    return f32_rellena_tm(&tmv, t);
}

time_t mktime(struct tm *t) {
    long long dias;
    if (!t) return (time_t)-1;
    dias = f32_dias_civil((long)t->tm_year + 1900,
                           (unsigned)(t->tm_mon + 1),
                           (unsigned)t->tm_mday);
    return (time_t)(dias * 86400LL + (long long)t->tm_hour * 3600LL +
                    (long long)t->tm_min * 60LL + (long long)t->tm_sec);
}

double difftime(time_t a, time_t b) {
    return (double)(a - b);
}

/* ---- strtod / sscanf minimos ---- */
static int f32_es_ws(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' ||
           c == '\f';
}
static int f32_es_dig(char c) { return c >= '0' && c <= '9'; }

static double f32_pow10l(long double v, long e) {
    /* v * 10^e con long double (x87) por cuadrados */
    long double r = 1.0L, base = 10.0L;
    unsigned long ae;
    if (e < 0) {
        base = 0.1L;
        ae = (unsigned long)(-(e + 1)) + 1ul;
    } else {
        ae = (unsigned long)e;
    }
    while (ae) {
        if (ae & 1ul) r *= base;
        ae >>= 1;
        if (ae) base *= base;
    }
    return (double)(v * r);
}

double strtod(const char *s, char **fin) {
    const char *ini = s;
    int neg = 0, ndig = 0, nmani = 0;
    long exp10 = 0;
    unsigned long long mant = 0;
    long double v;
    if (!s) {
        if (fin) *fin = (char *)s;
        return 0.0;
    }
    while (f32_es_ws(*s)) s++;
    if (*s == '-') { neg = 1; s++; }
    else if (*s == '+') s++;
    /* inf/nan (insensible a mayusculas) */
    {
        const char *w0 = "inf", *w1 = "nan";
        int i0 = 1, i1 = 1, i;
        for (i = 0; i < 3; i++) {
            char c = s[i];
            if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
            if (c != w0[i]) i0 = 0;
            if (c != w1[i]) i1 = 0;
        }
        if (i0) {
            double inf;
            __asm__ volatile("fld1; fldz; fdivp; fstpl %0" : "=m"(inf));
            if (fin) *fin = (char *)(s + 3);
            return neg ? -inf : inf;
        }
        if (i1) {
            double nanv;
            __asm__ volatile("fldz; fldz; fdivp; fstpl %0" : "=m"(nanv));
            if (fin) *fin = (char *)(s + 3);
            return nanv;
        }
    }
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        /* hexadecimal: m * 2^e2 (entero/fraccion hex + p) */
        long double hv = 0.0L;
        long e2 = 0;
        int any = 0;
        const char *p = s + 2;
        while (1) {
            char c = *p;
            unsigned dgt;
            if (c >= '0' && c <= '9') dgt = (unsigned)(c - '0');
            else if (c >= 'a' && c <= 'f') dgt = (unsigned)(c - 'a') + 10u;
            else if (c >= 'A' && c <= 'F') dgt = (unsigned)(c - 'A') + 10u;
            else break;
            hv = hv * 16.0L + (long double)dgt;
            any = 1;
            p++;
        }
        if (*p == '.') {
            p++;
            while (1) {
                char c = *p;
                unsigned dgt;
                if (c >= '0' && c <= '9') dgt = (unsigned)(c - '0');
                else if (c >= 'a' && c <= 'f') dgt = (unsigned)(c - 'a') + 10u;
                else if (c >= 'A' && c <= 'F') dgt = (unsigned)(c - 'A') + 10u;
                else break;
                hv = hv * 16.0L + (long double)dgt;
                e2 -= 4;
                any = 1;
                p++;
            }
        }
        if (!any) {
            if (fin) *fin = (char *)ini;
            return 0.0;
        }
        if (*p == 'p' || *p == 'P') {
            const char *q = p + 1;
            int eneg = 0;
            long ev = 0;
            if (*q == '-') { eneg = 1; q++; }
            else if (*q == '+') q++;
            if (f32_es_dig(*q)) {
                while (f32_es_dig(*q)) {
                    ev = ev * 10 + (*q - '0');
                    q++;
                }
                e2 += eneg ? -ev : ev;
                p = q;
            }
        }
        while (e2 > 0) { hv *= 2.0L; e2--; }
        while (e2 < 0) { hv *= 0.5L; e2++; }
        if (fin) *fin = (char *)p;
        return neg ? -(double)hv : (double)hv;
    }
    while (f32_es_dig(*s)) {
        unsigned dgt = (unsigned)(*s - '0');
        if (mant <= (0xFFFFFFFFFFFFFFFFull - dgt) / 10ull) {
            mant = mant * 10ull + dgt;
            nmani++;
        } else {
            exp10++;   /* digito entero fuera de capacidad: escala */
        }
        ndig = 1;
        s++;
    }
    if (*s == '.') {
        s++;
        while (f32_es_dig(*s)) {
            unsigned dgt = (unsigned)(*s - '0');
            if (mant <= (0xFFFFFFFFFFFFFFFFull - dgt) / 10ull) {
                mant = mant * 10ull + dgt;
                nmani++;
                exp10--;
            }
            ndig = 1;
            s++;
        }
    }
    if (!ndig) {
        if (fin) *fin = (char *)ini;
        return 0.0;
    }
    if (*s == 'e' || *s == 'E') {
        const char *q = s + 1;
        int eneg = 0;
        long ev = 0;
        if (*q == '-') { eneg = 1; q++; }
        else if (*q == '+') q++;
        if (f32_es_dig(*q)) {
            while (f32_es_dig(*q)) {
                if (ev < 100000) ev = ev * 10 + (*q - '0');
                q++;
            }
            exp10 += eneg ? -ev : ev;
            s = q;
        }
    }
    v = (long double)mant;
    if (fin) *fin = (char *)s;
    (void)nmani;
    if (!mant) return neg ? -0.0 : 0.0;
    v = (long double)f32_pow10l(v, exp10);
    return neg ? -(double)v : (double)v;
}

static int f32_sscanf(const char *s, const char *fmt, __builtin_va_list ap) {
    int conv = 0;
    const char *p = s;
    if (!s || !fmt) return -1;
    while (*fmt) {
        if (f32_es_ws(*fmt)) {
            while (f32_es_ws(*fmt)) fmt++;
            while (f32_es_ws(*p)) p++;
            continue;
        }
        if (*fmt != '%') {
            if (*p != *fmt) break;
            p++;
            fmt++;
            continue;
        }
        fmt++;
        if (*fmt == '%') {
            if (*p != '%') break;
            p++;
            fmt++;
            continue;
        }
        {
            int suppress = 0, width = -1;
            char spec;
            if (*fmt == '*') { suppress = 1; fmt++; }
            if (f32_es_dig(*fmt)) {
                width = 0;
                while (f32_es_dig(*fmt)) {
                    width = width * 10 + (*fmt - '0');
                    fmt++;
                }
            }
            while (*fmt == 'l' || *fmt == 'h' || *fmt == 'j' ||
                   *fmt == 'z' || *fmt == 't' || *fmt == 'L')
                fmt++;
            spec = *fmt ? *fmt++ : 0;
            if (spec == 'c') {
                if (!*p) break;
                if (!suppress) {
                    *va_arg(ap, char *) = *p;
                    conv++;
                }
                p++;
                continue;
            }
            while (f32_es_ws(*p)) p++;
            if (!*p) break;
            if (spec == 's') {
                char *dst = suppress ? 0 : va_arg(ap, char *);
                int n = 0;
                while (*p && !f32_es_ws(*p) &&
                       (width < 0 || n < width)) {
                    if (dst) dst[n] = *p;
                    n++;
                    p++;
                }
                if (dst) {
                    dst[n] = 0;
                    conv++;
                } else if (n) {
                    conv++;
                }
                continue;
            }
            if (spec == 'd' || spec == 'i' || spec == 'u' ||
                spec == 'x' || spec == 'X' || spec == 'o' || spec == 'p') {
                char *e = 0;
                unsigned long v;
                int base = (spec == 'x' || spec == 'X' || spec == 'p') ? 16 :
                           (spec == 'o') ? 8 :
                           (spec == 'i') ? 0 : 10;
                if (spec == 'd' || spec == 'i') {
                    long lv = strtol(p, &e, base);
                    if (e == p) break;
                    if (width >= 0 && e > p + width) e = (char *)p + width;
                    if (!suppress) {
                        *va_arg(ap, int *) = (int)lv;
                    }
                    conv++;
                    p = e;
                    continue;
                }
                v = strtoul(p, &e, base);
                if (e == p) break;
                if (width >= 0 && e > p + width) e = (char *)p + width;
                if (!suppress) {
                    if (spec == 'p')
                        *va_arg(ap, void **) = (void *)(unsigned long)v;
                    else
                        *va_arg(ap, unsigned int *) = (unsigned int)v;
                    conv++;
                }
                p = e;
                continue;
            }
            if (spec == 'f' || spec == 'F' || spec == 'e' || spec == 'E' ||
                spec == 'g' || spec == 'G' || spec == 'a' || spec == 'A') {
                char *e = 0;
                double dv = strtod(p, &e);
                if (e == p) break;
                if (!suppress) {
                    *va_arg(ap, double *) = dv;
                    conv++;
                }
                p = e;
                continue;
            }
            break;   /* especificador no soportado */
        }
    }
    if (!conv && !*p) return -1;
    return conv;
}

int sscanf(const char *s, const char *fmt, ...) {
    __builtin_va_list ap;
    int r;
    __builtin_va_start(ap, fmt);
    r = f32_sscanf(s, fmt, ap);
    __builtin_va_end(ap);
    return r;
}

/* ---- matematicas x87 (sin libm) ---- */
static double f32_nan(void) {
    double r;
    __asm__ volatile("fldz; fldz; fdivp; fstpl %0" : "=m"(r));
    return r;
}
static double f32_inf(void) {
    double r;
    __asm__ volatile("fld1; fldz; fdivp; fstpl %0" : "=m"(r));
    return r;
}
static double f32_frnd(double x, unsigned mode) {
    double r;
    unsigned short cw0, cw1;
    __asm__ volatile("fnstcw %0" : "=m"(cw0));
    cw1 = (unsigned short)((cw0 & ~0x0C00u) | (mode << 10));
    __asm__ volatile(
        "fldcw %1; fldl %2; frndint; fstpl %0; fldcw %3"
        : "=m"(r) : "m"(cw1), "m"(x), "m"(cw0));
    return r;
}
double floor(double x) { return f32_frnd(x, 1u); }
double ceil(double x) { return f32_frnd(x, 2u); }
double trunc(double x) { return f32_frnd(x, 3u); }
double round(double x) { return f32_frnd(x, 0u); }
double fabs(double x) { return x < 0 ? -x : x; }

static double f32_sqrt1(double x) {
    double r;
    __asm__ volatile("fldl %1; fsqrt; fstpl %0" : "=m"(r) : "m"(x));
    return r;
}
double sqrt(double x) { return f32_sqrt1(x); }

static double f32_log2(double x) {
    double r;
    __asm__ volatile("fld1; fldl %1; fyl2x; fstpl %0"
                     : "=m"(r) : "m"(x));
    return r;
}
static double f32_pow2(double t) {
    double r, f;
    int n;
    if (t != t) return t;
    if (t > 1024.0) return f32_inf();
    if (t < -1075.0) return 0.0;
    n = (int)floor(t);
    f = t - (double)n;
    __asm__ volatile(
        "fldl %1; f2xm1; fld1; faddp; fildl %2; fscale; fstpl %0"
        : "=m"(r) : "m"(f), "m"(n));
    return r;
}

double sin(double x) {
    double r;
    __asm__ volatile("fldl %1; fsin; fstpl %0" : "=m"(r) : "m"(x));
    return r;
}
double cos(double x) {
    double r;
    __asm__ volatile("fldl %1; fcos; fstpl %0" : "=m"(r) : "m"(x));
    return r;
}
double tan(double x) { return sin(x) / cos(x); }
double atan(double x) {
    double r;
    __asm__ volatile("fldl %1; fld1; fpatan; fstpl %0"
                     : "=m"(r) : "m"(x));
    return r;
}
double atan2(double y, double x) {
    double r;
    __asm__ volatile("fldl %1; fldl %2; fpatan; fstpl %0"
                     : "=m"(r) : "m"(y), "m"(x));
    return r;
}
double asin(double x) {
    if (x != x || x > 1.0 || x < -1.0) return f32_nan();
    return atan2(x, f32_sqrt1(1.0 - x * x));
}
double acos(double x) {
    if (x != x || x > 1.0 || x < -1.0) return f32_nan();
    return atan2(f32_sqrt1(1.0 - x * x), x);
}
double exp(double x) { return f32_pow2(x * 1.4426950408889634); }
double log(double x) { return f32_log2(x) * 0.6931471805599453; }
double log2(double x) { return f32_log2(x); }
double log10(double x) { return f32_log2(x) * 0.3010299956639812; }
double pow(double a, double b) {
    if (b == 0.0) return 1.0;
    if (a == 1.0) return 1.0;
    if (a == 0.0) return b > 0.0 ? 0.0 : f32_inf();
    if (a < 0.0) {
        double ib = trunc(b);
        double r;
        if (ib != b || ib > 9.0e15 || ib < -9.0e15) return f32_nan();
        r = f32_pow2(b * f32_log2(-a));
        return ((long long)ib & 1LL) ? -r : r;
    }
    return f32_pow2(b * f32_log2(a));
}
double cbrt(double x) {
    double ax, r;
    if (x == 0.0 || x != x) return x;
    ax = x < 0 ? -x : x;
    r = f32_pow2(f32_log2(ax) / 3.0);
    return x < 0 ? -r : r;
}
double sinh(double x) {
    double e = exp(x);
    if (e != e || e > 1.7976931348623157e308) return x;
    return (e - 1.0 / e) * 0.5;
}
double cosh(double x) {
    double e = exp(x < 0 ? -x : x);
    return (e + 1.0 / e) * 0.5;
}
double tanh(double x) {
    double t;
    if (x > 20.0) return 1.0;
    if (x < -20.0) return -1.0;
    t = exp(2.0 * x);
    return (t - 1.0) / (t + 1.0);
}
double fmod(double x, double y) {
    double q;
    if (y == 0.0 || x != x || y != y) return f32_nan();
    if (x > 1.7976931348623157e308 * 0.5 || x < -1.7976931348623157e308 * 0.5)
        return f32_nan();
    q = trunc(x / y);
    return x - q * y;
}
