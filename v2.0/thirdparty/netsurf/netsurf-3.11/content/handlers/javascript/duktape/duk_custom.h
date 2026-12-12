/*
 * F32 (FacilOS): configuracion freestanding propia para Duktape.
 * Reemplaza al duk_custom.h de NetSurf (que tiraba de utils/config.h
 * y de netsurf/inttypes.h, ajenos a esta arboreda). Este fichero lo
 * incluye el duk_config.h stock en su seccion de fixups, antes de
 * los includes condicionales: aqui solo se anula/define lo que la
 * plataforma FacilOS32 no tiene (sin windows.h: el build pasa
 * -U_WIN32 etc. para que la deteccion stock no tome la rama Win32).
 */

#ifndef F32_DUK_CUSTOM_H
#define F32_DUK_CUSTOM_H

/* Sin parseo de fechas por strptime/getdate: no hay tz del sistema
 * (gmtime/localtime los damos en nsshim en UTC). */
#undef DUK_USE_DATE_PRS_STRPTIME
#undef DUK_USE_DATE_PRS_GETDATE
#undef DUK_USE_DATE_PARSE_STRING

/* Enteros rapidos de 32 bits (sin FPU para la via rapida). */
#define DUK_USE_FASTINT
#define DUK_USE_REGEXP_CANON_WORKAROUND

/* Gancho de timeout propio (duk_js.c): devuelve 0 = seguir. */
extern duk_bool_t dukky_check_timeout(void *udata);
#define DUK_USE_INTERRUPT_COUNTER
#define DUK_USE_EXEC_TIMEOUT_CHECK dukky_check_timeout

/* Sin E/S por fichero del sistema: el glue no la usa. */
#undef DUK_USE_FILE_IO

#endif  /* F32_DUK_CUSTOM_H */
