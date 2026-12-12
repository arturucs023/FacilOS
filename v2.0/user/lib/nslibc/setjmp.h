/* nslibc/setjmp.h: setjmp/longjmp propios (asm i386 en nsshim.c)
 * para Duktape. jmp_buf guarda los registros salvados + la
 * direccion de retorno; layout solo usado entre setjmp/longjmp. */
#ifndef F32NS_SETJMP_H
#define F32NS_SETJMP_H

typedef struct F32JMP {
    unsigned long ebx;
    unsigned long esi;
    unsigned long edi;
    unsigned long ebp;
    unsigned long esp;
    unsigned long eip;
} jmp_buf[1];   /* array: decae a puntero al pasarlo (como POSIX) */

int setjmp(jmp_buf b);
void longjmp(jmp_buf b, int v);

#endif
