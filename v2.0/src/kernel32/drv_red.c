#include "drv_red.h"
#include "drv_virtio.h"
#include "pci.h"
#include "cpu.h"
#include "libc.h"
#include "irq.h"
#include "red.h"
#include "nim.h"
#include "red_arp.h"
#include "red_ip.h"
#include "red_icmp.h"
#include "red_udp.h"

/* v2.3-red F1: RTL8139 (10EC:8139) por PIO.
 * Diseno: un descriptor Tx reutilizado (1 trama en vuelo),
 * anillo Rx de 16 KB, sondeo (sin IRQ), reinicio suave ante
 * errores. Todo error vuelve al llamador; nada cuelga. */

/* --- registros RTL8139 (desplazamientos PIO) --- */
#define R_IDR0   0x00
#define R_TSD0   0x10
#define R_TSAD0  0x20
#define R_RBSTART 0x30
#define R_CR     0x37
#define R_CAPR   0x38
#define R_IMR    0x3C
#define R_ISR    0x3E
#define R_TCR    0x40
#define R_RCR    0x44
#define R_CONFIG1 0x52

/* CR */
#define CR_RST 0x10
#define CR_RE  0x08
#define CR_TE  0x04

/* ISR/IMR */
#define INT_ROK 0x01
#define INT_RER 0x02
#define INT_TOK 0x04
#define INT_TER 0x08

/* TSD */
#define TSD_OWN 0x2000u   /* 1 = trama en manos del chip */

/* RCR: APM+AB (solo la nuestra + difusion), WRAP, MXDMA max,
   anillo 64K (v2.4.3: 16K se desbordaba con rafagas del cable). */
#define RCR_VAL 0x1F8Au   /* bit12: 11b = 64K (antes 01b = 16K) */

#define RX_ANILLO (64 * 1024)
#define RX_MASCARA (RX_ANILLO - 1)
#define TX_MAX 1536

static int presente = 0;
static int es_virtio = 0;   /* backend activo: 0 = RTL8139, 1 = virtio */
/* Diagnostico sin adaptador: bitmask de NICs PCI vistas
   (bit0=10EC:8139 bit1=1AF4:1000 bit2=1AF4:1041 bit3=8086:100E
   bit4=8086:1004 bit5=1022:2000) y primer dispositivo clase red. */
static uint32_t red_dbg_nics = 0;
static uint32_t red_dbg_net0 = 0;   /* vendor<<16|device, 0 si ninguno */
static uint32_t red_dbg_qn = 0;     /* qn1<<16|qn0 leidos (0 si no hubo) */
static int red_dbg_slot = -1;
/* Traza de estado en red_info (1 = activa). Solo diagnostico. */
#define SRV_RED_DBG 0
static uint16_t iob = 0;
static uint8_t mi_mac[6];
static uint8_t irq_lin = 0;

static uint8_t *rx_anillo = 0;   /* 64K alineado a 64K */
static int rx_pos = 0;           /* desplazamiento de lectura */

static uint8_t tx_buf[4][TX_MAX];   /* un bufer por descriptor */
static int tx_prox = 0;             /* round-robin TSD0..TSD3 */

static uint32_t c_rx_ok = 0, c_tx_ok = 0, c_rx_err = 0, c_tx_err = 0;
static int tx_ocupado = 0;   /* F1: una trama en vuelo como maximo */
static int tx_to_n = 0;      /* v2.5: timeouts TOK consecutivos */

static uint16_t inw_b(int off) { return inw((uint16_t)(iob + off)); }
static void outw_b(int off, uint16_t v) {
    outw((uint16_t)(iob + off), v);
}
static uint32_t inl_b(int off) { return inl((uint16_t)(iob + off)); }
static void outl_b(int off, uint32_t v) {
    outl((uint16_t)(iob + off), v);
}
static void outb_b(int off, uint8_t v) {
    outb((uint16_t)(iob + off), v);
}

/* Espera acotada a que (reg & mascara) == 0. Solo sondea hardware
   (progresa sin interrupciones); acotada por ITERACIONES porque los
   ticks estan congelados dentro de una syscall (IF=0). 0 ok, -1 no. */
static int espera_cero(int off, uint32_t mascara) {
    unsigned i;
    for (i = 0; i < 1000000u; i++) {
        if (!(inl_b(off) & mascara)) return 0;
        if ((i & 255u) == 0) pause_cpu();
    }
    return -1;
}

static void isr_limpia(void) {
    uint16_t s = inw_b(R_ISR);
    if (s) {
        /* Limpieza SELECTIVA: solo los bits atendidos aqui. Limpiar
           ROK/TOK ajenos haria perder el aviso al otro sondeo
           (Tx y Rx comparten ISR). */
        uint16_t q = (uint16_t)(s & (INT_TOK | INT_TER));
        if (q) outw_b(R_ISR, q);
        if (s & INT_TOK) c_tx_ok++;
    }
}

/* Reinicio del receptor tras desborde/RER o desync persistente.
   v2.4.3: el reset ligero (solo CAPR/rx_pos) NO resincroniza: el
   puntero interno de escritura del chip sigue donde estaba y el
   driver ya no vuelve a ver tramas (atasco mudo tras rafagas que
   superan el anillo, visto con 200K locales: ISR=ROK fijo, sin
   errores y sin progreso). CR_RST deja el chip al inicio; la pila
   TCP reanuda por retransmision (sin tocar TCBs ni TX pendiente
   mas alla de un ACK que se reemite solo). */
static void rx_repara(void) {
    uint8_t cr;
    int i;
    c_rx_err++;
    outb_b(R_CR, 0x00);
    outb_b(R_CR, CR_RST);
    if (!espera_cero(R_CR, CR_RST)) {
        rx_pos = 0;
        for (i = 0; i < RX_ANILLO; i++) rx_anillo[i] = 0;
        outw_b(R_CAPR, 0);
        outl_b(R_RBSTART, (uint32_t)rx_anillo);
        outw_b(R_RCR, RCR_VAL);
        outw_b(R_IMR, (uint16_t)(INT_ROK | INT_RER | INT_TOK | INT_TER));
        isr_limpia();
        outb_b(R_CR, (uint8_t)(CR_RE | CR_TE));
        tx_ocupado = 0;
        return;
    }
    /* v2.5: el reset no se confirmo: reprogramar igual que el camino
       bueno (RBSTART/RCR/IMR + RE|TE). Antes solo se reactivaba RE,
       y si el chip si habia reseteado, RBSTART quedaba a 0 y el RX
       moria para siempre (ARP/Tx muertos tras una rafaga lenta). */
    cr = inb((uint16_t)(iob + R_CR));
    outb_b(R_CR, (uint8_t)(cr & (uint8_t)~CR_RE));
    rx_pos = 0;
    for (i = 0; i < RX_ANILLO; i++) rx_anillo[i] = 0;
    outw_b(R_CAPR, 0);
    outl_b(R_RBSTART, (uint32_t)rx_anillo);
    outw_b(R_RCR, RCR_VAL);
    outw_b(R_IMR, (uint16_t)(INT_ROK | INT_RER | INT_TOK | INT_TER));
    isr_limpia();
    outb_b(R_CR, (uint8_t)(CR_RE | CR_TE));
    tx_ocupado = 0;
}

int red_init(void) {
    int bus, dev, fun;
    uint32_t bar0, cmd;
    uint8_t *crudo;
    int i;
    red_nucleo_init();   /* cache ARP, KAT IP: siempre, haya o no NIC */
    {
        /* Volcado PCI (diagnostico, una vez): que hay de verdad. */
        int dd, ff;
        for (dd = 0; dd < 32; dd++) {
            for (ff = 0; ff < 1; ff++) {
                uint32_t id = pci_cfg_lee(0, dd, ff, 0);
                if (id != 0xFFFFFFFFu && id != 0) {
                    uint32_t cl = pci_cfg_lee(0, dd, ff, 0x08);
                    kprintf("red: pci %x:%x:%x id=%x cl=%x\r\n",
                            0, dd, ff, id, cl >> 8);
                }
            }
        }
    }
    kprintf("red: buscando RTL8139 (10EC:8139)...\r\n");
    if (pci_busca(0x10EC, 0x8139, &bus, &dev, &fun)) {
        /* Sin RTL: prueba virtio-net legacy (1AF4:1000/1041,
           VirtualBox y QEMU); si tampoco hay, arranque sin red. */
        kprintf("red: buscando virtio-net (1AF4:1000/1041)...\r\n");
        if (vio_probe()) {
            /* Sin ninguno: escruta que NICs PCI hay (diagnostico
               para el usuario: se expone por red_info/rsv aunque
               no haya red). */
            static const uint16_t ids[6][2] = {
                { 0x10EC, 0x8139 }, { 0x1AF4, 0x1000 },
                { 0x1AF4, 0x1041 }, { 0x8086, 0x100E },
                { 0x8086, 0x1004 }, { 0x1022, 0x2000 }
            };
            int b, d, f, k;
            uint32_t et = 0, vid = 0, vloc = 0, qn = 0;
            red_dbg_nics = 0;
            red_dbg_net0 = 0;
            red_dbg_slot = -1;
            for (k = 0; k < 6; k++) {
                if (!pci_busca(ids[k][0], ids[k][1], &b, &d, &f))
                    red_dbg_nics |= (uint32_t)(1u << k);
            }
            for (d = 0; d < 32 && !red_dbg_net0; d++) {
                for (f = 0; f < 8; f++) {
                    uint32_t id, cl;
                    if (f > 0 &&
                        !(pci_cfg_lee(0, d, 0, 0x0E) & 0x00800000u))
                        break;
                    id = pci_cfg_lee(0, d, f, 0);
                    if (id == 0xFFFFFFFFu) continue;
                    cl = pci_cfg_lee(0, d, f, 0x08) >> 8;
                    if ((cl & 0xFF0000u) == 0x020000u) {
                        red_dbg_net0 = id;
                        red_dbg_slot = d;
                        break;
                    }
                }
            }
            vio_debug(&et, &vid, &vloc, &qn);
            red_dbg_qn = qn;
            kprintf("red: sin adaptador (nics=%x et=%x net=%x q=%x)\r\n",
                    red_dbg_nics, et, red_dbg_net0, qn);
            {
                /* Volcado PCI temporal para diagnosticar VBox/QEMU:
                   un bit por slot con dispositivo (1 bit = presente). */
                int dd;
                uint32_t mask = 0;
                for (dd = 0; dd < 32; dd++) {
                    uint32_t id = pci_cfg_lee(0, dd, 0, 0);
                    if (id != 0xFFFFFFFFu && id != 0)
                        mask |= (uint32_t)(1u << (dd & 31));
                }
                kprintf("red: pcimask=%x\r\n", mask);
            }
            presente = 0;
            nim_init();
            return 0;
        }
        es_virtio = 1;
        presente = 1;
        nim_init();
        kprintf("red: listo virtio (presente=%d vio=%d)\r\n",
                presente, vio_hay());
        return 0;
    }
    bar0 = pci_cfg_lee(bus, dev, fun, 0x10);
    if (!(bar0 & 1u)) {
        kprintf("red: BAR de memoria no soportado en F1\r\n");
        presente = 0;
        nim_init();
        return 0;
    }
    iob = (uint16_t)(bar0 & 0xFFFFFFFCu);
    if (!iob) {
        kprintf("red: BAR PIO vacio\r\n");
        presente = 0;
        nim_init();
        return 0;
    }
    /* IO + bus mastering, sin tocar lo demas. */
    cmd = pci_cfg_lee(bus, dev, fun, 0x04);
    pci_cfg_pon(bus, dev, fun, 0x04, cmd | 0x05u);
    irq_lin = (uint8_t)(pci_cfg_lee(bus, dev, fun, 0x3C) & 0xFFu);
    for (i = 0; i < 6; i++)
        mi_mac[i] = inb((uint16_t)(iob + R_IDR0 + i));
    /* Encendido y reset con espera acotada. */
    outb_b(R_CONFIG1, 0x00);
    outb_b(R_CR, CR_RST);
    if (espera_cero(R_CR, CR_RST)) {
        kprintf("red: reset sin respuesta\r\n");
        presente = 0;
        nim_init();
        return 0;
    }
    /* Anillo Rx 64K alineado a 64K (kheap identidad: virt==fis). */
    crudo = (uint8_t *)kmalloc(RX_ANILLO + 65536);
    if (!crudo) {
        kprintf("red: sin memoria para anillo Rx\r\n");
        presente = 0;
        nim_init();
        return 0;
    }
    rx_anillo = (uint8_t *)(((uint32_t)crudo + 65535u) & ~65535u);
    for (i = 0; i < RX_ANILLO; i++) rx_anillo[i] = 0;
    rx_pos = 0;
    outl_b(R_RBSTART, (uint32_t)rx_anillo);
    outl_b(R_RCR, RCR_VAL);
    outw_b(R_IMR, (uint16_t)(INT_ROK | INT_RER | INT_TOK | INT_TER));
    isr_limpia();
    outb_b(R_CR, (uint8_t)(CR_RE | CR_TE));
    presente = 1;
    kprintf("red: rtl8139 io=");
    kprintf("%x", iob);
    kprintf(" irq=");
    kprintf("%u", irq_lin);
    kprintf(" mac=");
    for (i = 0; i < 6; i++) {
        kprintf("%x", mi_mac[i]);
        if (i < 5) kprintf(":");
    }
    kprintf("\r\n");
    nim_init();   /* F8: fija presente/activo tras el probe */
    kprintf("red: listo rtl8139 (presente=%d)\r\n", presente);
    return 0;
}

int red_hay(void) { return presente; }

int red_mac(uint8_t *dst) {
    int i;
    if (!presente) return -1;
    if (!dst) return -1;
    if (es_virtio) return vio_mac(dst);
    for (i = 0; i < 6; i++) dst[i] = mi_mac[i];
    return 0;
}

int red_info(red_if_t *f) {
    int i;
    uint32_t et = 0, vid = 0, vloc = 0;
    if (!f) return -1;
    vio_debug(&et, &vid, &vloc, &red_dbg_qn);
#if SRV_RED_DBG
    kprintf("red_info: pres=%d esvio=%d vio=%d et=%x nics=%x f=%x\n",
            presente, es_virtio, vio_hay(), et, red_dbg_nics,
            (unsigned int)&f);
#endif
    if (!presente) {
        /* Sin adaptador pero con diagnostico: etapa del probe
           virtio + NICs PCI vistas + primer clase-red (el dhcp
           las muestra: "sin adaptador (dbg ..)"). En caliente los
           rsv son contadores; en frio son diagnostico. */
        for (i = 0; i < 6; i++) f->mac[i] = 0;
        f->mac[0] = (uint8_t)(red_dbg_net0 & 0xFFu);
        f->mac[1] = (uint8_t)((red_dbg_net0 >> 8) & 0xFFu);
        f->mac[2] = (uint8_t)((red_dbg_net0 >> 16) & 0xFFu);
        f->mac[3] = (uint8_t)((red_dbg_net0 >> 24) & 0xFFu);
        f->mac[4] = (uint8_t)(red_dbg_qn & 0xFFu);
        f->mac[5] = (uint8_t)((red_dbg_qn >> 8) & 0xFFu);
        f->presente = 0;
        f->irq = 0;
        f->io_base = 0;
        f->mtu = 0;
        f->rx_ok = 0;
        f->tx_ok = 0;
        f->rx_err = 0;
        f->tx_err = 0;
        f->rsv[0] = (uint8_t)(et & 0xFFu);
        f->rsv[1] = (uint8_t)((et >> 8) & 0xFFu);
        f->rsv[2] = (uint8_t)(red_dbg_nics & 0xFFu);
        if (vid)
            f->rsv[3] = (uint8_t)((vloc >> 8) & 0xFFu);
        else if (red_dbg_slot >= 0)
            f->rsv[3] = (uint8_t)(red_dbg_slot & 0xFFu);
        else
            f->rsv[3] = 0xFFu;
        return -1;
    }
    if (es_virtio) {
        if (vio_info(f)) return -1;
    } else {
        for (i = 0; i < 6; i++) f->mac[i] = mi_mac[i];
        f->presente = presente ? 1 : 0;
        f->irq = irq_lin;
        f->io_base = iob;
        f->mtu = 1500;
        f->rx_ok = c_rx_ok;
        f->tx_ok = c_tx_ok;
        f->rx_err = c_rx_err;
        f->tx_err = c_tx_err;
    }
    {
        uint32_t ok = 0, err = 0;
        red_icmp_contadores(&ok, &err);
        f->rsv[0] = (uint8_t)(red_arp_n() & 0xFFu);
        f->rsv[1] = (uint8_t)(ok & 0xFFu);
        f->rsv[2] = (uint8_t)(err & 0xFFu);
        red_udp_contadores(&ok, 0);
        f->rsv[3] = (uint8_t)(ok & 0xFFu);
    }
#if SRV_RED_DBG
    kprintf("red_info: rc=%d pres=%d mac=%x:%x:%x rsv=%x %x %x %x\n",
            presente ? 0 : -1, f->presente, f->mac[0], f->mac[1],
            f->mac[2], (unsigned int)f->rsv[0], (unsigned int)f->rsv[1],
            (unsigned int)f->rsv[2], (unsigned int)f->rsv[3]);
#endif
    return presente ? 0 : -1;
}

int red_tx(const uint8_t *marco, int tam) {
    int i, orig = tam, d;
    unsigned k;
    uint16_t s;
    if (!presente) return -1;
    if (es_virtio) return vio_tx(marco, tam);
    if (!marco || tam < 14 || tam > 1514) return -2;
    /* F1: una trama en vuelo (flag propio, no el bit OWN: la 8139
       sale de reset con OWN=1 y solo TOK confirma el envio). */
    if (tx_ocupado) {
        for (k = 0; k < 10000000u; k++) {
            s = inw_b(R_ISR);
            if (s & (INT_TOK | INT_TER)) break;
            if ((k & 255u) == 0) pause_cpu();
        }
        s = inw_b(R_ISR);
        if (s & (INT_TOK | INT_TER)) {
            outw_b(R_ISR, (uint16_t)(s & (INT_TOK | INT_TER)));
            if (s & INT_TOK) c_tx_ok++;
            tx_ocupado = 0;
            tx_to_n = 0;
        } else {
            /* v2.5: TOK lento bajo carga (QEMU/slirp): presupuesto por
               iteraciones mucho mayor y descriptor retenido (no se
               pisa la trama en vuelo); a los 3 timeouts seguidos se
               resetea el chip para recuperar un TOK perdido. */
            c_tx_err++;
            if (++tx_to_n >= 3) {
                rx_repara();
                tx_ocupado = 0;
                tx_to_n = 0;
            }
            return -3;
        }
    }
    d = tx_prox;
    tx_prox = (tx_prox + 1) & 3;
    for (i = 0; i < tam; i++) tx_buf[d][i] = marco[i];
    /* La 8139 no rellena sola: minimo 60 B en el cable (+ CRC). */
    while (tam < 60) tx_buf[d][tam++] = 0;
    s = inw_b(R_ISR);
    if (s & (INT_TOK | INT_TER))
        outw_b(R_ISR, (uint16_t)(s & (INT_TOK | INT_TER)));
    outl_b((int)(R_TSAD0 + d * 4), (uint32_t)tx_buf[d]);
    /* Entrega sin OWN: la NIC transmite al escribir TSD. */
    outl_b((int)(R_TSD0 + d * 4), (uint32_t)tam);
    tx_ocupado = 1;
    for (k = 0; k < 20000000u; k++) {
        s = inw_b(R_ISR);
        if (s & (INT_TOK | INT_TER)) break;
        if ((k & 255u) == 0) pause_cpu();
    }
    s = inw_b(R_ISR);
    if (s & (INT_TOK | INT_TER)) {
        outw_b(R_ISR, (uint16_t)(s & (INT_TOK | INT_TER)));
        tx_ocupado = 0;
        tx_to_n = 0;
        if (s & INT_TOK) {
            c_tx_ok++;
            return orig;
        }
        c_tx_err++;
        return -3;
    }
    /* Timeout sin TOK: retener el descriptor (el reintento del
       llamador reespera en la rama superior); a los 3 seguidos,
       reset del chip (rx_repara) para recuperar un TOK perdido. */
    c_tx_err++;
    if (++tx_to_n >= 3) {
        rx_repara();
        tx_ocupado = 0;
        tx_to_n = 0;
    }
    return -3;
}

/* Lee 'n' bytes del anillo con vuelta. */
static void rx_copia(int off, uint8_t *dst, int n) {
    int i;
    for (i = 0; i < n; i++)
        dst[i] = rx_anillo[(off + i) & RX_MASCARA];
}

int red_rx(uint8_t *marco, int max) {
    uint8_t cab[4];
    int estado, tam, util, cons, i, viejo;
    uint16_t s;
    /* v2.4.3: el anillo se "ensucia" solo (stale tras wrap). Sin
       marcar lo consumido, un relectura devuelve duplicados y un
       tam corrupto desyncroniza rx_pos para siempre: la recepcion
       moria en silencio tras ~16K (visto con 70K locales: en rx_pos
       habia texto "llen", no cabecera). der_n cuenta cabeceras
       invalidas seguidas y resetea como en RER. */
    static int der_n = 0;
    /* v2.5: watchdog de desync silencioso del anillo RX (si rx_pos
       queda en una cabecera ya consumida, red_rx devuelve 0 para
       siempre sin disparar der_n/RER; ARP y TCP mueren en silencio).
       Si el anillo lleva >2 s vacio siendo sondeado, se repara. */
    static uint32_t vacio_desde = 0;
    static int vacio_activo = 0;
    if (!presente) return -1;
    if (es_virtio) return vio_rx(marco, max);
    if (!marco || max <= 0) return -2;
    s = inw_b(R_ISR);
    if (s & INT_RER) outw_b(R_ISR, INT_RER);   /* solo RER: TOK/ROK
        los consume quien los atiende (Tx y anillo) */
    if (s & INT_RER) {
        rx_repara();
        der_n = 0;
        return 0;
    }
    rx_copia(rx_pos, cab, 4);
    estado = cab[0] | (cab[1] << 8);
    tam = cab[2] | (cab[3] << 8);   /* incluye CRC (4 B) */
    if (!(estado & 0x01)) {
        uint32_t ahora = irq_ticks();
        if (!vacio_activo) {
            vacio_activo = 1;
            vacio_desde = ahora;
        } else if ((int32_t)(ahora - vacio_desde) > 200u) {
            vacio_activo = 0;
            der_n = 0;
            rx_repara();
        }
        return 0; /* vacio o ya consumido */
    }
    if (tam < 14 + 4 || tam > 1514 + 4) {
        /* Cabecera corrupta (sobreescritura silenciosa en rafaga o
           DMA a medias). Sin avance por cons corrupto: reintentos y
           reset persistente. Transitorios se resuelven solos. */
        if (++der_n > 64) {
            rx_repara();
            der_n = 0;
        }
        return 0;
    }
    der_n = 0;
    vacio_activo = 0;
    util = tam - 4;   /* sin CRC final */
    if (util > max) {
        /* No cabe: se descarta (estadistica) y se avanza. */
        c_rx_err++;
        viejo = rx_pos;
        cons = (4 + tam + 3) & ~3;
        rx_pos = (rx_pos + cons) & RX_MASCARA;
        for (i = 0; i < 4; i++) rx_anillo[(viejo + i) & RX_MASCARA] = 0;
        outw_b(R_CAPR, (uint16_t)((rx_pos + RX_ANILLO - 16) & RX_MASCARA));
        return 0;
    }
    for (i = 0; i < util; i++)
        marco[i] = rx_anillo[(rx_pos + 4 + i) & RX_MASCARA];
    viejo = rx_pos;
    cons = (4 + tam + 3) & ~3;
    rx_pos = (rx_pos + cons) & RX_MASCARA;
    /* Marca consumido ANTES de liberar con CAPR: la NIC solo reusa
       lo liberado, asi no se pisa nada en vuelo. */
    for (i = 0; i < 4; i++) rx_anillo[(viejo + i) & RX_MASCARA] = 0;
    outw_b(R_CAPR, (uint16_t)((rx_pos + RX_ANILLO - 16) & RX_MASCARA));
    c_rx_ok++;
    return util;
}
