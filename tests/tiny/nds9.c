#include "work.h"
__asm__(".section .start,\"ax\"\n.arm\n.global _start\n_start: ldr sp, =0x023F0000\n bl main\n");
int main(void)
{
    volatile u16 *v = (volatile u16 *)0x06800000;
    int i; u16 c;
    *(volatile u16 *)0x04000304 = 0x8003;   /* both screens, 2D on */
    *(volatile u32 *)0x04000000 = 0x00020000; /* straight from bank A */
    *(volatile u8 *)0x04000240 = 0x80;
    c = rounds() == EXPECT ? 0x83E0 : 0x801F;
    for (i = 0; i < 256 * 192; i++) v[i] = c;
    for (;;) rounds();
}
