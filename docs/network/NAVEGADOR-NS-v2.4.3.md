# Navegador NetSurf en FacilOS (v2.4.3)

Estado de la rama `v2.4.3`. El navegador es **uno solo**: `netsurf`
(motor NetSurf: hubbub/libdom/libcss; el resto del SO es propio).
Sin JavaScript. Todo lo de red/cifrado es la pila propia de FacilOS
(TCP/IP del nucleo + BearSSL para TLS 1.2).

## Lo que hace

- **Barra de direcciones con buscador**: si el texto no parece URL
  (sin `:` `/` `.`), se consulta el motor por defecto
  (`https://old-search.marginalia.nu/search?query=`). Enter va;
  `<` `>` historial (16), `R` recargar, `X` detener/limpiar,
  `H` inicio, `Retroceso` atras.
- **Bienvenida** sin red con casilla de busqueda (acepta URL o
  consulta). Al volver a inicio la casilla se limpia y toma el foco.
- **Enlaces**: clic o `Tab` + `Enter`. Relativas, raiz, `../`,
  absolutas `http/https` y `<base href>`.
- **Redirecciones sin JS**: 301/302/303/307/308 (max 3, nsfetch),
  `<meta http-equiv="refresh" content="N;url=...">` (N <= 5 s) y el
  reto anti-bot de Marginalia (pagina "Wait For A Moment" con enlace
  `...&sst=...`): se sigue solo, esperando 1 s como pide la pagina.
- **Formularios** GET/POST (urlencoded), campos texto/clave/hidden,
  textarea, select, radios, checkboxes, reset y botones.
- **Galletas**: tarro por host, se envian en pagina/imagen/CSS/POST y
  se guardan de cada respuesta (incluidas redirecciones).
- **CSS**: etiqueta, clase, id, inline `style=`, hojas externas
  (`<link rel=stylesheet>`, max 6 x 24K dentro de 96K totales),
  color/fondo, negrita (mascara dilatada, sin sombra de doble pasada),
  cursiva, subrayado, alineacion, listas, `pre`, tablas como bloques,
  flex/grid en fila (reparto medido) y `column-gap`.\
  `display:none` oculta el subarbol entero (sin texto ni enlaces).\
  **Tamanos de fuente reales** (`font-size` en px/pt/%, filas con
  altura variable) y `margin-bottom` (max 32 px por bloque): los
  titulares ya no ocupan lo mismo que el parrafo.
- **Imagenes**: BMP/GIF (libnsbmp/nsgif) y PNG/JPEG baseline con
  decodificador propio entero; max 8 por pagina y **presupuesto de
  20 s por pagina** con 12 s por imagen y un reintento si la conexion
  falla (si un CDN tarda, el texto ya esta puesto y se omite el resto). Fuentes: `src`, `data-src`,
  `data-lazy-src` o primer candidato de `srcset`. **JPEG progresivo
  (SOF2) no soportado**: esas fotos salen como texto alt.
- **HTTPS**: BearSSL TLS 1.2 con SNI y 42 raices reales + CA de test.
- **Errores en castellano** con codigo (`ERR DNS`, `ERR 404`,
  `ERR red`, `ERR tam`, ...) y estado de red (`200 21995B 30ms`).

## Limites conocidos

- Sin JavaScript: paginas que solo pintan con JS se ven vacias o con
  su aviso; los retos tipo Cloudflare no se resuelven.
- TLS 1.2 (no 1.3); algun sitio moderno puede exigir 1.3.
- Cuerpo HTTP <= 512K; **si la pagina es mayor se trunca y se muestra
  lo que cabe** (antes: `ERR tam` sin nada); texto extraido <= 192K
  y <= 3072 filas (se trunca, no se rompe); <= 128 enlaces y <= 8
  imagenes por pagina.
- **Poda del DOM** en documentos >256K: se parsea por trozos y, entre
  trozos, cada subárbol cerrado hasta profundidad raíz+3 se maqueta
  desde su padre y se descolga+libera (con su `libcss_node_data`,
  cuyos huecos se reutilizan), para que el DOM no acumule el
  documento entero aunque haya envolturas `<div>` profundas. El CSS
  se fija al empezar el body (`<style>`/`<link>` tardios ya no
  aplican en ese modo).
- Sin descargas (un enlace a PDF/ZIP se intenta como HTML).
- `@media` se evalua con 640x460 fijos; charset se detecta por el
  parser (UTF-8 en la practica).
- Sin pestañas ni marcadores.

## Fallos reales cazados en esta fase

- **Enlaces relativos en HTTPS**: el resolvedor forzaba `http://host:443`
  y el servidor respondia 400. Ahora conserva esquema/puerto
  (`url-rel-https`, `url-raiz-https`, `url-puerto-https`).
- **`u_realloc` del heap de usuario**: crecia "en sitio" fusionando con
  `b->sig` **sin comprobar contigüidad fisica** (la lista es LIFO), y
  solapaba memoria ajena; hubbub/libdom corrompian atributos y el
  navegador peta en paginas reales grandes. Corregido con comprobacion
  de adyacencia; regresion `realloc-no-invade` en `mem32`.
- **Wikipedia no cargaba (`ERR red`)**: su respuesta trae una cabecera
  `Content-Security-Policy` de ~4,5K y ~9K de bloque total, por encima
  de los topes del parser HTTP (linea 4096, seccion 8192), que abortaba
  todo. Ahora la seccion admite 16K, las lineas gigantescas y el exceso
  de cabeceras se **saltan** en vez de fallar (las de framing son
  cortas). Ademas el plazo TLS por defecto sube a 30 s (con el bug de
  unidades corregido, 6 s no llegaba en QEMU y 20 s era justo para
  paginas de ~150K), hay reintento de conexion TCP y la lectura de
  configuracion de red se reintenta (en maquina real fallaba en
  transitorio y salia `ERR red 902` al entrar en un resultado pese a
  tener red; ahora si DNS/conexion van, se sigue). El error muestra
  el codigo de detalle (`ERR red 54`). Segunda oleada (`ERR red 8` en
  maquina real): el parser ya no aborta si llegan bytes tras el fin
  de la respuesta segun el troceado de la red, y la entropia TLS
  inyectada sube a 128 B (ECDHE la dejaba en `BR_ERR_NO_RANDOM`).
- **Tildes dobles («Ãº») en Wikipedia**: el prescan de charset de
  hubbub solo mira 512 bytes y el `<meta charset>` de Wikipedia queda
  detras de un `<html class=...>` larguisimo; caia a Windows-1252.
  `nv_detecta_enc` escanea 4K (pagina ya en memoria) y fuerza
  UTF-8/Windows-1252 segun el meta (regresion `acentos-utf8`).
  Ademas el texto se truncaba: se usaba `dom_string_length`
  (caracteres) como si fueran bytes; ahora `dom_string_byte_length`.
- **Fuga de `libcss_node_data`** por pagina (heap de 1.8 MB agotado en
  2-3 paginas): se libera con `CSS_NODE_DELETED` al terminar el layout.
- **Reto anti-bot de Marginalia**: se sigue el enlace `sst=` tras 1 s.
- **Texto «borroso» en pantalla**: todo el texto en negrita (titulares
  y resultados clave de las busquedas) se pintaba dos veces, la segunda
  desplazada 1 px a la derecha, lo que dejaba una sombra en cada letra.
  Ahora `ttf_texto_fuerte` dilata la mascara del glifo (union con su
  vecino izquierdo) en una sola pasada y la letra queda limpia.
  Ademas, sin hinting el antialias a 2x se veia borroso o a bloques
  segun la curva: el rasterizador ahora supermuestrea **4x con alfa
  lineal** (cobertura a 1/16 de pixel), que deja el borde fino y
  limpio sin halo gris ni escalones. La negrita por dilatacion solo
  se aplica a >=20 px (a 16 px duplicaba los contornos finos). Y el
  relleno por scanline espejaba los segmentos ascendentes (toda
  diagonal salia en bowtie: "/" como bandera, "v"/"7" rotas): la
  interpolacion ahora parte del extremo inferior (`glifo-barra-diag`).
- **Paginas «planas» (todo a 16 px)**: el motor ignoraba `font-size` y
  `margin-bottom`, y solo cargaba 2 hojas CSS de 6K. Ahora lee el
  tamano calculado (px/pt/pc/in/cm/mm y relativos de libcss), mide
  filas con altura variable y carga hasta 6 hojas de 24K (96K total),
  con 3 s de espera por hoja para no colgar el layout.

## Pruebas

- `netsurf -p` (bateria sin ventana, sirve `http_stub.py`): **96
  pruebas, 0 fallos** en QEMU. Incluye carga, titulo, entidades, CSS
  (tag/clase/inline/externa), galletas, enlaces (abs/raiz/rel/padre/
  https), historial, formularios GET/POST y fase 2, flex/grid, cajas,
  imagenes BMP/GIF, hoja UA, `meta-refresh`, `reto-sst`, `base-href`,
  resolucion de URLs https relativas/absolutas/puerto, `display:none`
  y tildes UTF-8 tras meta >512 B, y pagina de ~700K truncada con
  poda del DOM (`enorme-*`).
- `mem32`: 16 pruebas 0 fallos, incluida la regresion de `realloc`.
- GUI: busqueda real en Marginalia (reto `sst` seguido solo) con
  resultados y clic en enlace; Wikipedia ES carga (cabeceras CSP
  gigantescas toleradas) con las tildes correctas.
- FULL (2026-12-11): todo en verde (t1_lib 258, tutf8 26, mem32 16,
  t_cpp 18, t_fb 306, t_tls 8, t_f32 60, t_ns 24, t_fetch 10,
  t_font 27, netsurf 96; 0 fallos). `t_red` excluido siempre.

## Ficheros

- `v2.0/user/apps/netsurf.c`: layout, eventos, navegacion, formularios,
  imagenes, busqueda, meta refresh/sst/base, autotests.
- `v2.0/user/lib/nsfetch.c/.h`: fetch HTTP/HTTPS con galletas y
  redirecciones.
- `v2.0/user/lib/ulib.c`: HTTP/1.0 incremental (chunked, por cierre),
  DNS, TCP, resolucion de URLs, decodificadores PNG/JPEG.
- `v2.0/thirdparty/netsurf/`: hubbub/libdom/libcss/libparserutils/
  libwapcaplet/libnsbmp/libnsgif/libnslog/libnspsl/libnsutils.
- `v2.0/user/lib/nsca.h`: 42 raices; `nsta.h`: CA de test.
- `v2.0/tools/http_stub.py`: rutas de prueba (incluye `/refresco`,
  `/reto`, `/pagina?sst=...`).
