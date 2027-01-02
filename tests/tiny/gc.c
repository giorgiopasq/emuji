#include "work.h"
__asm__(".section .start,\"ax\"\n.global _start\n_start: lis 1,0x8040\n mfmsr 3\n ori 3,3,0x2000\n mtmsr 3\n isync\n b main\n");
int main(void)
{
    static const u16 vi[] = {0x0F06,0x0001,0x4769,0x01AD,0x02EA,0x5140,0x0003,0x0018,0x0002,0x0019,0x410C,0x410C,0x40ED,0x40ED};
    static const u16 filter[] = {0x1AE7,0x71F0,0x0DB4,0xA574,0x00C1,0x188E,0xC4C0,0xCBE2,0xFCEC,0xDECF,0x1313,0x0F08,0x0008,0x0C0F};
    volatile u16 *r = (volatile u16 *)0xCC002000;
    volatile u32 *fb = (volatile u32 *)0xC0500000;
    u32 c = rounds() == EXPECT ? 0x91369122 : 0x515A51F0; /* green, red: Y U Y V */
    int i;
    for (i = 0; i < 320 * 480; i++) fb[i] = c;
    r[1] = 2; r[1] = 0;
    for (i = 0; i < 14; i++) if (i != 1) r[i] = vi[i];
    *(volatile u32 *)0xCC00201C = 0x10000000 | (0x00500000 >> 5);
    *(volatile u32 *)0xCC002024 = 0x10000000 | ((0x00500000 + 1280) >> 5);
    *(volatile u32 *)0xCC002030 = 0x110701AE;
    *(volatile u32 *)0xCC002034 = 0x10010001;
    r[0x48 / 2] = 0x2850; r[0x4A / 2] = 0x0100;
    for (i = 0; i < 14; i++) r[0x4C / 2 + i] = filter[i];
    r[0x6C / 2] = 0; r[0x70 / 2] = 0x0280;
    r[1] = vi[1];
    for (;;) rounds();
}
