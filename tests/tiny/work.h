/* SPDX-License-Identifier: GPL-3.0-or-later */
/* What every tiny program does: a few thousand rounds of sums, branches,
 * tables in memory and fractions. The answer is known: another one means
 * that the emulator ran it wrong. */
typedef unsigned int u32;
typedef unsigned short u16;
typedef unsigned char u8;

#ifdef __BIG_ENDIAN__ /* the same byte on every processor */
#define SWAP 3
#elif defined(__MIPSEB__)
#define SWAP 3
#else
#define SWAP 0
#endif

static u32 tab[256];

static u32 rounds(void)
{
    u32 x = 0x12345678u, h = 0, i, j;
    for (i = 0; i < 256; i++) {
        u32 c = i;
        for (j = 0; j < 8; j++)
            c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        tab[i] = c;
    }
    for (i = 0; i < 4000; i++) {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        h = tab[(h ^ x) & 255] ^ (h >> 8);
        h += (u32)((int)x >> 7) * 2654435761u;
        if ((int)h < 0)
            h = (h << 3) | (h >> 29);
        ((volatile u8 *)tab)[((h >> 4) & 1023) ^ SWAP] ^= (u8)x;
        if (x % 7u == 3u)
            h -= x / 11u;
    }
#ifdef WITH_FLOAT
    {
        volatile float f = 1.0f;
        for (i = 1; i < 500; i++) {
            f = f * 1.25f + (float)(int)i * 0.5f;
            if (f > 1000.0f)
                f = f / 8.0f - 3.0f;
        }
        h ^= (u32)(int)(f * 16.0f);
    }
#endif
    return h;
}
