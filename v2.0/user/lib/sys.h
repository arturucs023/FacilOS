#ifndef F32_SYS_H
#define F32_SYS_H

/* Llamadas FacilOS32 desde programas: int 0x80.
   0=salir, 1=imprimir(ptr,len), 2=ticks, 3=abrir, 4=leer, 5=escribir,
   6=cerrar, 7=memoria, 8=leer_tecla, 9=crear, 10=pixel, 11=linea, 12=rectangulo,
   13=texto, 14=limpiar_pantalla. Sin libc: todo estatico.
   v1.6: 15=buscar, 16=borrar, 17=dormir, 18=destino, 19=presentar,
   20=sprite, 21=sprite_t, 22=blit, 23=leer_pixel, 24=truncar.
   v1.7: 25=ejecutar (hijo con estado preservado), 26=terminal (shell),
   27=hay_tecla (sin bloqueo).
   v2.2: 46-49 video/teclado, 50=apagar, 51=reiniciar.
   v2.3-red: 52=red_interfaz, 53/54=trama cruda, 55=configurar,
   56=consultar, 57=comprobar, 58-60=UDP (ligar/enviar/recibir),
   61=tcp multiplexado (op 0..7), 63=rutas.
 * F8-compositor: 62=fija_clip (recorte de dibujo por
 * arrendamiento; 0,0,0,0 lo desactiva).
   leer/escribir usan el offset del fd (buscar lo mueve); escribir
   extiende pero no trunca (usar truncar). */

static inline int sys_llama(int n, int a, int b, int c) {
    int r;
    __asm__ volatile ("int $0x80"
                      : "=a"(r)
                      : "0"(n), "b"(a), "c"(b), "d"(c)
                      : "memory");
    return r;
}

static inline int sys_llama5(int n, int a, int b, int c, int d, int e) {
    int r;
    __asm__ volatile ("int $0x80"
                      : "=a"(r)
                      : "0"(n), "b"(a), "c"(b), "d"(c), "S"(d), "D"(e)
                      : "memory");
    return r;
}

static inline void sys_salir(int codigo) {
    sys_llama(0, codigo, 0, 0);
    for (;;) { }
}

static inline int sys_imprimir(const char *s, int len) {
    return sys_llama(1, (int)s, len, 0);
}

static inline int sys_ticks(void) {
    return sys_llama(2, 0, 0, 0);
}

static inline int sys_abrir(const char *ruta) {
    return sys_llama(3, (int)ruta, 0, 0);
}

static inline int sys_leer(int fd, void *buf, int n) {
    return sys_llama(4, fd, (int)buf, n); /* avanza offset; 0 = fin */
}

static inline int sys_escribir(int fd, const void *buf, int n) {
    return sys_llama(5, fd, (int)buf, n);
}

static inline int sys_cerrar(int fd) {
    return sys_llama(6, fd, 0, 0);
}

static inline int sys_memoria(int n) {
    return sys_llama(7, n, 0, 0);
}

static inline int sys_leer_tecla(void) {
    return sys_llama(8, 0, 0, 0);
}

static inline int sys_crear(const char *ruta) {
    return sys_llama(9, (int)ruta, 0, 0);
}

static inline int sys_pixel(int x, int y, int color) {
    return sys_llama(10, x, y, color);
}

static inline int sys_linea(int x1, int y1, int x2, int y2, int color) {
    return sys_llama5(11, x1, y1, x2, y2, color);
}

static inline int sys_rectangulo(int x, int y, int w, int h, int color) {
    return sys_llama5(12, x, y, w, h, color);
}

static inline int sys_texto(int x, int y, const char *s, int len, int color) {
    return sys_llama5(13, x, y, (int)s, len, color);
}

static inline int sys_limpiar_pantalla(int color) {
    return sys_llama(14, color, 0, 0);
}

/* v1.6 */
#define BUSCAR_INI 0
#define BUSCAR_ACT 1
#define BUSCAR_FIN 2

static inline int sys_buscar(int fd, int off, int base) {
    return sys_llama(15, fd, off, base);
}

static inline int sys_borrar(const char *ruta) {
    return sys_llama(16, (int)ruta, 0, 0);
}

static inline int sys_dormir(int ms) {
    return sys_llama(17, ms, 0, 0);
}

static inline int sys_destino(int d) {
    return sys_llama(18, d, 0, 0);
}

static inline int sys_presentar(int x, int y, int w, int h) {
    return sys_llama5(19, x, y, w, h, 0);
}

static inline int sys_sprite(int x, int y, const void *spr) {
    return sys_llama(20, x, y, (int)spr);
}

static inline int sys_sprite_t(int x, int y, const void *spr, int clave) {
    return sys_llama5(21, x, y, (int)spr, clave, 0);
}

static inline int sys_blit(const void *op) {
    return sys_llama(22, (int)op, 0, 0);
}

/* v2.8-fuentes: mezcla mascara de alfa (1 B/px) con color XRGB.
   op: u32 mascara, u16 w, u16 h (w|h<<16), int x, y; color por EDI. */
static inline int sys_mezcla(const void *masc, int wh, int x, int y,
                             unsigned color) {
    int r;
    __asm__ volatile ("int $0x80"
                      : "=a"(r)
                      : "0"(64), "b"((int)masc), "c"(wh), "d"(x),
                        "S"(y), "D"(color)
                      : "memory");
    return r;
}

static inline int sys_leer_pixel(int x, int y) {
    return sys_llama(23, x, y, 0);
}

static inline int sys_fija_clip(int x, int y, int w, int h) {
    return sys_llama5(62, x, y, w, h, 0);
}

/* v2.5-disco: administracion del volumen (op 0 formatear,
   1 verificar). 0 ok, <0 motivo (ver fs_admin). */
static inline int sys_disco_admin(int op) {
    return sys_llama(65, op, 0, 0);
}

/* v2.4-terminal: matar al hijo (Ctrl+C del padre). Solo el padre
   directo puede; el hijo termina con rc=-9. 0 ok, -1 sin proceso,
   -2 sin permiso. */
static inline int sys_matar(int pid) {
    return sys_llama(66, pid, 0, 0);
}

static inline int sys_truncar(int fd, int tam) {
    return sys_llama(24, fd, tam, 0);
}

/* v1.7: ejecutar preserva al padre (rc del hijo, <0 error); terminal
   abre la shell y vuelve al salir; hay_tecla no bloquea. */
static inline int sys_ejecutar(const char *ruta, const char *args) {
    return sys_llama(25, (int)ruta, (int)args, 0);
}

static inline int sys_terminal(void) {
    return sys_llama(26, 0, 0, 0);
}

static inline int sys_hay_tecla(void) {
    return sys_llama(27, 0, 0, 0);
}

/* v1.9 - procesos. Cada proceso tiene su propio espacio de paginas.
   28=crear(nombre,args) -> pid (>0) o error negativo,
   29=mi_pid() -> pid, 30=listar(buf) -> n tareas (36 B cada una:
   pid, estado, rc, grafico, marcos, nombre[16]),
   31=esperar(pid) -> rc del hijo, 32=ceder() -> 0,
   33=info_memoria(buf) -> 0; buf = 5 x uint32 (marcos totales, libres,
   usados, RAM util, entradas E820).
   v2.0: 34-35 reservadas para IPC (sin implementar); 36=info_memoria2(buf),
   buf = 8 x uint32 (libres, usados, usados_usuario, pico_usuario,
   doble_free, anomalias, pd_usados, pt_usadas). */
static inline int sys_crear_proceso(const char *nombre, const char *args) {
    return sys_llama(28, (int)nombre, (int)args, 0);
}

static inline int sys_mi_pid(void) {
    return sys_llama(29, 0, 0, 0);
}

static inline int sys_listar(void *buf, int max) {
    return sys_llama(30, (int)buf, max, 0);
}

static inline int sys_esperar(int pid) {
    return sys_llama(31, pid, 0, 0);
}

static inline int sys_ceder(void) {
    return sys_llama(32, 0, 0, 0);
}

static inline int sys_info_memoria(unsigned int *buf) {
    return sys_llama(33, (int)buf, 0, 0);
}

static inline int sys_info_memoria2(unsigned int *buf) {
    return sys_llama(36, (int)buf, 0, 0);
}

static inline int sys_proc_stat(int pid, unsigned int *buf) {
    return sys_llama(37, pid, (int)buf, 0);
}

/* v2.0 - IPC por buzones (ver ipc.h del nucleo).
   enviar: 0 ok, -1 destino/args mal, -2 buzon lleno (no bloquea).
   recibir: len real (>max = truncado a max), -1 args mal (bloquea si vacio).
   34-35 reservadas hasta esta entrega; ABI 0-33 intacto. */
static inline int sys_ipc_enviar(int dst_pid, const void *ptr, int len) {
    return sys_llama(34, dst_pid, len, (int)ptr);
}

static inline int sys_ipc_recibir(void *buf, int max, int *emisor) {
    return sys_llama(35, (int)buf, max, (int)emisor);
}

/* v2.0-etapa4: mensajes pendientes sin bloquear (precedente: hay_tecla). */
static inline int sys_ipc_hay(void) {
    return sys_llama(40, 0, 0, 0);
}

/* v2.0-etapa4: raton PS/2. leer bloquea hasta un paquete;
   v4=[x,y,bot,rueda] (giro con signo desde el paquete anterior). */
static inline int sys_raton(unsigned int *v3) {
    return sys_llama(38, (int)v3, 0, 0);
}

static inline int sys_hay_raton(void) {
    return sys_llama(39, 0, 0, 0);
}

/* v2.0-etapa5: directorios y reloj para Ring3 (explorador, escritorio).
   41 dir_hijo(dir,n,buf48) -> tipo (1 carp, 2 arch, 3 CD) o -1.
   buf48: u32 tipo, char nombre[33], u32 tam, i32 idx (ver udir_t).
   42 dir_crear(ruta) -> 0 ok, -1 mal/existe. 43 renombrar(ruta,nuevo).
   44 reloj(buf24) -> 6 x u32 [Y,M,D,h,m,s]. */
static inline int sys_dir_hijo(int dir, int n, void *buf48) {
    return sys_llama(41, dir, n, (int)buf48);
}

static inline int sys_dir_crear(const char *ruta) {
    return sys_llama(42, (int)ruta, 0, 0);
}

static inline int sys_renombrar(const char *ruta, const char *nuevo) {
    return sys_llama(43, (int)ruta, (int)nuevo, 0);
}

static inline int sys_reloj(unsigned int *v6) {
    return sys_llama(44, (int)v6, 0, 0);
}

/* v2.5: fija el reloj CMOS desde [Y,M,D,h,m,s] decimales. */
static inline int sys_reloj_fijar(unsigned int *v6) {
    return sys_llama(67, (int)v6, 0, 0);
}

/* v2.1-p1: byte de video en CMOS (op 0=leer, 1=escribir 0-3). */

/* Cambio de resolucion en vivo (solo modos con soporte a 32bpp):
   0 ok, -1 sin soporte, -2 sin memoria para componer. */
static inline int sys_video_modo(int w, int h) {
    return sys_llama(47, w, h, 0);
}

/* Dimensiones vigentes: [W, H, paso, prof] (0 si no hay grafico). */
static inline int sys_video_info(unsigned int *v4) {
    return sys_llama(48, (int)v4, 0, 0);
}
static inline int sys_video_cmos(int op, int val) {
    return sys_llama(45, op, val, 0);
}

/* v2.2: distribucion de teclado (op 0=leer, 1=establecer 0-2). */
static inline int sys_teclado_dist(int op, int val) {
    return sys_llama(46, op, val, 0);
}

/* v2.2-editor: modificadores (bit0 Shift, bit1 Ctrl, bit2 AltGr,
   bit3 BloqMay). Solo lectura. */
static inline int sys_teclado_mod(void) {
    return sys_llama(49, 0, 0, 0);
}

/* v2.3-red F1: red Ethernet propia (sin POSIX).
   52 red_interfaz(ficha32B), 53 red_trama_enviar(tam,marco),
   54 red_trama_recibir(max,espera_ms,marco).
   Enviar/recibir devuelven tam>=0; -1 sin adaptador; enviar: -2 tam
   invalido, -3 espera agotada; recibir: 0 espera agotada, -2
   parametros invalidos. Espera siempre acotada. */
static inline int sys_red_interfaz(void *ficha) {
    return sys_llama(52, (int)ficha, 0, 0);
}
static inline int sys_red_trama_enviar(const void *marco, int tam) {
    return sys_llama(53, tam, (int)marco, 0);
}
static inline int sys_red_trama_recibir(void *marco, int max, int espera) {
    return sys_llama(54, max, espera, (int)marco);
}
/* F2: 55 configura (op 0=leer16B, 1=ip, 2=mask, 3=puerta, 4=dns). */
static inline int sys_red_configurar(int op, unsigned int valor) {
    return sys_llama(55, op, (int)valor, 0);
}
/* F2: 56 consulta (tipo 0=ARP ptr12B, tipo 2=sonda ptr8B). */
static inline int sys_red_consultar(int tipo, void *ptr) {
    return sys_llama(56, tipo, (int)ptr, 0);
}
/* F2: 63 rutas (op 0: vuelca hasta max bytes, devuelve bytes). */
static inline int sys_red_rutas(int op, void *buf, int max) {
    return sys_llama(63, op, (int)buf, max);
}
/* F3: 57 comprobar eco ICMP. pet 12 B {ip,n,espera,ttl}; sale 6 B
   por eco {seq,rtt_ms,ok,ttl}; devuelve bytes o negativo. */
static inline int sys_red_comprobar(const void *pet, void *resp, int max) {
    return sys_llama(57, (int)pet, (int)resp, max);
}
/* F4: 58 ligar puerto UDP (0=efimero). Devuelve puerto o negativo
   (-1 sin adaptador, -2 args, -6 en uso o tabla llena). */
static inline int sys_red_udp_ligar(int puerto) {
    return sys_llama(58, puerto, 0, 0);
}
/* F4: 59 enviar datagrama. e 8 B {ip,dpuerto,spuerto}, datos len
   (0..1472). Devuelve len o negativo (IP: -1/-2/-3/-4/-5). */
static inline int sys_red_udp_enviar(const void *e, const void *datos,
                                     int len) {
    return sys_llama(59, (int)e, (int)datos, len);
}
/* F4: 60 recibir datagrama. pet 4 B {puerto,espera}; sale
   {src:4,sport:2,len:2}+datos. Devuelve bytes, 0 espera, -1 sin
   adaptador, -2 args/sin ligar, -6 de otro proceso. */
static inline int sys_red_udp_recibir(const void *pet, void *buf,
                                      int max) {
    return sys_llama(60, (int)pet, (int)buf, max);
}
/* F5: 61 TCP multiplexado (op 0..7). ebx=op, ecx=ptr, edx=buf,
   esi=len/max. Ver red_tcp.h para ops y errores. */
static inline int sys_red_tcp(int op, const void *ptr,
                              void *buf, int len) {
    return sys_llama5(61, op, (int)ptr, (int)buf, len, 0);
}

/* v2.2-f32: apagar (50) y reiniciar (51) desde el boton FacilOS.
   No retornan si tienen efecto; flush de disco en el nucleo. */
static inline int sys_apagar(void) {
    return sys_llama(50, 0, 0, 0);
}
static inline int sys_reiniciar(void) {
    return sys_llama(51, 0, 0, 0);
}

#define PROC_NUEVO 0
#define PROC_LISTO 1
#define PROC_EJECUTO 2
#define PROC_BLOQ 3
#define PROC_FIN 4

#endif
