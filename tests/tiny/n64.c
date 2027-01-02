#include "work.h"
/* Runs where the console's first code does: moves itself to memory. */
__asm__(".section .start,\"ax\"\n.set noreorder\n.global _start\n_start:\n"
        " lui $t0,0xA400\n ori $t0,$t0,0x40\n lui $t1,0xA000\n ori $t1,$t1,0x400\n addiu $t2,$zero,0x3F0\n"
        "1: lw $t3,0($t0)\n addiu $t0,$t0,4\n sw $t3,0($t1)\n addiu $t2,$t2,-1\n bnez $t2,1b\n addiu $t1,$t1,4\n"
        " lui $sp,0x8010\n lui $t0,%hi(main)\n addiu $t0,$t0,%lo(main)\n mfc0 $t1,$12\n lui $t2,0x2000\n or $t1,$t1,$t2\n mtc0 $t1,$12\n nop\n nop\n jr $t0\n nop\n");
#define VI ((volatile u32 *)0xA4400000)
int main(void)
{
    volatile u16 *fb = (volatile u16 *)0xA0200000;
    int i; u16 c = rounds() == EXPECT ? 0x07C1 : 0xF801;
    for (i = 0; i < 320 * 240; i++) fb[i] = c;
    VI[1] = 0x00200000; VI[2] = 320; VI[3] = 2; VI[5] = 0x03E52239; VI[6] = 525; VI[7] = 0xC15; VI[8] = 0x0C150C15;
    VI[9] = 0x006C02EC; VI[10] = 0x002501FF; VI[11] = 0x000E0204; VI[12] = 0x200; VI[13] = 0x400; VI[0] = 0x3202;
    for (;;) rounds();
}
