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
- Siguen acotados el texto/filas de layout (`NV_MAXTEXTO` 192 KB,
  `NV_MAXFILAS` 3072): en una pagina enorme se ve el principio y el
  resto se libera sin maquetar (no se come la memoria ni se cae).
- El POST de formularios sigue por la ruta buffered (tope actual).

## Pendiente (orden)

1. JS (fase propia: libm/`strtod`/`struct tm` en nslibc, Duktape
   freestanding, bindings minimos; antes hizo falta DOM, ya esta).
2. Ventana de layout deslizante si se quieren ver las 10 MB enteras
   haciendo scroll (hoy filas/texto acotados al principio).
3. Stream tambien para ficheros locales grandes (hoy tope NV_MAXTEXTO).
