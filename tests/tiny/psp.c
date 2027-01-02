#include "work.h"
extern u32 stub_top[], stub_end[];
struct info { u16 attr; u8 ver[2]; char name[28]; u32 gp; void *et, *ee, *st, *se; };
__attribute__((section(".modinfo"), used)) const struct info info = {0, {1, 1}, "tiny", 0, 0, 0, stub_top, stub_end};
__asm__(".section .stubs,\"ax\"\n.set noreorder\n"
        ".global sceDisplaySetMode\nsceDisplaySetMode: jr $ra\n nop\n"
        ".global sceDisplaySetFrameBuf\nsceDisplaySetFrameBuf: jr $ra\n nop\n"
        ".global sceDisplayWaitVblankStart\nsceDisplayWaitVblankStart: jr $ra\n nop\n"
        ".section .stubinfo,\"a\"\n.global stub_top\nstub_top: .word 2f\n .2byte 0x11,0x4001\n .byte 5,0\n .2byte 3\n .word 1f\n .word sceDisplaySetMode\n.global stub_end\nstub_end:\n"
        "1: .word 0x0E20F177,0x289D82FE,0x984C27E7\n2: .asciz \"sceDisplay\"\n");
int sceDisplaySetMode(int, int, int);
int sceDisplaySetFrameBuf(void *, int, int, int);
int sceDisplayWaitVblankStart(void);
__attribute__((section(".start"))) int _start(void)
{
    volatile u32 *fb = (volatile u32 *)0x44000000;
    u32 c = rounds() == EXPECT ? 0xFF00FF00 : 0xFF0000FF;
    int i;
    sceDisplaySetMode(0, 480, 272);
    for (i = 0; i < 512 * 272; i++) fb[i] = c;
    sceDisplaySetFrameBuf((void *)0x44000000, 512, 3, 1);
    for (;;) { rounds(); sceDisplayWaitVblankStart(); }
}
