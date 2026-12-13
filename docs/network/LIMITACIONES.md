# Limitaciones conocidas (F1+F2+F3+F4+F5+F6-B+F6-C+F6-D)

- Red `user` de QEMU es NAT 10.0.2.0/24: sin entrada sin `hostfwd`,
  sin promiscuo externo. DNS lo da slirp (10.0.2.3); el eco ICMP
  externo depende de SLIRP (en estas pruebas responde; no se
  asume). LAN real exigiria puenteo o tap (fuera de F4).
- UDP: carga encolable 1472 B (v2.5), TTL 64 fijo, 6 ligas x cola 4,
  tabla llena desaloja la vacia mas antigua (-6 si todas tienen
  pendientes); sin broadcast dirigido ni fragmentacion.
- DNS: A/IN IPv4 (+PTR v2.5); CNAME hasta 8 saltos; nombres
  cacheables <=127 (mas largos resuelven sin cache); TTL tope
  1 dia, TTL 0 no cachea; negativas NXDOMAIN/NODATA cacheadas
  60 s (v2.5); sin DNSSEC/DoT/DoH/mDNS; respuestas UDP >512
  solo via TCP (maximo operativo 4096); una pregunta por
  consulta; `guion` en borde y `_` se rechazan al armar
  (conservador F4); eco de pregunta exacto (fail-closed).
  Cache por proceso (muere con el); servidor/puerto forman
  parte de la clave. PTR sin cache (v1).
- ICMP solo eco (sin unreachable/time-exceeded ni reenvio; F6+).
  Contadores basales del KAT: `ICMP errores`=1, `UDP recibidos`
  =10 nada mas arrancar.
- TCP: MSS 536 de envio (se ignora el MSS del par), recepcion
  hasta 2048 B por segmento, 4 conexiones sin desalojo, sin
  reensamblado (OOO se descarta y retransmite; decision F6-C,
  no previsto), sin ventana deslizante ni persist-timer emisor
  (el RTO hace de sonda; la app reintenta el -8), sin keepalive,
  sin medio-cierre API, ISN por ticks+pid (no criptografico).
  Stop-and-wait: un segmento sin ACK a la vez. Enviar es
  siempre bloqueante hasta su ACK (sin parametro de espera por
  ABI); aceptar/recibir con espera 0 no bloquean (F6-C).
  Cerrar con datos sin confirmar aborta con RST y -7 (sin FIN
  con hueco). Cuarentena de tupla 6 s best-effort (4 entradas;
  en vez de TIME_WAIT con slot). Residuales: re-Tx con ARP sin
  resolver puede bloquear hasta ~3 s (acotado); sin kill en ABI
  la reentrada IRQ/limpieza es teorica; `funcion.f32` sin
  ejecucion en vivo (pendiente desde v2.2).
- El cargador lee el nucleo en sectores fijos: F5 lo sube a 224
  (llega a 0x2C000, sin pisar el catalogo en 0x30000). Si el
  nucleo crece mas, hay que volver a subirlo (2 lineas:
  `boot32.asm` + `KERN_SECS`) y re-verificar el arranque.
- Sondeo, no IRQ: la recepcion se recoge al pedirla; latencia
  de sondeo, sin perdida (el anillo retiene; el deposito crudo
  guarda lo no consumido por la pila; desde F4 `sc_54` sirve del
  tap tras bombear para no robar tramas a la pila).
- Tx: 1 en vuelo como maximo, descriptores en round-robin
  (TSD0..3); Rx: anillo 16K; MTU 1500; sin reensamblado.
- Sin adaptador todo devuelve error limpio; nada cuelga.
- Lecciones de implementacion: todo PIO >255 exige `volatile`
  (GCC saca lecturas de los bucles); espera por iteraciones en
  syscall (ticks congelados con IF=0); TSD de Tx se rearma por
  descriptor; el resolvedor ARP debe reinspeccionar la cache tras
  cada bombeo (F3 lo corrige) y no colapsar errores a -1; la
  salida de una funcion solo vale si devuelve exito (F4: el test
  reutilizaba el bufer tras `armar` fallido).
- TLS: solo estudio (ver `TLS.md`). IPv4 sin reenvio ni
  fragmentacion (F6+).
