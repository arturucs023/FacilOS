/* nslibc/time.h: reloj minimo freestanding para BearSSL/Duktape en
 * F32 OS. time() sobre u_reloj (RTC del nucleo); struct tm y
 * conversiones en UTC en nsshim.c. Sin UNIX/BSD/Linux.
 * time_t de 64 bits como el CRT de MinGW (solo la firma; la
 * implementacion es nsshim.c). */
#ifndef F32NS_TIME_H
#define F32NS_TIME_H

#ifndef _TIME_T_DEFINED
typedef long long time_t;
#define _TIME_T_DEFINED
#endif

typedef struct tm {
    int tm_sec;
    int tm_min;
    int tm_hour;
    int tm_mday;
    int tm_mon;
    int tm_year;
    int tm_wday;
    int tm_yday;
    int tm_isdst;
} tm_t;

time_t time(time_t *t);
struct tm *gmtime(const time_t *t);
struct tm *localtime(const time_t *t);
time_t mktime(struct tm *t);
double difftime(time_t a, time_t b);

#endif
