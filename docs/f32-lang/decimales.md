# F32 Lang v0.3 — Decimales de coma fija (x1000)

Los números con parte fraccionaria son un tipo propio `decimal`,
representado internamente escalado ×1000 (entero con signo de
32 bits: rango ≈ ±2.147.483,647; sin decimales implícitos de
flotante: `0.1 + 0.2 == 0.3` es verdadero, exacto).

## Literales

- `DIGITOS '.' DIGITOS` → decimal. Se guardan 3 decimales; el
  cuarto dígito redondea (mitad hacia arriba en magnitud):
  `3.14159` vale `3.142`. Más dígitos se consumen sin efecto.
- Sin dígito tras el punto (`1.`) no es decimal: el punto sigue
  siendo el operador de acceso a campo/módulo.
- Desborde al escalar → error `F32-031` (como los enteros).

## Aritmética y promoción

- `entero` y `decimal` se promueven entre sí: si un operando es
  decimal, el resultado es decimal (el entero se escala ×1000).
  Desborde = wrap unsigned definido, igual que `entero` v0.1.
- `+ - * / %` decimales; `*` y `/` a precisión de 3 decimales
  (truncados en magnitud). División/resto por cero → `F32-050`.
- El resto decimal es el del escalado: `7.5 % 2` vale `1.5`.
- Asignar un `entero` a una variable `decimal` convierte
  automáticamente; al revés es error `F32-043` (sin conversión
  implícita que pierda parte fraccionaria, como en v0.1).
- `-x` sobre decimal niega conservando el tipo. Una condición
  `si`/`mientras` sigue exigiendo booleano (`F32-053`).

## Comparaciones e igualdad

- `== != < <= > >=` entre enteros y decimales comparan por valor
  numérico con promoción (`2 == 2.0` es verdadero).
- Mezclar decimal con cadena es `F32-043`. La igualdad profunda
  de arreglos/registros compara elemento a elemento por tipo
  exacto (un `2` dentro de un arreglo no iguala a un `2.0`).

## Entrada/salida

- `escribir` imprime el decimal sin ceros finales: `3.0` → `3`,
  `0.250` → `0.25`, `-0.5` → `-0.5`.
- `leer x` con `x` decimal parsea un decimal estricto (signo,
  dígitos, punto opcional); entrada inválida → `F32-054`.
  `leer` sobre variable de cadena sigue leendo texto.
- `numero("2.5")` devuelve decimal si el texto trae punto con
  dígito; sin punto devuelve entero, como antes.
- Los literales decimales pueden ir en arreglos y registros.

## Errores

Sin códigos nuevos: desborde al escalar `F32-031`, tipos
mezclados `F32-043`, división por cero `F32-050`, lectura
inválida `F32-054`.

Verificado con la batería `dec-*` de `t_f32`.
