#!/usr/bin/env python3
"""A CUDA core dump written by hand, in the format of CUDA's cudacoredump.h, to
read with the real cuda-gdb on a machine with no NVIDIA GPU.

mkcore.py vadd.cubin OUT [fault]: vadd.cu's kernel launched as 3 blocks of 64
threads (n = 168) on 2 SMs of an A100, the first warp of each block and the
last at line 10; with "fault", lane 5 of the first warp has made an illegal
access there. Its registers are numbers that say whose they are, but for R3
(i) and R6 (s), which the kernel keeps its variables in at line 10.
"""
import struct, sys
cubin, out, fault = sys.argv[1], sys.argv[2], len(sys.argv) > 3
REGS = 16  # (of each lane)


def reg(r, i):
    if r == 3: return i
    if r == 6: return struct.unpack('<I', struct.pack('<f', i * 0.5 + 100 + i if i < 168 else 0))[0]
    return 0x1000 * r + i


CODE = 0x7fff25a00000
img = bytearray(open(cubin, 'rb').read())
shoff, = struct.unpack_from('<Q', img, 0x28); shnum, shstr = struct.unpack_from('<HH', img, 0x3c)
def sh(i): return list(struct.unpack_from('<IIQQQQIIQQ', img, shoff + 64 * i))
def cstr(b, o): return bytes(b[o:b.index(0, o)]).decode()
names = [cstr(img, sh(shstr)[4] + sh(i)[0]) for i in range(shnum)]
text = next(i for i, n in enumerate(names) if n.startswith('.text.'))
func = names[text][6:]
struct.pack_into('<Q', img, shoff + 64 * text + 16, CODE)
symtab = names.index('.symtab'); st = sh(symtab)
def symval(i): return struct.unpack_from('<Q', img, st[4] + 24 * i + 8)[0]
for i in range(st[5] // 24):
    o = st[4] + 24 * i
    if struct.unpack_from('<H', img, o + 6)[0] == text: struct.pack_into('<Q', img, o + 8, symval(i) + CODE)
for i, n in enumerate(names):
    s = sh(i)
    if s[1] not in (4, 9) or not n.startswith('.rel'): continue
    tgt = sh(s[7])
    step = 24 if s[1] == 4 else 16
    for o in range(s[4], s[4] + s[5], step):
        off, info = struct.unpack_from('<QQ', img, o); at = tgt[4] + off
        add = struct.unpack_from('<q', img, o + 16)[0] if s[1] == 4 else struct.unpack_from('<Q', img, at)[0]
        struct.pack_into('<Q', img, at, symval(info >> 32) + add)
rel = bytes(img); plain = open(cubin, 'rb').read()

strs = bytearray(b'\0')
def S(x):
    o = len(strs); strs.extend(x.encode() + b'\0'); return o
secs = [dict(name='', type=0, data=b'', link=0, info=0, ent=0, addr=0)]
def add(name, typ, data, link=0, info=0, ent=0, addr=0):
    secs.append(dict(name=name, type=(0x80000000 + typ) if typ else 3, data=data, link=link, info=info, ent=ent, addr=addr)); return len(secs) - 1
GRID, CTX, MOD = 1, 0x55d5c0, 0x55e700
dev = add('.cudbg.devtbl', 9, struct.pack('<QQQ' + 'I' * 16, S('NVIDIA A100-SXM4-40GB'), S('GA100GL-A'), S('sm_80'), 0, 1, 0, 2, 4, 32, 255, 8, 8, 0, 16, 0, 64, 8, 16, 0), ent=88)
ctx = add('.cudbg.ctxtbl.dev0', 10, struct.pack('<QQQQII', CTX, 0x7fffd0000000, 0x7fffe0000000, 0, 0, 4242), dev, 0, 40)
mod = add('.cudbg.modtbl.dev0.ctx0', 16, struct.pack('<QQ', MOD, MOD), ctx, 0, 16)
add('.cudbg.relfimg.dev0.ctx0', 7, rel, mod, 0)
add('.cudbg.elfimg.dev0.ctx0', 6, plain, mod, 0)
A, B, N = 0x7fffb0000000, 0x7fffb0001000, 168
grid = add('.cudbg.gridtbl.dev0', 12, struct.pack('<QQQQQQQ' + 'I' * 20, GRID, CTX, 0x1234, CODE, MOD, 0, 0x160, 2, 0, 2, 32, 3, 1, 1, 64, 1, 1, 0, 4242, 1, 1, 1, 0, 0, 0, 0, 0), dev, 0, 136)
param = struct.pack('<QQi', A, B, N)
add('.cudbg.param.dev0.grid0', 18, param, grid, 0)
add('.cudbg.global.0', 2, b''.join(struct.pack('<f', i * 0.5) for i in range(N)), addr=A)
add('.cudbg.global.1', 2, b''.join(struct.pack('<f', 100.0 + i) for i in range(N)), addr=B)
def smrow(i, exc, pc): return struct.pack('<IIIIQIIIIQ', i, 0, exc, 1 if exc else 0, pc, 0, 0, 0, 0, 0)
L9, L10, L12 = 0x3d0, 0x5f0, 0x700
AT = L10 + 0x40
smt = add('.cudbg.smtbl.dev0', 11, smrow(0, 14 if fault else 0, CODE + AT) + smrow(1, 0, 0), dev, 0, 48)
for smi, blocks in ((0, (0, 1)), (1, (2,))):
    cta = add('.cudbg.ctatbl.dev0.sm%d' % smi, 13, b''.join(struct.pack('<Q' + 'I' * 12, GRID, b, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 0) for b in blocks), smt, smi, 56)
    for ci, b in enumerate(blocks):
        add('.cudbg.shared.dev0.sm%d.cta%d' % (smi, ci), 4, b''.join(struct.pack('<i', b * 64 + t) for t in range(64)), cta, ci)
        rows = b''
        for w in (0, 1):
            tail = b == 2 and w == 1            # n = 168: 8 of its lanes are in the if, the others wait at its end
            act = 0xff if tail else 0xffffffff
            here = w == 0 or tail
            rows += struct.pack('<Q' + 'I' * 6 + 'I' * 4 + 'I' * 4 + 'IIQ', CODE + AT, ci * 2 + w, 0xffffffff, act, 0 if fault else int(here), int(fault and b == 0 and w == 0), 0, REGS, 0, 256, 0, 0, act, 0, 0, 0, 0, 0)
        wt = add('.cudbg.wptbl.dev0.sm%d.cta%d' % (smi, ci), 14, rows, cta, ci, 80)
        for w in (0, 1):
            tail = b == 2 and w == 1
            nm = 'dev0.sm%d.cta%d.wp%d' % (smi, ci, w)
            pcs = [(L12 if tail and l >= 8 else AT if (w == 0 or tail) else L9) for l in range(32)]
            ln = add('.cudbg.lntbl.' + nm, 15, b''.join(struct.pack('<QQ' + 'I' * 12, CODE + p, p, l, w * 32 + l, 0, 0, 14 if fault and b == 0 and w == 0 and l == 5 else 0, 0, 0, 0, 0, 0, 0, 0) for l, p in enumerate(pcs)), wt, w, 64)
            add('.cudbg.uregs.' + nm, 19, bytes(64 * 4), wt, w, 4)
            add('.cudbg.upred.' + nm, 20, bytes(8 * 4), wt, w, 4)
            for l in range(32):
                i = b * 64 + w * 32 + l
                k = nm + '.ln%d' % l
                add('.cudbg.regs.' + k, 5, struct.pack('<%dI' % REGS, *(reg(r, i) for r in range(REGS))), ln, l, 4)
                add('.cudbg.pred.' + k, 17, struct.pack('<8I', *([0] * 7 + [1])), ln, l, 4)
                add('.cudbg.local.' + k, 3, bytes(256), ln, l, addr=0)
add('.strtab', 0, bytes(strs))
shs = bytearray(b'\0')
off = []
for s in secs:
    off.append(0 if not s['name'] else len(shs))
    if s['name']: shs.extend(s['name'].encode() + b'\0')
off.append(len(shs)); shs.extend(b'.shstrtab\0')
secs.append(dict(name='.shstrtab', type=3, data=bytes(shs), link=0, info=0, ent=0, addr=0))
body, heads, at = b'', b'', 64
for s, o in zip(secs, off):
    pad = -at % 8; body += b'\0' * pad; at += pad
    heads += struct.pack('<IIQQQQIIQQ', o, s['type'], 0, s['addr'], at if s['type'] else 0, len(s['data']), s['link'], s['info'], 8 if s['type'] else 0, s['ent'])
    body += s['data']; at += len(s['data'])
pad = -at % 8; body += b'\0' * pad; at += pad
eh = b'\x7fELF\x02\x01\x01\x33\x07' + bytes(7) + struct.pack('<HHIQQQIHHHHHH', 4, 190, 1, 0, 0, at, 0, 64, 0, 0, 64, len(secs), len(secs) - 1)
open(out, 'wb').write(eh + body + heads)
