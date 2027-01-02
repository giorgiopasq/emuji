#include "work.h"
#define GP0 (*(volatile u32 *)0x1F801810)
#define GP1 (*(volatile u32 *)0x1F801814)
__attribute__((section(".start"))) void _start(void)
{
    GP1 = 0x00000000; GP1 = 0x08000001; GP1 = 0x06C60260; GP1 = 0x07040010; GP1 = 0x05000000; GP1 = 0x03000000;
    GP0 = rounds() == EXPECT ? 0x0200FF00 : 0x020000FF;
    GP0 = 0; GP0 = (240 << 16) | 320;
    for (;;) rounds();
}
