/* nsfetch.c: fetch HTTP/HTTPS para NetSurf (Hito 2).
 * Motor TLS movido de https.c (sin duplicar); http via u_http_trae;
 * redirecciones 301/302/303/307/308 con Location (max 3).
 * Sin UNIX/BSD/Windows: solo u_* + BearSSL, enlazado estatico. */
#include "ulib.h"
#include "nsfetch.h"
#include "nsta.h"
#include "nsca.h"
#include "bearssl.h"
#include <time.h>

/* ---- buffer comun (http y https comparten; static como https.c) ---- */
static unsigned char HCUERPO[U_HTTP_MAX_CPO + 1];
static unsigned char iobuf[36864];

static unsigned int ahora(void) {
    int t = u_ticks();
    return t < 0 ? 0u : (unsigned int)t;
}

/* Entropia de test (movida de https.c): reloj + ticks + jitter.
   Suficiente para el stub; internet real pendiente (Hito 4). */
static void semilla(unsigned char *s, int n) {
    int i = 0, k;
    unsigned int v6[6];
    unsigned int t;
    if (u_reloj(v6) == 0) {
        for (k = 0; k < 6 && i < n; k++) {
            unsigned int v = v6[k];
            int b;
            for (b = 0; b < 4 && i < n; b++) {
                s[i++] = (unsigned char)(v & 0xFFu);
                v >>= 8;
            }
        }
    }
    for (k = 0; k < 24 && i < n; k++) {
        t = ahora();
        s[i++] = (unsigned char)(t & 0xFFu);
        s[i++] = (unsigned char)((t >> 11) & 0xFFu);
        u_dormir(6 + (k & 1) * 4);
        if (i + 2 > n) break;
        t = ahora() - t;
        s[i++] = (unsigned char)(t & 0xFFu);
    }
    while (i < n) {
        unsigned int q;
        t = ahora() * 2654435761u + (unsigned int)i * 40503u;
        q = (unsigned int)i & 15u;
        s[i++] = (unsigned char)((t >> q) & 0xFFu);
    }
}

/* Peticion HTTPS cruda a traves de BearSSL; alimenta el parser
   incremental u_http (mismo que http). Rellena h (codigo y
   cabeceras) y deja el cuerpo en cuerpo[0..cap).
   metodo "GET"/"POST" (otro -> E_URL); extra son cabeceras
   "N: v\r\n" ya validadas (p. ej. Cookie, o 0); post/npost cuerpo
   a enviar (solo POST, se ignora en GET). espera 0=6000 ms.
   Devuelve codigo NSFETCH_* y suite/detalle. */
static int https_pide_x(const char *url, const char *metodo,
                        const char *extra, const unsigned char *post,
                        int npost, unsigned char *cuerpo, int cap,
                        unsigned espera,
                        u_http_res_t *h,
                        unsigned *psuite, int *pdetalle,
                        u_http_rx_cb cb, u_http_cab_cb cab_cb, void *pw) {
    u_http_url_t u;
    unsigned int ip;
    int id = -1, npet = 0, penv = 0, k = -100, cerrando = 0, trunc = 0;
    unsigned int fin_cierre = 0, t0, fin;
    static unsigned char pet[8192];
    int nb = 0;
    int es_post;
    static br_ssl_client_context sc;
    static br_x509_minimal_context xc;
    /* v2.4.3-browser: 128 B de entropia (64 se quedaba justo con
       ECDHE: BR_ERR_NO_RANDOM=8 en algun entorno). */
    static unsigned char sem[128];
    /* v2.5 streaming: contextos guardados para anidar fetches (imagenes
       del layout entre trozos) sin pisar el TLS exterior. */
    static unsigned char *bk_sc = 0, *bk_xc = 0, *bk_io = 0;
    if (cb && !bk_sc) {
        bk_sc = (unsigned char *)u_malloc(
            (int)sizeof(br_ssl_client_context));
        bk_xc = (unsigned char *)u_malloc(
            (int)sizeof(br_x509_minimal_context));
        bk_io = (unsigned char *)u_malloc((int)sizeof(iobuf));
        if (!bk_sc || !bk_xc || !bk_io) bk_sc = 0;
    }
    if ((!cuerpo && !cb) || (cap <= 0 && !cb)) return NSFETCH_E_URL;
    if (!espera) espera = 30000u;
    es_post = metodo && metodo[0] == 'P' && metodo[1] == 'O' &&
              metodo[2] == 'S' && metodo[3] == 'T' &&
              metodo[4] == 0;
    if (metodo && metodo[0] && !es_post &&
        !(metodo[0] == 'G' && metodo[1] == 'E' &&
          metodo[2] == 'T' && metodo[3] == 0))
        return NSFETCH_E_URL;
    if (u_http_url(url, &u) || u.esquema != 1) return NSFETCH_E_URL;
    {
        int i, inten;
        red_if_t rif;
        red_cfg_t cfg;
        for (i = 0; i < 32; i++) ((unsigned char *)&rif)[i] = 0;
        for (inten = 0; inten < 3; inten++) {
            if (!u_red_interfaz(&rif) && rif.presente) break;
            u_dormir(80);
        }
        if (!rif.presente) {
            *pdetalle = 901;
            return NSFETCH_E_RED;
        }
        /* v2.4.3-browser: la lectura de configuracion puede fallar de
           forma transitoria (en maquina real salia ERR red 902 tras
           cargar bien el buscador). Se reintenta y, si aun asi no se
           puede leer, se sigue: DNS y la conexion son la prueba real
           de que hay red; sin IP de verdad fallaran ellos. */
        for (inten = 0; inten < 8; inten++) {
            for (i = 0; i < 16; i++) ((unsigned char *)&cfg)[i] = 0;
            if (!u_red_configurar_leer(&cfg) && cfg.ip) break;
            u_dormir(120);
        }
    }
    if (u.es_ip) {
        ip = u.ip;
    } else {
        u_dns_res_t dr;
        int i, kd;
        for (i = 0; i < 16; i++) ((unsigned char *)&dr)[i] = 0;
        kd = u_dns_resuelve3(u.host, 0, 0, &dr,
                             espera > 10000u ? 10000u : espera);
        if (kd) {
            /* v2.4.3-browser: reintento unico (DNS transitorio), corto */
            u_dormir(150);
            kd = u_dns_resuelve3(u.host, 0, 0, &dr, 2500u);
        }
        if (kd) {
            *pdetalle = kd;
            return NSFETCH_E_DNS;
        }
        ip = dr.ip;
    }
    t0 = ahora();
    id = u_tcp_abrir(ip, u.puerto, 0);
    if (id <= 0) {
        /* v2.4.3-browser: un reintento de conexion (slirp puede
           tardar en establecerla con servidores lejanos). */
        u_dormir(400);
        id = u_tcp_abrir(ip, u.puerto, 0);
    }
    if (id <= 0) {
        *pdetalle = 903;
        return NSFETCH_E_RED;
    }
    /* v2.4.3-browser: plazo desde la conexion establecida (el SYN del
       kernel puede tardar ~10 s bajo carga y no debe comerselo). */
    {
        /* Misma forma que u_http_pide_x (GET/POST, Host con puerto
           no estandar, Connection: close, UA, Accept, Content-Length
           en POST y cabeceras extra ya validadas). */
        int t = 0, j, q;
        static const char g_ver[] = " HTTP/1.0\r\nHost: ";
        static const char g_base[] = "\r\nConnection: close\r\n"
                                     "User-Agent: FacilOS32-Fetch/0.2\r\n"
                                     "Accept: */*\r\n";
        static const char g_ct[] = "Content-Type: "
                                   "application/x-www-form-urlencoded\r\n"
                                   "Content-Length: ";
        if (npost < 0 || npost > 2048) {
            u_tcp_abortar(id);
            return NSFETCH_E_URL;
        }
        if (es_post) {
            static const char m[] = "POST ";
            for (j = 0; m[j] && t < 8100; j++) pet[t++] = m[j];
        } else {
            static const char m[] = "GET ";
            for (j = 0; m[j] && t < 8100; j++) pet[t++] = m[j];
        }
        for (j = 0; u.ruta[j] && t < 8100; j++) pet[t++] = u.ruta[j];
        for (j = 0; g_ver[j] && t < 8100; j++) pet[t++] = g_ver[j];
        for (j = 0; u.host[j] && t < 8100; j++) pet[t++] = u.host[j];
        if (!((u.esquema == 1 && u.puerto == 443) ||
              (u.esquema == 0 && u.puerto == 80))) {
            int v = u.puerto;
            char tmp[8];
            q = 0;
            if (t + 1 >= 8100) {
                u_tcp_abortar(id);
                return NSFETCH_E_URL;
            }
            pet[t++] = ':';
            if (!v) tmp[q++] = '0';
            while (v && q < 7) {
                tmp[q++] = (char)('0' + v % 10);
                v /= 10;
            }
            while (q > 0) {
                q--;
                if (t + 1 >= 8100) {
                    u_tcp_abortar(id);
                    return NSFETCH_E_URL;
                }
                pet[t++] = tmp[q];
            }
        }
        for (j = 0; g_base[j] && t < 8100; j++) pet[t++] = g_base[j];
        if (es_post) {
            int v = npost;
            char tmp[12];
            for (j = 0; g_ct[j] && t < 8100; j++) pet[t++] = g_ct[j];
            q = 0;
            if (!v) tmp[q++] = '0';
            while (v && q < 11) {
                tmp[q++] = (char)('0' + v % 10);
                v /= 10;
            }
            if (v || !q) {
                u_tcp_abortar(id);
                return NSFETCH_E_URL;
            }
            while (q > 0) {
                q--;
                if (t + 1 >= 8100) {
                    u_tcp_abortar(id);
                    return NSFETCH_E_URL;
                }
                pet[t++] = tmp[q];
            }
            if (t + 2 >= 8100) {
                u_tcp_abortar(id);
                return NSFETCH_E_URL;
            }
            pet[t++] = '\r';
            pet[t++] = '\n';
        }
        if (extra && extra[0]) {
            /* Solo imprimibles + pares \r\n (como u_http_trae_x). */
            int o = 0;
            while (extra[o] && t < 8100) {
                unsigned char c = (unsigned char)extra[o];
                if (c == '\r') {
                    if (extra[o + 1] != '\n') {
                        u_tcp_abortar(id);
                        return NSFETCH_E_URL;
                    }
                    pet[t++] = '\r';
                    pet[t++] = '\n';
                    o += 2;
                    continue;
                }
                if (c == '\n' || c < 32 || c > 126) {
                    if (!(c == '\t')) {
                        u_tcp_abortar(id);
                        return NSFETCH_E_URL;
                    }
                }
                pet[t++] = c;
                o++;
            }
            if (extra[o]) {
                u_tcp_abortar(id);
                return NSFETCH_E_URL;
            }
        }
        if (t + 2 >= 8100) {
            u_tcp_abortar(id);
            return NSFETCH_E_URL;
        }
        pet[t++] = '\r';
        pet[t++] = '\n';
        if (es_post && npost > 0) {
            if (!post || t + npost >= 8192) {
                u_tcp_abortar(id);
                return NSFETCH_E_URL;
            }
            for (j = 0; j < npost; j++) pet[t++] = post[j];
        }
        if (t >= 8192 || !u.ruta[0]) {
            u_tcp_abortar(id);
            return NSFETCH_E_URL;
        }
        npet = t;
    }
    {
        long uni;
        br_ssl_client_zero(&sc);
        br_ssl_engine_set_buffer(&sc.eng, iobuf, sizeof(iobuf), 1);
        br_ssl_engine_set_versions(&sc.eng, BR_TLS12, BR_TLS12);
        br_ssl_engine_set_suites(&sc.eng, suites,
                                 sizeof(suites) / sizeof(suites[0]));
        br_ssl_engine_set_hash(&sc.eng, br_sha256_ID,
                               &br_sha256_vtable);
        br_ssl_engine_set_hash(&sc.eng, br_sha1_ID, &br_sha1_vtable);
        br_ssl_engine_set_prf_sha256(&sc.eng, &br_tls12_sha256_prf);
        br_ssl_engine_set_gcm(&sc.eng, &br_sslrec_in_gcm_vtable,
                              &br_sslrec_out_gcm_vtable);
        br_ssl_engine_set_chacha20(&sc.eng, &br_chacha20_ct_run);
        br_ssl_engine_set_poly1305(&sc.eng, &br_poly1305_ctmul32_run);
        /* v2.5: sin esto, el primer servidor que negocie ChaCha20
           cuelga en switch_chapol_out (ichapol_* nulo). */
        br_ssl_engine_set_chapol(&sc.eng,
                                 &br_sslrec_in_chapol_vtable,
                                 &br_sslrec_out_chapol_vtable);
        br_ssl_engine_set_aes_ctr(&sc.eng, &br_aes_ct_ctr_vtable);
        br_ssl_engine_set_ghash(&sc.eng, &br_ghash_ctmul32);
        br_ssl_engine_set_ec(&sc.eng, &br_ec_prime_i31);
        br_ssl_engine_set_rsavrfy(&sc.eng, br_rsa_i31_pkcs1_vrfy);
        br_ssl_engine_set_ecdsa(&sc.eng, br_ecdsa_i31_vrfy_asn1);
        /* Anclas: test (stub 10.0.2.2) + raices reales (nsca.h).
           Sin UNIX/BSD/Windows: solo tablas estaticas. */
        static br_x509_trust_anchor todas[1 + 64];
        unsigned ntas = 0;
        if (1 + NSCA_NTAS > sizeof(todas) / sizeof(todas[0])) {
            u_tcp_abortar(id);
            return NSFETCH_E_RED;
        }
        todas[0].dn.data = (unsigned char *)TA_DN;
        todas[0].dn.len = sizeof(TA_DN);
        todas[0].flags = BR_X509_TA_CA;
        todas[0].pkey.key_type = BR_KEYTYPE_RSA;
        todas[0].pkey.key.rsa.n = (unsigned char *)TA_N;
        todas[0].pkey.key.rsa.nlen = sizeof(TA_N);
        todas[0].pkey.key.rsa.e = (unsigned char *)TA_E;
        todas[0].pkey.key.rsa.elen = sizeof(TA_E);
        for (ntas = 0; ntas < NSCA_NTAS; ntas++)
            todas[1 + ntas] = NSCA_TAS[ntas];
        br_x509_minimal_init(&xc, &br_sha256_vtable, todas, 1 + ntas);
        br_x509_minimal_set_rsa(&xc, &br_rsa_i31_pkcs1_vrfy);
        br_x509_minimal_set_ecdsa(&xc, &br_ec_prime_i31,
                                  &br_ecdsa_i31_vrfy_asn1);
        br_x509_minimal_set_hash(&xc, br_sha256_ID,
                                 &br_sha256_vtable);
        br_x509_minimal_set_hash(&xc, br_sha1_ID, &br_sha1_vtable);
        /* v2.5: hojas ECDSA-SHA384/SHA512 (Marginalia); sin esto
           fallan con UNSUPPORTED (49). */
        br_x509_minimal_set_hash(&xc, br_sha384_ID,
                                 &br_sha384_vtable);
        br_x509_minimal_set_hash(&xc, br_sha512_ID,
                                 &br_sha512_vtable);
        uni = time(0);
        if (uni < 0) {
            u_tcp_abortar(id);
            return NSFETCH_E_RED;
        }
        /* BearSSL cuenta dias desde el 0000-01-01 (= 719528 el
           1970-01-01; ver su propio codigo de test en x509_minimal).
           Con 719163 el cliente vivia 365 dias atras y los certs
           nuevos parecian futuros (EXPIRED 54). */
        br_x509_minimal_set_time(&xc,
                                 (uint32_t)(uni / 86400L + 719528L),
                                 (uint32_t)(uni % 86400L));
        br_ssl_engine_set_x509(&sc.eng, &xc.vtable);
        semilla(sem, (int)sizeof(sem));
        br_ssl_engine_inject_entropy(&sc.eng, sem, sizeof(sem));
        br_ssl_client_reset(&sc, u.host, 0);
    }
    u_http_res_inicia(h);
    h->cuerpo_cb = cb;
    h->cab_cb = cab_cb;
    h->cuerpo_pw = pw;
    /* v2.4.3-browser: espera en ms -> ticks (ahora() es 100 Hz).
       Antes fin=t0+espera convertia 6 s en 60 s y una imagen lenta
       bloqueaba el layout un minuto. */
    fin = ahora() + espera / 10u + 1u;
    for (;;) {
        unsigned st;
        if ((int)(ahora() - fin) >= 0) {
            u_tcp_abortar(id);
            id = -1;
            k = -1;
            break;
        }
        if (cerrando && (int)(ahora() - fin_cierre) >= 0) {
            k = br_ssl_engine_last_error(&sc.eng);
            break;
        }
        st = br_ssl_engine_current_state(&sc.eng);
        if (st & BR_SSL_CLOSED) {
            k = br_ssl_engine_last_error(&sc.eng);
            break;
        }
        if (st & BR_SSL_SENDREC) {
            unsigned char *b;
            size_t tl;
            int n, env = 0;
            b = (unsigned char *)br_ssl_engine_sendrec_buf(&sc.eng,
                                                           &tl);
            n = (int)tl;
            while (env < n) {
                int trozo = n - env, w;
                if (trozo > 536) trozo = 536;
                if ((int)(ahora() - fin) >= 0) break;
                w = u_tcp_enviar(id, b + env, trozo);
                if (w > 0) {
                    env += w;
                    continue;
                }
                if (w != -8) {
                    u_tcp_abortar(id);
                    id = -1;
                    break;
                }
                u_dormir(50);
            }
            if (id < 0) {
                k = -100;
                break;
            }
            if ((int)(ahora() - fin) >= 0) continue;
            br_ssl_engine_sendrec_ack(&sc.eng, (size_t)n);
            continue;
        }
        if ((st & BR_SSL_SENDAPP) && penv < npet) {
            unsigned char *b;
            size_t tl;
            int n, manda;
            b = (unsigned char *)br_ssl_engine_sendapp_buf(&sc.eng,
                                                           &tl);
            n = (int)tl;
            manda = npet - penv;
            if (manda > 0 && n > 0) {
                int j;
                if (manda > n) manda = n;
                for (j = 0; j < manda; j++)
                    b[j] = pet[penv + j];
                br_ssl_engine_sendapp_ack(&sc.eng, (size_t)manda);
                penv += manda;
                br_ssl_engine_flush(&sc.eng, 0);
                continue;
            }
            br_ssl_engine_flush(&sc.eng, 0);
        }
        if (st & BR_SSL_RECVREC) {
            unsigned char *b;
            size_t tl;
            int n, rr;
            b = (unsigned char *)br_ssl_engine_recvrec_buf(&sc.eng,
                                                           &tl);
            n = (int)tl;
            if (n <= 0) continue;
            {
                unsigned short esp;
                unsigned int rest =
                    (unsigned int)((int)(fin - ahora()));
                if (n > 4096) n = 4096;
                esp = rest > 5000 ? 5000 :
                      (rest ? (unsigned short)rest : 1);
                rr = u_tcp_recibir(id, b, n, esp);
            }
            if (rr > 0) {
                br_ssl_engine_recvrec_ack(&sc.eng, (size_t)rr);
                continue;
            }
            if (!rr) {
                /* sin datos: cae al flush final */
            } else {
                if (cerrando) {
                    k = br_ssl_engine_last_error(&sc.eng);
                    break;
                }
                br_ssl_engine_close(&sc.eng);
                cerrando = 1;
                fin_cierre = ahora() + 500u;
                continue;
            }
        }
        if (st & BR_SSL_RECVAPP) {
            unsigned char *b;
            size_t tl;
            int n, rc;
            b = (unsigned char *)br_ssl_engine_recvapp_buf(&sc.eng,
                                                           &tl);
            n = (int)tl;
            if (!n) {
                u_dormir(50);
                continue;
            }
            if (!cb && nb + n > cap) {
                /* v2.4.3-browser: pagina mayor que el bufer: se
                   alimenta solo hasta cap y se corta limpio (el
                   HTML truncado se parsea igual), en vez de abortar
                   con E_CUERPO ("pagina demasiado grande"). */
                int take = cap - nb;
                if (take > 0) {
                    int rc2 = u_http_res_datos(h, b, take, cuerpo,
                                               cap, &nb);
                    (void)rc2;
                }
                trunc = 1;
                k = BR_ERR_OK;
                (void)u_tcp_cerrar(id);
                id = -1;
                break;
            }
            if (cb && bk_sc) {
                u_memcpy(bk_sc, &sc, (int)sizeof(sc));
                u_memcpy(bk_xc, &xc, (int)sizeof(xc));
                u_memcpy(bk_io, iobuf, (int)sizeof(iobuf));
            }
            rc = u_http_res_datos(h, b, n, cuerpo,
                                  cap, &nb);
            if (cb && bk_sc) {
                u_memcpy(&sc, bk_sc, (int)sizeof(sc));
                u_memcpy(&xc, bk_xc, (int)sizeof(xc));
                u_memcpy(iobuf, bk_io, (int)sizeof(iobuf));
            }
            if (rc < 0) {
                u_tcp_abortar(id);
                id = -1;
                *pdetalle = h->err;
                return NSFETCH_E_RED;
            }
            /* v2.5 streaming: plazo por inactividad (ver ulib). */
            if (cb)
                fin = ahora() + espera / 10u + 1u;
            br_ssl_engine_recvapp_ack(&sc.eng, (size_t)n);
            if (rc > 0 || h->estado == U_HTTP_ST_OK) {
                k = BR_ERR_OK;
                (void)u_tcp_cerrar(id);
                id = -1;
                break;
            }
            continue;
        }
        br_ssl_engine_flush(&sc.eng, 0);
        u_dormir(20);
    }
    if (id >= 0) {
        if (k == BR_ERR_OK)
            (void)u_tcp_cerrar(id);
        else
            u_tcp_abortar(id);
    }
    if (k != BR_ERR_OK) {
        *pdetalle = k < 0 ? -k : k;
        return NSFETCH_E_RED;
    }
    {
        br_ssl_session_parameters prm;
        br_ssl_engine_get_session_parameters(&sc.eng, &prm);
        *psuite = (unsigned int)prm.cipher_suite;
    }
    {
        int e = u_http_res_fin(h);
        if (e < 0 && !trunc && h->estado != U_HTTP_ST_OK) {
            *pdetalle = h->err;
            return NSFETCH_E_RED;
        }
    }
    if (!cb)
        cuerpo[h->cuerpo_n < cap ? h->cuerpo_n
                                 : cap] = 0;
    return NSFETCH_OK;
}

/* v2.8 (galletas): host en minusculas para el tarro (igual que
   u_http_url_t.host). */
static void ck_host(const char *url, char *sal, int max) {
    int i = 0, j = 0;
    while (url[i] && url[i] != ':' && i < 8) i++;
    if (url[i] == ':' && url[i + 1] == '/' && url[i + 2] == '/')
        i += 3;
    else
        i = 0;
    while (url[i] && url[i] != '/' && url[i] != ':' &&
           url[i] != '?' && url[i] != '#' && j + 1 < max) {
        unsigned char c = (unsigned char)url[i++];
        sal[j++] = (char)(c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c);
    }
    sal[j] = 0;
}

/* Guarda todos los Set-Cookie de la respuesta en el tarro. */
static void ck_guarda(const char *host, const u_http_res_t *h) {
    int k;
    char v[256];
    if (!host || !host[0]) return;
    for (k = 0; k < 16; k++) {
        if (u_http_cabecera_n(h, "set-cookie", k, v,
                              (int)sizeof(v)) < 0)
            break;
        u_http_galleta_guarda(host, v);
    }
}

/* Sigue redirecciones 301/302/303/307/308 con Location (max 3).
   http via u_http_trae; https via motor BearSSL. */
int nsfetch_get(const char *url, nsfetch_res_t *r) {
    char cur[U_HTTP_MAX_URL + 1];
    int redir = 0, i = 0;
    if (!url || !r) return NSFETCH_E_URL;
    r->cuerpo = (const char *)HCUERPO;
    r->tam = 0;
    r->codigo = 0;
    r->suite = 0;
    r->detalle = 0;
    HCUERPO[0] = 0;
    while (url[i] && i < U_HTTP_MAX_URL) {
        cur[i] = url[i];
        i++;
    }
    cur[i] = 0;
    if (!cur[0] || i >= U_HTTP_MAX_URL) return NSFETCH_E_URL;
    for (;;) {
        u_http_url_t u;
        u_http_res_t h;
        int cod;
        if (u_http_url(cur, &u)) return NSFETCH_E_URL;
        if (u.esquema != 0 && u.esquema != 1) return NSFETCH_E_URL;
        u_http_res_inicia(&h);
        if (u.esquema == 0) {
            int rc = u_http_trae(cur, &h, HCUERPO,
                                 U_HTTP_MAX_CPO, 10000u);
            if (rc < 0) {
                /* v2.4.3-browser: cuerpo que llena el bufer (-8) con
                   cabeceras 2xx ya recibidas: se acepta truncado en
                   vez de error (paginas >cap se ven parciales). */
                if (!(rc == -8 && h.codigo >= 200 && h.codigo <= 299 &&
                      h.cuerpo_n > 0)) {
                    r->detalle = -rc;
                    if (rc == -2 || rc == -1) return NSFETCH_E_URL;
                    if (rc == -3 || rc == -4) return NSFETCH_E_DNS;
                    return NSFETCH_E_RED;
                }
            }
            cod = h.codigo;
        } else {
            int det = 0, rc;
            unsigned su = 0;
            rc = https_pide_x(cur, "GET", 0, 0, 0, HCUERPO,
                                U_HTTP_MAX_CPO, 30000u, &h, &su, &det,
                                0, 0, 0);
            if (rc != NSFETCH_OK) {
                r->detalle = det;
                return rc;
            }
            cod = h.codigo;
            r->suite = su;
        }
        if (cod != 301 && cod != 302 && cod != 303 &&
            cod != 307 && cod != 308) {
            r->codigo = cod;
            r->tam = (int)h.cuerpo_n;
            HCUERPO[r->tam < U_HTTP_MAX_CPO ? r->tam
                                            : U_HTTP_MAX_CPO] = 0;
            return NSFETCH_OK;
        }
        if (++redir > 3) return NSFETCH_E_REDIR;
        {
            char loc[U_HTTP_MAX_URL + 1];
            char nxt[U_HTTP_MAX_URL + 1];
            int q;
            if (u_http_cabecera(&h, "Location", loc,
                                (int)sizeof(loc)) < 0)
                return NSFETCH_E_REDIR;
            if (u_html_resuelve_url(cur, loc, nxt)) return NSFETCH_E_URL;
            for (q = 0; nxt[q] && q < U_HTTP_MAX_URL; q++)
                cur[q] = nxt[q];
            cur[q] = 0;
        }
    }
}

/* GET con galletas: como nsfetch_get pero manda Cookie del tarro y
   guarda los Set-Cookie de cada respuesta (incluidas las de las
   redirecciones intermedias). */
int nsfetch_get_ck_to(const char *url, nsfetch_res_t *r, unsigned espera) {
    char cur[U_HTTP_MAX_URL + 1];
    int redir = 0, i = 0;
    unsigned t_http = espera ? espera : 10000u;
    unsigned t_tls = espera ? espera : 30000u;
    if (!url || !r) return NSFETCH_E_URL;
    if (t_http > 120000u) t_http = 120000u;
    if (t_tls > 120000u) t_tls = 120000u;
    r->cuerpo = (const char *)HCUERPO;
    r->tam = 0;
    r->codigo = 0;
    r->suite = 0;
    r->detalle = 0;
    HCUERPO[0] = 0;
    while (url[i] && i < U_HTTP_MAX_URL) {
        cur[i] = url[i];
        i++;
    }
    cur[i] = 0;
    if (!cur[0] || i >= U_HTTP_MAX_URL) return NSFETCH_E_URL;
    for (;;) {
        u_http_url_t u;
        u_http_res_t h;
        char host[256], ck[512];
        const char *extra = 0;
        int cod;
        if (u_http_url(cur, &u)) return NSFETCH_E_URL;
        if (u.esquema != 0 && u.esquema != 1) return NSFETCH_E_URL;
        ck_host(cur, host, (int)sizeof(host));
        if (u_http_galleta_cab(host, ck, (int)sizeof(ck)) > 0)
            extra = ck;
        u_http_res_inicia(&h);
        if (u.esquema == 0) {
            int rc = u_http_trae_x(cur, "GET", extra, 0, 0, &h,
                                   HCUERPO, U_HTTP_MAX_CPO,
                                   t_http);
            if (rc < 0) {
                /* v2.4.3-browser: cuerpo que llena el bufer (-8) con
                   cabeceras 2xx ya recibidas: se acepta truncado en
                   vez de error (paginas >cap se ven parciales). */
                if (!(rc == -8 && h.codigo >= 200 && h.codigo <= 299 &&
                      h.cuerpo_n > 0)) {
                    r->detalle = -rc;
                    if (rc == -2 || rc == -1) return NSFETCH_E_URL;
                    if (rc == -3 || rc == -4) return NSFETCH_E_DNS;
                    return NSFETCH_E_RED;
                }
            }
            cod = h.codigo;
        } else {
            int det = 0, rc;
            unsigned su = 0;
            rc = https_pide_x(cur, "GET", extra, 0, 0, HCUERPO,
                              U_HTTP_MAX_CPO, t_tls, &h, &su, &det,
                              0, 0, 0);
            if (rc != NSFETCH_OK) {
                r->detalle = det;
                return rc;
            }
            cod = h.codigo;
            r->suite = su;
        }
        ck_guarda(host, &h);
        if (cod != 301 && cod != 302 && cod != 303 &&
            cod != 307 && cod != 308) {
            r->codigo = cod;
            r->tam = (int)h.cuerpo_n;
            HCUERPO[r->tam < U_HTTP_MAX_CPO ? r->tam
                                            : U_HTTP_MAX_CPO] = 0;
            return NSFETCH_OK;
        }
        if (++redir > 3) return NSFETCH_E_REDIR;
        {
            char loc[U_HTTP_MAX_URL + 1];
            char nxt[U_HTTP_MAX_URL + 1];
            int q;
            if (u_http_cabecera(&h, "Location", loc,
                                (int)sizeof(loc)) < 0)
                return NSFETCH_E_REDIR;
            if (u_html_resuelve_url(cur, loc, nxt)) return NSFETCH_E_URL;
            for (q = 0; nxt[q] && q < U_HTTP_MAX_URL; q++)
                cur[q] = nxt[q];
            cur[q] = 0;
        }
    }
}

/* Compatibilidad: timeout por defecto (10 s http / 30 s https; los
   handshakes TLS reales en QEMU pasan de 6 s con sitios lentos, y
   una pagina de 150K puede rozar los 20 s en esta emulacion). */
int nsfetch_get_ck(const char *url, nsfetch_res_t *r) {
    return nsfetch_get_ck_to(url, r, 0);
}

/* POST con galletas: una sola peticion sin seguir redirecciones.
   extra viaja tras la Cookie (p. ej. Content-Type). */
int nsfetch_post_ck(const char *url, const unsigned char *post,
                    int npost, const char *extra,
                    nsfetch_res_t *r) {
    char host[256], comb[2048];
    u_http_res_t h;
    int rc, k = 0, n, det = 0;
    unsigned su = 0;
    if (!url || !r) return NSFETCH_E_URL;
    if (npost < 0) return NSFETCH_E_URL;
    r->cuerpo = (const char *)HCUERPO;
    r->tam = 0;
    r->codigo = 0;
    r->suite = 0;
    r->detalle = 0;
    HCUERPO[0] = 0;
    ck_host(url, host, (int)sizeof(host));
    {
        char ck[512];
        if (u_http_galleta_cab(host, ck, (int)sizeof(ck)) > 0) {
            int q = 0;
            while (ck[q] && k + 1 < (int)sizeof(comb)) {
                comb[k++] = ck[q++];
            }
        }
    }
    if (extra && extra[0]) {
        int q = 0;
        while (extra[q] && k + 1 < (int)sizeof(comb)) {
            comb[k++] = extra[q++];
        }
    }
    comb[k] = 0;
    rc = nsfetch_trae_x(url, "POST", comb[0] ? comb : extra,
                        post, npost, &h, HCUERPO,
                        U_HTTP_MAX_CPO, 12000u, &su, &det);
    if (rc != 0) {
        /* http: codigos lib (-1..); https: ya NSFETCH_* */
        if (rc == -1 || rc == -2) return NSFETCH_E_URL;
        if (rc == -3 || rc == -4) return NSFETCH_E_DNS;
        if (rc < 0) {
            r->detalle = det ? det : -rc;
            return NSFETCH_E_RED;
        }
        r->detalle = det;
        return rc;
    }
    r->suite = su;
    ck_guarda(host, &h);
    r->codigo = h.codigo;
    r->tam = (int)h.cuerpo_n;
    HCUERPO[r->tam < U_HTTP_MAX_CPO ? r->tam : U_HTTP_MAX_CPO] = 0;
    return NSFETCH_OK;
}

/* Trae una URL http o https en el buffer del llamador (una sola
   peticion, sin seguir redirecciones: como u_http_trae_x).
   metodo "GET"/"POST" (otro -> -1); extra son cabeceras "N: v\r\n"
   (p. ej. Cookie, o 0); post/npost cuerpo (solo POST).
   http delega en u_http_trae_x; https usa BearSSL.
   Mismos codigos que u_http_trae_x (-1 args, -2 URL, -3 NXDOMAIN,
   -4 DNS, -5 red/timeout, -6 malformada, -7 transferencia no
   soportada, -8 cuerpo truncado). suite/detalle solo en https
   (pueden ser 0). */
int nsfetch_trae_x(const char *url, const char *metodo, const char *extra,
                   const unsigned char *post, int npost, u_http_res_t *r,
                   unsigned char *cuerpo, int cap, unsigned espera,
                   unsigned *psuite, int *pdetalle) {
    u_http_url_t u;
    if (!url || !r || !cuerpo || cap <= 0) return -1;
    if (psuite) *psuite = 0;
    if (pdetalle) *pdetalle = 0;
    if (u_http_url(url, &u)) return -2;
    if (u.esquema != 0 && u.esquema != 1) return -2;
    if (u.esquema == 0) {
        return u_http_trae_x(url, metodo, extra, post, npost, r,
                             cuerpo, cap, espera);
    } {
        unsigned su = 0;
        int det = 0, rc;
        rc = https_pide_x(url, metodo, extra, post, npost, cuerpo,
                          cap, espera, r, &su, &det, 0, 0, 0);
        if (psuite) *psuite = su;
        if (pdetalle) *pdetalle = det;
        if (rc == NSFETCH_OK) return 0;
        if (rc == NSFETCH_E_URL) return -2;
        if (rc == NSFETCH_E_DNS) return -4;
        if (rc == NSFETCH_E_CUERPO) return -8;
        return -5;
    }
}

/* v2.5: GET en streaming (sin acumular el cuerpo). Ver nsfetch.h. */
typedef struct {
    nsfetch_rx_cb cb;
    void *pw;
    int codigo;
    int abort;   /* 1 redireccion, 2 http-error, 3 tipo, 4 cb usuario */
} nsfs_ctx;

static int nsfs_cab(u_http_res_t *r, void *pw) {
    nsfs_ctx *c = (nsfs_ctx *)pw;
    char ct[128];
    c->codigo = r->codigo;
    if (r->codigo == 301 || r->codigo == 302 || r->codigo == 303 ||
        r->codigo == 307 || r->codigo == 308) {
        c->abort = 1;
        return 1;
    }
    if (r->codigo < 200 || r->codigo > 299) {
        c->abort = 2;
        return 1;
    }
    if (u_http_cabecera(r, "content-type", ct, (int)sizeof(ct)) >= 0) {
        int i, j, ok = 0;
        for (i = 0; ct[i] && !ok; i++) {
            const char *w = "html";
            for (j = 0; w[j]; j++) {
                char a = ct[i + j];
                if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
                if (a != w[j]) break;
            }
            if (!w[j]) ok = 1;
        }
        if (!ok) {
            c->abort = 3;
            return 1;
        }
    }
    return 0;
}

static int nsfs_rx(const unsigned char *d, int n, void *pw) {
    nsfs_ctx *c = (nsfs_ctx *)pw;
    if (c->cb(d, n, c->pw)) {
        c->abort = 4;
        return 1;
    }
    return 0;
}

int nsfetch_get_stream(const char *url, nsfetch_rx_cb cb, void *pw,
                       int *pcodigo, int *pdetalle,
                       char *final, int capfinal) {
    char cur[U_HTTP_MAX_URL + 1];
    int redir = 0, i = 0;
    if (!url || !cb) return NSFETCH_E_URL;
    if (pcodigo) *pcodigo = 0;
    if (pdetalle) *pdetalle = 0;
    while (url[i] && i < U_HTTP_MAX_URL) {
        cur[i] = url[i];
        i++;
    }
    cur[i] = 0;
    if (!cur[0] || i >= U_HTTP_MAX_URL) return NSFETCH_E_URL;
    for (;;) {
        u_http_url_t u;
        u_http_res_t h;
        char host[256], ck[512];
        const char *extra = 0;
        nsfs_ctx ctx;
        int rc, det = 0;
        if (u_http_url(cur, &u)) return NSFETCH_E_URL;
        if (u.esquema != 0 && u.esquema != 1) return NSFETCH_E_URL;
        ck_host(cur, host, (int)sizeof(host));
        if (u_http_galleta_cab(host, ck, (int)sizeof(ck)) > 0)
            extra = ck;
        u_http_res_inicia(&h);
        ctx.cb = cb;
        ctx.pw = pw;
        ctx.codigo = 0;
        ctx.abort = 0;
        if (u.esquema == 0) {
            rc = u_http_trae_stream(cur, "GET", extra, 0, 0, &h,
                                    nsfs_rx, nsfs_cab, &ctx, 120000u);
            det = rc < 0 ? -rc : 0;
        } else {
            unsigned su = 0;
            rc = https_pide_x(cur, "GET", extra, 0, 0, 0, 0, 120000u,
                              &h, &su, &det, nsfs_rx, nsfs_cab, &ctx);
            if (rc == NSFETCH_OK) rc = 0;
            else if (ctx.abort) rc = -9;
        }
        ck_guarda(host, &h);
        if (rc == 0) {
            if (pcodigo) *pcodigo = h.codigo;
            if (final && capfinal > 0) {
                int q = 0;
                while (cur[q] && q + 1 < capfinal) {
                    final[q] = cur[q];
                    q++;
                }
                final[q] = 0;
            }
            return NSFETCH_OK;
        }
        if (rc == -9) {
            if (ctx.abort == 1) {
                char loc[U_HTTP_MAX_URL + 1], nxt[U_HTTP_MAX_URL + 1];
                int q;
                if (++redir > 3) return NSFETCH_E_REDIR;
                if (u_http_cabecera(&h, "Location", loc,
                                    (int)sizeof(loc)) < 0)
                    return NSFETCH_E_REDIR;
                if (u_html_resuelve_url(cur, loc, nxt))
                    return NSFETCH_E_URL;
                for (q = 0; nxt[q] && q < U_HTTP_MAX_URL; q++)
                    cur[q] = nxt[q];
                cur[q] = 0;
                continue;
            }
            if (ctx.abort == 2) {
                if (pcodigo) *pcodigo = ctx.codigo;
                return NSFETCH_E_HTTP;
            }
            if (ctx.abort == 3) return NSFETCH_E_TIPO;
            if (pdetalle) *pdetalle = det ? det : 9;
            return NSFETCH_E_RED;
        }
        if (pdetalle) *pdetalle = det;
        if (u.esquema == 0) {
            if (rc == -2 || rc == -1) return NSFETCH_E_URL;
            if (rc == -3 || rc == -4) return NSFETCH_E_DNS;
            return NSFETCH_E_RED;
        }
        return rc;
    }
}

/* ---- v2.5: GET buffered dinamico (ver nsfetch.h) ---- */
typedef struct {
    unsigned char *buf;
    int tam, cap, max;
    int abort;   /* 1 redireccion, 2 http, 4 demasiado grande/sin mem */
    int codigo;
    /* v2.5: arena opcional del llamador (uso secuencial, un fetch
       cada vez): si el cuerpo cabe, buf apunta a ella y NO se libera
       con u_free (en_arena=1); si crece mas alla, se copia a heap. */
    unsigned char *arena;
    int arena_cap;
    int en_arena;
} dyn_ctx;

static void dyn_libera(dyn_ctx *c) {
    if (c->buf && !c->en_arena)
        u_free(c->buf);
    c->buf = 0;
    c->en_arena = 0;
}

static int dyn_cab(u_http_res_t *r, void *pw) {
    dyn_ctx *c = (dyn_ctx *)pw;
    c->codigo = r->codigo;
    if (r->codigo == 301 || r->codigo == 302 || r->codigo == 303 ||
        r->codigo == 307 || r->codigo == 308) {
        c->abort = 1;
        return 1;
    }
    if (r->codigo < 200 || r->codigo > 299) {
        c->abort = 2;
        return 1;
    }
    /* v2.5: preasignar con Content-Length (evita la cadena de
       realloc con picos de memoria en un heap de ~1.9MB). Primero en
       la arena del llamador si cabe (sin depender de un hueco libre
       grande en el heap fragmentado). */
    if (!c->buf && r->tiene_cl && r->content_length > 0 &&
        (int)r->content_length <= c->max) {
        if (c->arena && (int)r->content_length <= c->arena_cap) {
            c->buf = c->arena;
            c->cap = c->arena_cap;
            c->en_arena = 1;
        } else {
            c->buf = (unsigned char *)u_malloc((int)r->content_length);
            if (c->buf)
                c->cap = (int)r->content_length;
        }
    }
    return 0;
}

static int dyn_rx(const unsigned char *d, int n, void *pw) {
    dyn_ctx *c = (dyn_ctx *)pw;
    int i;
    unsigned char *nb;
    if (n <= 0) return 0;
    if (c->tam + n > c->max) {
        c->abort = 4;
        return 1;
    }
    if (!c->buf && c->arena) {
        c->buf = c->arena;
        c->cap = c->arena_cap;
        c->en_arena = 1;
    }
    if (c->tam + n > c->cap) {
        if (c->en_arena) {
            /* la arena se queda corta: copiar lo acumulado a heap */
            int nc = c->tam + n;
            long amplio = (long)nc * 2;
            if (amplio > c->max) amplio = c->max;
            if (amplio < nc) amplio = nc;
            nb = (unsigned char *)u_malloc((int)amplio);
            if (!nb) {
                c->abort = 4;
                return 1;
            }
            for (i = 0; i < c->tam; i++)
                nb[i] = c->buf[i];
            c->buf = nb;
            c->cap = (int)amplio;
            c->en_arena = 0;
        } else {
            int nc = c->cap ? c->cap : 8192;
            while (nc < c->tam + n) nc *= 2;
            if (nc > c->max) nc = c->max;
            nb = (unsigned char *)u_realloc(c->buf, nc);
            if (!nb) {
                c->abort = 4;
                return 1;
            }
            c->buf = nb;
            c->cap = nc;
        }
    }
    for (i = 0; i < n; i++)
        c->buf[c->tam + i] = d[i];
    c->tam += n;
    return 0;
}

int nsfetch_get_ck_dyn2(const char *url, nsfetch_res_t *r, int maxcuerpo,
                        unsigned espera, unsigned char *arena,
                        int caparena) {
    char cur[U_HTTP_MAX_URL + 1];
    int redir = 0, i = 0;
    if (!url || !r || maxcuerpo < 1) return NSFETCH_E_URL;
    r->cuerpo = 0;
    r->tam = 0;
    r->codigo = 0;
    r->suite = 0;
    r->detalle = 0;
    while (url[i] && i < U_HTTP_MAX_URL) {
        cur[i] = url[i];
        i++;
    }
    cur[i] = 0;
    if (!cur[0] || i >= U_HTTP_MAX_URL) return NSFETCH_E_URL;
    for (;;) {
        u_http_url_t u;
        u_http_res_t h;
        char host[256], ck[512];
        const char *extra = 0;
        dyn_ctx ctx;
        int rc, det = 0;
        if (u_http_url(cur, &u)) return NSFETCH_E_URL;
        if (u.esquema != 0 && u.esquema != 1) return NSFETCH_E_URL;
        ck_host(cur, host, (int)sizeof(host));
        if (u_http_galleta_cab(host, ck, (int)sizeof(ck)) > 0)
            extra = ck;
        u_http_res_inicia(&h);
        ctx.buf = 0;
        ctx.tam = 0;
        ctx.cap = 0;
        ctx.max = maxcuerpo;
        ctx.abort = 0;
        ctx.codigo = 0;
        ctx.arena = arena;
        ctx.arena_cap = caparena;
        ctx.en_arena = 0;
        if (u.esquema == 0) {
            /* http: plazo por inactividad = espera (12000 = 12 s) */
            rc = u_http_trae_stream(cur, "GET", extra, 0, 0, &h,
                                    dyn_rx, dyn_cab, &ctx,
                                    espera ? espera : 12000u);
            det = rc < 0 ? -rc : 0;
        } else {
            unsigned su = 0;
            rc = https_pide_x(cur, "GET", extra, 0, 0, 0, 0,
                              espera ? espera : 30000u,
                              &h, &su, &det, dyn_rx, dyn_cab, &ctx);
            r->suite = su;
            if (rc == NSFETCH_OK) rc = 0;
            else if (ctx.abort) rc = -9;
        }
        ck_guarda(host, &h);
        if (rc == 0) {
            r->cuerpo = (const char *)ctx.buf;
            r->tam = ctx.tam;
            r->codigo = h.codigo;
            return NSFETCH_OK;
        }
        if (rc == -9) {
            if (ctx.abort == 1) {
                char loc[U_HTTP_MAX_URL + 1], nxt[U_HTTP_MAX_URL + 1];
                int q;
                /* cab_cb aborta antes del cuerpo: buf vacio */
                ctx.tam = 0;
                if (++redir > 3) {
                    dyn_libera(&ctx);
                    return NSFETCH_E_REDIR;
                }
                if (u_http_cabecera(&h, "Location", loc,
                                    (int)sizeof(loc)) < 0) {
                    dyn_libera(&ctx);
                    return NSFETCH_E_REDIR;
                }
                if (u_html_resuelve_url(cur, loc, nxt)) {
                    dyn_libera(&ctx);
                    return NSFETCH_E_URL;
                }
                for (q = 0; nxt[q] && q < U_HTTP_MAX_URL; q++)
                    cur[q] = nxt[q];
                cur[q] = 0;
                dyn_libera(&ctx);
                continue;
            }
            if (ctx.abort == 4) {
                dyn_libera(&ctx);
                r->detalle = det ? det : 9;
                return NSFETCH_E_CUERPO;
            }
            dyn_libera(&ctx);
            r->codigo = ctx.codigo;
            if (ctx.abort == 2) return NSFETCH_E_HTTP;
            r->detalle = det ? det : 9;
            return NSFETCH_E_RED;
        }
        dyn_libera(&ctx);
        r->detalle = det;
        if (u.esquema == 0) {
            if (rc == -2 || rc == -1) return NSFETCH_E_URL;
            if (rc == -3 || rc == -4) return NSFETCH_E_DNS;
            return NSFETCH_E_RED;
        }
        return rc;
    }
}

int nsfetch_get_ck_dyn(const char *url, nsfetch_res_t *r, int maxcuerpo,
                       unsigned espera) {
    return nsfetch_get_ck_dyn2(url, r, maxcuerpo, espera, 0, 0);
}
