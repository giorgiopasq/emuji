#include "work.h"
/* No picture: a wrong answer stops it (svcBreak), a right one goes on. */
__attribute__((section(".start"), naked)) void _start(void) { __asm__("b go"); }
__attribute__((used)) void go(void)
{
    for (;;) {
        if (rounds() != EXPECT) { register u32 r0 __asm__("r0") = 0; __asm__ volatile("svc 0x3C" : : "r"(r0)); }
        { register u32 r0 __asm__("r0") = 1000000, r1 __asm__("r1") = 0; __asm__ volatile("svc 0x0A" : : "r"(r0), "r"(r1)); }
    }
}
