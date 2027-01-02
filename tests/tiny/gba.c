#include "work.h"
__asm__(".section .start,\"ax\"\n.arm\n.global _start\n_start: b 1f\n.space 188\n1: ldr sp, =0x03007F00\n bl main\n");
int main(void)
{
    volatile u16 *v = (volatile u16 *)0x06000000;
    int i;
    *(volatile u16 *)0x04000000 = 0x0403;
    { u16 c = rounds() == EXPECT ? 0x03E0 : 0x001F; for (i = 0; i < 240 * 160; i++) v[i] = c; }
    for (;;) ;
}
