#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# make_tiny.py <folder>: one tiny program of ours for each console, built from
# the sources beside this (clang, lld), nothing of anybody else's in them. The
# screen turns green if the emulator ran it right, red if not.
#   make_tiny.py --check <console> <picture.ppm>   looks at the screen
import os, struct, subprocess, sys, tempfile

here = os.path.dirname(os.path.abspath(__file__))


def check(console, picture):
    data = open(picture, 'rb').read()
    magic, w, h, _, px = data.split(maxsplit=4)
    w, h = int(w), int(h)
    i = ((h // 4 if console == 'nds' else h // 2) * w + w // 2) * 3  # (the DS: the upper screen's)
    r, g, b = px[i], px[i + 1], px[i + 2]
    print(f'{console}: {w}x{h}, in the middle {r},{g},{b}')
    return g > 90 and g > 2 * r and g > 1.5 * b


if sys.argv[1] == '--check':
    sys.exit(0 if check(sys.argv[2], sys.argv[3]) else 1)

out = sys.argv[1]
os.makedirs(out, exist_ok=True)
tmp = tempfile.mkdtemp()


def run(*a):
    subprocess.run(a, check=True)


def answer(*defs):
    src = os.path.join(tmp, 'host.c')
    open(src, 'w').write('#include "work.h"\n#include <stdio.h>\nint main(void){printf("0x%08Xu",rounds());}\n')
    run('clang', '-O1', '-ffp-contract=off', *defs, '-I', here, src, '-o', src + '.x')
    return subprocess.check_output([src + '.x']).decode()


PLAIN, FRACTIONS = answer(), answer('-DWITH_FLOAT')


def build(source, target, base, *flags, fractions=False, raw=True):
    """The program as it lies in memory from `base`, and its first address."""
    elf = os.path.join(tmp, source + '.elf')
    script = elf + '.ld'
    open(script, 'w').write('ENTRY(_start)\nPHDRS { all PT_LOAD FLAGS(7); }\nSECTIONS { . = %#x; .all : { *(.start) *(.text*) *(.stubs) *(.rodata*) *(.modinfo) *(.stubinfo) *(.data*) *(.sdata*) *(.sbss*) *(.bss*) *(COMMON) . = ALIGN(16); LONG(0) } :all\n/DISCARD/ : { *(.reginfo) *(.MIPS*) *(.pdr) *(.comment) *(.ARM*) *(.eh_frame*) *(.gnu*) } }\n' % base)
    f = ['-DWITH_FLOAT'] if fractions else []
    run('clang', '-target', target, '-O2', '-ffreestanding', '-nostdlib', '-fno-pic', '-fno-builtin', '-ffp-contract=off', '-fno-vectorize', '-fno-slp-vectorize',
        '-DEXPECT=' + (FRACTIONS if fractions else PLAIN), *f, *flags, '-I', here, '-c', os.path.join(here, source), '-o', elf + '.o')
    run('ld.lld', '-T', script, '-o', elf, elf + '.o')
    if raw:
        run('llvm-objcopy', '-O', 'binary', elf, elf + '.bin')
        data = open(elf + '.bin', 'rb').read()
        return data + bytes(-len(data) % 4)
    return elf


def save(name, data):
    open(os.path.join(out, name), 'wb').write(data)


mips = ['-mno-abicalls', '-G0', '-fno-pic']
# PlayStation
code = build('psx.c', 'mipsel-none-elf', 0x80010000, '-march=mips1', '-msoft-float', *mips)
code += bytes(-len(code) % 2048)
h = bytearray(2048)
h[0:8] = b'PS-X EXE'
struct.pack_into('<II', h, 0x10, 0x80010000, 0)
struct.pack_into('<II', h, 0x18, 0x80010000, len(code))
struct.pack_into('<II', h, 0x30, 0x801FFF00, 0)
exe = bytes(h) + code


def both(n, size):
    return n.to_bytes(size, 'little') + n.to_bytes(size, 'big')


def record(name, at, size, flags=0):
    b = bytes([0]) + both(at, 4) + both(size, 4) + bytes(7) + bytes([flags, 0, 0]) + both(1, 2) + bytes([len(name)]) + name
    b += bytes(len(b) + 1 & 1)
    return bytes([len(b) + 1]) + b


cnf = b'BOOT = cdrom:\\TINY.EXE;1\r\nTCB = 4\r\nEVENT = 10\r\nSTACK = 801FFF00\r\n'
root = record(b'\0', 22, 2048, 2) + record(b'\1', 22, 2048, 2) + record(b'SYSTEM.CNF;1', 23, len(cnf)) + record(b'TINY.EXE;1', 24, len(exe))
pvd = bytearray(2048)
pvd[0:7] = b'\1CD001\1'
pvd[8:40], pvd[40:72] = b'PLAYSTATION'.ljust(32), b'TINY'.ljust(32)
sectors = 24 + len(exe) // 2048 + 150
pvd[80:88], pvd[120:124], pvd[124:128], pvd[128:132] = both(sectors, 4), both(1, 2), both(1, 2), both(2048, 2)
pvd[132:140], pvd[140:144], pvd[148:152] = both(10, 4), (18).to_bytes(4, 'little'), (20).to_bytes(4, 'big')
pvd[156:190], pvd[881] = record(b'\0', 22, 2048, 2), 1
table = bytes([1, 0]) + (22).to_bytes(4, 'little') + bytes([1, 0, 0, 0])
image = {16: bytes(pvd), 17: b'\xffCD001\1', 18: table, 20: bytes([1, 0]) + (22).to_bytes(4, 'big') + bytes([0, 1, 0, 0]), 22: root, 23: cnf}
for i in range(0, len(exe), 2048):
    image[24 + i // 2048] = exe[i:i + 2048]
disc = b''
for s in range(sectors):
    m, sec, f = (s + 150) // 4500, (s + 150) // 75 % 60, (s + 150) % 75
    disc += b'\0' + b'\xff' * 10 + b'\0' + bytes(int(str(n), 16) for n in (m, sec, f)) + b'\2' + b'\0\0\x08\0' * 2 + image.get(s, b'').ljust(2048, b'\0') + bytes(280)
save('tiny-psx.bin', disc)
save('tiny-psx.cue', b'FILE "tiny-psx.bin" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n')
# Nintendo DS
nine = build('nds9.c', 'armv5te-none-eabi', 0x02000000, '-mfloat-abi=soft')
seven = struct.pack('<I', 0xEAFFFFFE) * 4
h = bytearray(0x8000) # (below that is the part real cartridges encrypt)
h[0:12] = b'TINY\0\0\0\0\0\0\0\0'
h[0x0C:0x10] = b'####'
struct.pack_into('<IIII', h, 0x20, 0x8000, 0x02000000, 0x02000000, len(nine))
at7 = (0x8000 + len(nine) + 0x1FF) & ~0x1FF
struct.pack_into('<IIII', h, 0x30, at7, 0x02380000, 0x02380000, len(seven))
struct.pack_into('<II', h, 0x80, at7 + len(seven), 0x4000)
save('tiny-nds.nds', (bytes(h) + nine).ljust(at7, b'\0') + seven + bytes(0x200))
# Nintendo 64
code = build('n64.c', 'mips-none-elf', 0x80000400, '-march=mips2', fractions=True, *mips)
assert len(code) <= 0xFC0, len(code)
h = struct.pack('>IIII', 0x80371240, 0x0F, 0x80000400, 0) + bytes(16) + b'TINY'.ljust(20) + bytes(12)
save('tiny-n64.z64', (h + code).ljust(0x100000, b'\0'))
# PSP: the place of its description in the file goes where the loader looks.
elf = build('psp.c', 'mipsel-none-elf', 0x08804000, '-march=mips2', '-msingle-float', fractions=True, raw=False, *mips)
d = bytearray(open(elf, 'rb').read())
syms = subprocess.check_output(['llvm-nm', elf]).decode()
info = int(next(l for l in syms.splitlines() if l.endswith(' info')).split()[0], 16)
ph = struct.unpack_from('<I', d, 28)[0]
off, vaddr = struct.unpack_from('<II', d, ph + 4)
struct.pack_into('<I', d, ph + 12, info - vaddr + off)
save('tiny-psp.elf', bytes(d))
# GameCube
code = build('gc.c', 'powerpc-none-eabi', 0x80003100, '-mcpu=750', fractions=True)
code += bytes(-len(code) % 32)
h = bytearray(0x100)
struct.pack_into('>I', h, 0, 0x100)
struct.pack_into('>I', h, 0x48, 0x80003100)
struct.pack_into('>I', h, 0x90, len(code))
struct.pack_into('>I', h, 0xE0, 0x80003100)
save('tiny-gc.dol', bytes(h) + code)
# Nintendo 3DS
code = build('n3ds.c', 'armv6k-none-eabi', 0x00100000, '-mfloat-abi=soft')
code += bytes(-len(code) % 4096)
save('tiny-3ds.3dsx', struct.pack('<4sHHIIIIII', b'3DSX', 0x20, 8, 0, 0, len(code), 0, 0, 0) + bytes(24) + code)
# Game Boy Advance: in its memory the program's table can't be written: it runs from the work RAM.
code = build('gba.c', 'armv4t-none-eabi', 0x02000000, '-mfloat-abi=soft')
go = struct.pack('<12I', 0xE28F0020, 0xE3A01402, 0xE59F2014, 0xE4903004, 0xE4813004, 0xE2522004, 0xCAFFFFFB, 0xE3A0F402, 0, len(code), 0, 0)
save('tiny-gba.gba', bytes(struct.pack('<I', 0xEA00002E)).ljust(0xC0, b'\0') + (go[:40] + code).ljust(0x80000, b'\0')) # (a small one would be taken for one sent by cable)
# NES, Super Nintendo, Game Boy: their screen's one colour, by hand.
nes = bytes([0x78, 0xD8, 0xA2, 0xFF, 0x9A, 0x2C, 2, 0x20, 0x2C, 2, 0x20, 0x10, 0xFB, 0x2C, 2, 0x20, 0x10, 0xFB,
             0xA9, 0x3F, 0x8D, 6, 0x20, 0xA9, 0, 0x8D, 6, 0x20, 0xA9, 0x2A, 0x8D, 7, 0x20, 0xA9, 0x3F, 0x8D, 6, 0x20, 0xA9, 0, 0x8D, 6, 0x20, 0xA9, 0, 0x8D, 1, 0x20, 0x4C, 0x30, 0xC0])
save('tiny-nes.nes', b'NES\x1a' + bytes([1, 1]) + bytes(10) + nes.ljust(0x3FFA, b'\xEA') + struct.pack('<HHH', 0xC030, 0xC000, 0xC030) + bytes(0x2000))
snes = bytes([0x78, 0x18, 0xFB, 0xE2, 0x30, 0xA9, 0x8F, 0x8D, 0, 0x21, 0xA9, 0, 0x8D, 0x21, 0x21, 0xA9, 0xE0, 0x8D, 0x22, 0x21, 0xA9, 3, 0x8D, 0x22, 0x21, 0xA9, 0, 0x8D, 0x2C, 0x21, 0xA9, 0x0F, 0x8D, 0, 0x21, 0x80, 0xFE])
r = bytearray(0x8000)
r[0:len(snes)] = snes
r[0x7FC0:0x7FD5] = b'TINY'.ljust(21)
r[0x7FD5:0x7FE0] = bytes([0x20, 0, 5, 0, 1, 0, 0, 0xFF, 0xFF, 0, 0])
struct.pack_into('<H', r, 0x7FFC, 0x8000)
save('tiny-snes.sfc', bytes(r))
print('\n'.join(sorted(os.listdir(out))))
