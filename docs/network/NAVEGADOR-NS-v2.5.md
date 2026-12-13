# NetSurf en FacilOS v2.5: carga en streaming (paginas >=10 MB)

Rama `v2.5` (desde `v2.4.3`). Sin UNIX/BSD/Windows/Linux nuevo: todo
propio + NetSurf/BearSSL ya autorizados.

## Que cambia

- `u_http_trae_stream` (ulib): como `u_http_trae_x` pero el cuerpo se
  entrega por trozos a un callback, sin acumular en buffer. Gancho
  `cab_cb` tras las cabeceras (antes del primer byte) para decidir
  redireccion/error/tipo sin descargar el cuerpo. Abortar un callback
  devuelve err=-9. Plazo por **inactividad** en streaming (120 s sin
  datos), para que una pagina grande en un enlace lento no aborte por
  el total; en buffered el plazo sigue siendo absoluto.
- `nsfetch_get_stream(url, cb, pw, *pcod, *pdet, final, cap)`: GET con
  galletas y redirecciones (max 3) en streaming, http y https. Devuelve
  `NSFETCH_E_HTTP` (no-2xx, codigo en *pcod), `NSFETCH_E_TIPO` si el
  Content-Type no anuncia HTML (hay que usar la ruta buffered) y la URL
  final tras redirecciones. En https, el contexto TLS exterior
  (BearSSL + iobuf) se guarda/restaura alrededor de cada callback para
  poder anidar fetches (CSS/imagenes del layout entre trozos).
- `netsurf.c`: `nv_cargar` intenta primero la ruta streaming y solo cae
  a la buffered si la pagina no parece HTML (texto plano -> se envuelve
  en `<pre>` como siempre) o el Content-Type es ajeno. Detalles:
  - Preambulo de hasta 4 KB antes de crear el parser: sirve para el
    prescan de charset (igual que en buffered) y para olisquear el
    primer byte util (si no es `<`, texto plano -> buffered).
  - La poda del DOM se arma desde el inicio (raiz/`css_pend` al ver
    `<html>`/`<body>`) pero el layout+liberacion entre trozos solo se
    activa al superar 256 KB, mismo umbral que buffered: en paginas
    pequenas el CSS se inicializa al cierre, como siempre.
  - El cierre (`nv_doc_cierre`) es comun a ambas rutas.
  - Si la red falla a mitad de cuerpo se muestra lo ya parseado; si el
    parseo falla, cierre parcial con rc=-3 (como buffered).

## Resultado

- Ya no hay tope de 512 KB de cuerpo para HTML: la red alimenta a
  hubbub por trozos y el DOM se poda, asi que el consumo no crece con
  el documento. Verificado con `/diezmega` del stub (~10,5 MB,
  aserciones `diez-carga/texto/tam` en la bateria `netsurf -p`, 99
  pruebas). `/enorme` (850 KB) tambien va entero, sin truncar.
- Siguen acotados el texto/filas de layout (`NV_MAXTEXTO` 256 KB,
  `NV_MAXFILAS` 4096, subidos en esta fase): en una pagina enorme se
  ve el principio y el resto se libera sin maquetar (no se come la
  memoria ni se cae).
- El POST de formularios sigue por la ruta buffered (tope actual).

## Imagenes reales y paginas de 100 MB (segunda fase v2.5)

Para paginas enormes el cuello ya no es la descarga (streaming sin
tope) sino el DOM y el heap de usuario (~1,9 MB). Cambios:

- **Poda a cualquier profundidad**: el disparador de poda ya no exige
  raiz+1..+3; al cerrar cualquier elemento se marca su padre, y entre
  trozos se maquetan+liberan los hermanos **cerrados** aunque haya un
  hijo abierto en la pila (antes se esperaba a que no lo hubiera, y
  en envolturas profundas el DOM crecia sin ton ni son). Asi un
  documento de 100 MB no crece en memoria por mucho tiempo (salvo la
  cadena abierta del parser, inevitable). El tiempo de descarga/
  parseo manda: en QEMU cargado son ~25 s/MB; el plazo es por
  inactividad, asi que una descarga lenta que progresa no aborta.
- **Descarga de imagenes dinamica** (`nsfetch_get_ck_dyn`): antes el
  cuerpo iba al buffer fijo de 512 KB y las fotos reales (>512 KB)
  quedaban truncadas. Ahora se acumula en un buffer `u_malloc` con
  preasignacion por Content-Length (sin cadena de realloc) hasta
  2 MB codificados, con galletas y redirecciones. El llamador lo
  libera tras decodificar. Hay variante con arena
  (`nsfetch_get_ck_dyn2`), hoy sin usar (una arena permanente de
  768 KB dejaba sin aire al heap general; probado y descartado).
- **JPEG con salida reducida en el decodificador**: factor potencia
  de dos (promedio por bloques desde el tile de la MCU) hasta
  <=640 px de ancho y <=400k px de salida, con entrada de hasta
  4M px. Una foto de 1600x1067 se decodifica a 400x267 ocupando
  ~320 KB, no 5 MB. Verificado en `t_fb` (`idec-jpg-reduce/tope`).
- **Topes y presupuesto**: pixeles de entrada 1M (BMP/GIF), PNG 200k
  (su crudo+dst ocupan el doble; el inflate en streaming es fase
  futura), ranuras de imagen 16 (antes 8) y presupuesto por pagina
  45 s (antes 20 s). Lo que no cabe cae a `alt` con gracia.
- **Heap liberado por la fuente TTF**: `TT_sub` (640 KB fijos) ahora
  crece exacto bajo demanda al rasterizar (los glifos normales usan
  ~16-64 KB) y el pool de glifos baja de 384 KB a 128 KB (la cache se
  recicla igual). Se recuperan ~800 KB permanentes del heap.
- Sin soporte aun: JPEG progresivo (SOF2), PNG entrelazado, WebP y
  SVG (muestran `alt`). Verificado en `t_fb` (`idec-png-grande/tope`)
  y `idec-jpg-reduce/tope`; la ruta `/img-real` del stub sirve para
  prueba manual en el navegador (en proceso fresco las fotos
  decodifican y se muestran).

**Churn TCP (mitigado)**: tras descargas grandes en ráfaga, el primer
SYN de la conexión siguiente puede expirar en el driver (TOK lento
bajo carga en QEMU) y tumbar la carga entera en cadena. Mitigación:
`http_trae_x_cb` reintenta la apertura en una ventana de 25 s, como
ya hacía HTTPS (este con 1 reintento). Regresión dedicada: `t_churn` (120 fetches pequeños + 12
descargas de foto de ~570 KB + recuperación, en el FULL). La causa
raíz en el driver RTL8139 (TOK tardío que deja `tx_ocupado` obsoleto)
queda como trabajo de kernel aparte si se quiere eliminar el
transitorio en vez de absorberlo. Nota (dic-2026): las pruebas del
proyecto se hacen en VirtualBox con virtio-net, así que el harness
(`qrun.py`) usa virtio-net-pci por defecto (`QRUN_NIC=rtl8139` para
el comportamiento anterior); el FULL sobre virtio es verde y
`t_churn` baja de minutos a segundos (12 s frente a 233 s).

## JS con Duktape (fase 1, v2.5)

Motor Duktape 2.7 (amalgama vendorizada en thirdparty, MIT) enlazado
solo en netsurf, con configuración freestanding propia en su
`duk_custom.h` (sin rama Win32: detección desactivada en la config
stock vendorizada) y tiempo/matemáticas/`strtod`/`sscanf`/
`setjmp` propios en `nsshim.c` (x87 en asm). El estado x87 se salva
por proceso en el cambio de contexto (`FNSAVE`/`FRSTOR` de 108 B en
`proc.c`): el núcleo es entero y no toca la FPU, así que un script
largo ya no se corrompe si otro proceso usa x87 a mitad.

Los `<script>` son **parser-inserted**: se ejecutan al cerrar
`</script>` dentro del callback de tokens, con el DOM parcial
construido hasta ahí (la búsqueda de ids posteriores devuelve
`null`). `document.write` se parsea como fragmento en ese mismo
punto de inserción (padre actual de la pila) antes de que el parser
siga, y los scripts dentro del fragmento escrito se ejecutan a su
vez (profundidad acotada). El contexto JS es único por documento y
vive durante el parseo; al cerrar llegan los eventos. DOM mínimo:
`getElementById`, `createElement`, `getElementsByTagName`,
`textContent`, `innerHTML` (parseo de fragmento real sobre el nodo;
los scripts ahí insertados no se ejecutan), `appendChild`,
`set/getAttribute`, `body/head/documentElement` (getters perezosos),
`console.*` (a serie), `alert`, `navigator.userAgent`,
`location.href`. Límite de pasos por script vía el gancho de
timeout (30M). Verificado en la batería (`js-*`, `js3-*`:
`0.1+0.2` da `0.30000000000000004`, write en sitio y script anidado
ejecutado).

Eventos básicos: `window`/`document`/elemento con
`addEventListener`/`removeEventListener`, constructor `Event`
mínimo (`type`, `target`, `currentTarget`, `bubbles`,
`cancelBubble`, `defaultPrevented`, `preventDefault()`,
`stopPropagation()`), `dispatchEvent` con burbuja
nodo→…→documento→window, `element.click()`, `DOMContentLoaded` al
cerrar el parseo y `load` + `window.onload` tras el CSS. El
contexto se destruye al acabar la carga: un clic de ratón GUI
posterior no puede disparar handlers (requeriría mantener
documento+heap vivos entre navegaciones; fuera de alcance).
Verificado con `ev-*` en la batería.

Imágenes: el PNG ahora infla por filas en streaming (ventana LZ de
32 KB + callback que desfiltra y convierte fila a fila, adler32
incremental) sin búfer crudo `fil*alto`. El JPEG progresivo (SOF2)
se decodifica con barridos múltiples (DC inicial/refinado
interleaved, AC espectral y refinamiento sucesivo con EOBRUN);
los coeficientes cuantizados se almacenan por componente (tope
~1,5 MB) y con reducción de salida solo se guarda la baja
frecuencia (primeros K en zigzag + mapa de no-cero). KATs
`idec-jpgprog-*` en `t_fb`.

El inflate DEFLATE compartido tenía tres bugs viejos corregidos al
verificarlo contra zlib/PIL en el host (streams fijo, dinámico y
almacenado bit-idénticos): (1) el EOB en los últimos bits del
stream no se decodificaba (`imh_dec` exigía 8 bits de peek; ahora
completa con ceros a 8 y valida contra los bits reales, en LSB
sin desplazar); (2) los bloques almacenados leían LEN desde un
byte adelantado por la precarga del lector de bits (se realinea
al byte del header); (3) la constante de chunk `tRNS` tenía un
typo (`0x74424E53`) y la transparencia de paleta nunca se aplicaba.

Layout deslizante para documentos enormes: cuando filas (4096) o
texto (256 KB) se llenan durante la poda en streaming, se
descartan las filas del medio conservando una cabecera fijada
(primeros 64 KB de texto) y una cola reciente; el alto descartado
queda como hueco en `NV_fy` (el scroll conserva la altura total y
`diez-ventana-altura` lo verifica). Enlaces, campos e imágenes se
compactan/desplazan; las filas soltadas ya no son alcanzables por
scroll (a cambio, el final del documento sí se ve y se maqueta).

La cola alta del catálogo creció a 10 MB con Duktape (ventana en
`pag.c` + `build32.py`); `cd.c` (`CD_ALTO_MAX`) y el cargador
(`lee_origen` en `exec.c`, que antes enmascaraba lecturas cortas)
van alineados: con el tope viejo de 8 MB, `t_font` (último del
catálogo) se cargaba truncado y fallaba en silencio.

## Pendiente (orden)

1. Causa raíz TOK en el driver RTL8139 (ver sección de churn TCP:
   los reintentos de usuario mitigan, el driver sigue perdiendo
   ACKs tras ráfagas).
2. Stream también para ficheros locales grandes (hoy tope
   NV_MAXTEXTO en la ruta buffered local).
