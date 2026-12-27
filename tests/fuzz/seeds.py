#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""seeds.py <folder>: small valid files, made here, for the fuzz targets to start from."""
import io, os, struct, sys, zipfile, zlib

out = sys.argv[1]
S = 2048
def le32(v): return struct.pack('<I', v)
def both(v): return struct.pack('<I', v) + struct.pack('>I', v)
def record(name, lba, size):
    n = name.encode()
    r = bytes([33 + len(n) + (len(n) + 1) % 2, 0]) + both(lba) + both(size) + bytes(7) + bytes([0, 0, 0]) + struct.pack('<H', 1) + struct.pack('>H', 1)
    r = r[:32] + bytes([len(n)]) + n
    return bytes([33 + len(n)]) + r[1:]
def iso(files):
    root = b''; data = b''; lba = 20
    for name, body in files:
        root += record(name, lba, len(body)); data += body.ljust(S, b'\0'); lba += 1
    pvd = bytearray(S); pvd[0:6] = b'\x01CD001'; pvd[8:19] = b'PLAYSTATION'
    pvd[156:156 + 34] = record('\0', 19, S)[:34]
    return bytes(16 * S) + bytes(pvd) + bytes(2 * S) + root.ljust(S, b'\0') + data
def raw(img):
    sync = bytes.fromhex('00FFFFFFFFFFFFFFFFFFFF00')
    return b''.join(sync + b'\0\0\0\x02' + bytes(8) + img[i:i + S] + bytes(2352 - 24 - S) for i in range(0, len(img), S))
def cso(img):
    blocks = [zlib.compress(img[i:i + S], 9)[2:-4] for i in range(0, len(img), S)]
    at = 24 + 4 * (len(blocks) + 1); idx = b''
    for b in blocks: idx += le32(at); at += len(b)
    return b'CISO' + le32(24) + struct.pack('<Q', len(img)) + le32(S) + bytes([1, 0, 0, 0]) + idx + le32(at) + b''.join(blocks)
def sfo(values):
    keys = b''; data = b''; idx = b''
    for k, v in values.items():
        v = v.encode() + b'\0'
        idx += struct.pack('<HHIII', len(keys), 0x204, len(v), len(v), len(data)); keys += k.encode() + b'\0'; data += v
    at = 20 + len(idx)
    return b'\0PSF' + le32(0x101) + le32(at) + le32(at + len(keys)) + le32(len(values)) + idx + keys + data
def pbp(s): return b'\0PBP' + le32(0x10000) + le32(40) + le32(40 + len(s)) * 7 + s
def zipped(files):
    b = io.BytesIO()
    with zipfile.ZipFile(b, 'w') as z:
        for n, d, m in files: z.writestr(zipfile.ZipInfo(n), d, m)
    return b.getvalue()
def put(target, name, data):
    d = os.path.join(out, target); os.makedirs(d, exist_ok=True)
    open(os.path.join(d, name), 'wb').write(data)

exts = ['iso', 'bin', 'cso', 'chd', 'pbp', 'gcm', 'rvz', 'wbfs', 'gcz', 'ciso', '3ds', 'pkg', 'sfo', 'zso']
def disc(ext, name, data): put('disc', name, bytes([exts.index(ext)]) + data)
ps1 = iso([('SYSTEM.CNF;1', b'BOOT = cdrom:\\SLES_040.34;1\r\n')])
ps2 = iso([('SYSTEM.CNF;1', b'BOOT2 = cdrom0:\\SLES_523.07;1\r\n')])
psp = iso([('PSP_GAME', b''), ('UMD_DATA.BIN;1', b'ULES-00151|0123|0001|G')])
ps3 = iso([('PS3_DISC.SFB;1', b'.SFB'.ljust(0x220, b'\0') + b'BLES-00783'.ljust(16, b'\0'))])
disc('iso', 'ps2', ps2); disc('iso', 'psp', psp); disc('iso', 'ps3', ps3); disc('bin', 'ps1', raw(ps1)); disc('cso', 'psp-cso', cso(psp))
s = sfo({'CATEGORY': 'ME', 'DISC_ID': 'SLES04034', 'TITLE': 'Game', 'TITLE_ID': 'BLES00783'})
disc('sfo', 'sfo', s); disc('pbp', 'pbp', pbp(s))
gc = b'GALE01' + bytes(0x16) + bytes.fromhex('C2339F3D') + bytes(0x60)
wii = b'RMCP01' + bytes(0x12) + bytes.fromhex('5D1C9EA3') + bytes(0x64)
disc('gcm', 'gc', gc); disc('iso', 'wii', wii); disc('wbfs', 'wbfs', b'WBFS'.ljust(0x200, b'\0') + wii)
disc('rvz', 'rvz', (b'RVZ\x01'.ljust(0x48, b'\0') + struct.pack('>I', 1)).ljust(0x58, b'\0') + gc)
disc('ciso', 'ciso', b'CISO'.ljust(0x8000, b'\0') + gc); disc('gcz', 'gcz', le32(0xB10BC001) + le32(1))
ncch = bytearray(0x200); ncch[0x100:0x104] = b'NCCH'; ncch[0x150:0x15A] = b'CTR-P-BZLP'; ncch[0x18F] = 4
ncsd = bytearray(0x200); ncsd[0x100:0x104] = b'NCSD'; ncsd[0x120:0x124] = le32(1)
disc('3ds', '3ds', bytes(ncsd) + bytes(ncch)); disc('pkg', 'pkg', b'\x7FPKG\0\0\0\x02')
disc('chd', 'chd', b'MComprHD' + struct.pack('>II', 124, 5) + b'cdzl' + bytes(12) + struct.pack('>QQQII', 2448 * 8, 124, 124, 2448 * 8, 2448) + bytes(60))
cue = b'FILE "Game.bin" BINARY\r\n  TRACK 01 MODE2/2352\r\n    INDEX 01 00:00:00\r\nFILE "Game (Track 2).bin" BINARY\r\n  TRACK 02 AUDIO\r\n    INDEX 00 00:00:00\r\n    INDEX 01 00:02:00\r\n'
put('cue', 'cue', b'\0' + cue); put('cue', 'escape', b'\0FILE "../emuji-fuzz-outside.bin" BINARY\nFILE /etc/hostname BINARY\nFILE "GAME.BIN" BINARY\n')
put('cue', 'm3u', b'\x01#EXTM3U\nGame.bin|Disc 1\n../emuji-fuzz-outside.bin\n/etc/hostname\nGame.m3u\n'); put('cue', 'ccd', b'\x02[CloneCD]\nVersion=3\n')
z = zipped([('core.so', b'\x7fELF' + bytes(200), zipfile.ZIP_DEFLATED), ('sub/a.txt', b'hello', zipfile.ZIP_STORED)])
bad = zipped([('../out.txt', b'no', zipfile.ZIP_STORED), ('/abs.txt', b'no', zipfile.ZIP_STORED), ('a/../../b.txt', b'no', zipfile.ZIP_STORED)])
link = zipfile.ZipInfo('link'); link.create_system = 3; link.external_attr = (0o120777 << 16)
b = io.BytesIO()
with zipfile.ZipFile(b, 'w') as f: f.writestr(link, '/etc/passwd'); f.writestr('link/x', 'no')
for name, data in (('good', z), ('escape', bad), ('link', b.getvalue())):
    put('zip', name, data); put('archive', name, b'\0' + data)
put('titles', 'dat', b'game (\n\tname "Legend of Zelda, The - A Link (Europe) (En,Fr,De)"\n\trom ( name "x.gba" size 1 crc 1234ABCD serial "AZLP" )\n)\n')
put('titles', 'names', 'Final Fantasy VI\nFinal Fantasy 6\nFinal Fantasy IX\nPokémon - Version Émeraude\nMega Man 10\nMega Man 2'.encode())
put('titles', 'series', b'Pokemon Ultra Sun\nCTR - Crash Team Racing\nCrash Bandicoot 2\nCrash Bandicoot\nCrash Bash\ncrash bandicoot')

def state(raw, note):
    n = note.encode()
    return b'EMUJIZ1\0' + struct.pack('<Q', len(raw)) + zlib.compress(raw, 1) + n + le32(len(n)) + b'EMUJINT1'
put('state', 'resume', state(b'state' * 40, '{"core":"core 1","disc":1,"manifest":{"version":1,"core":"core 1","files":[{"path":"a.cue","size":1,"mtime":1}]},"picture":""}'))
put('state', 'quick', state(bytes(5000), '{"core":"core 1","picture":"ab"}'))
put('state', 'older', b'EMUJIZ1\0' + struct.pack('<Q', 5) + zlib.compress(b'state', 1))
