#!/usr/bin/env python3
"""Offline version of what the chunk pre-generator does at run time: find the MainChunkSource vtable in a libminecraftpe.so.

usage: python3 -I tools/find_chunksource_vtable.py libminecraftpe.so

1. scans the library for the slot-4 signature from src/GameBridgeDefaults.hpp (must match exactly once),
2. finds the one R_AARCH64_RELATIVE relocation that points at it -> that is vtable slot 4, so the vtable starts 4 slots earlier,
3. prints destructor / shutdown / getRandomChunk / getOrLoadChunk (slots 0 / 2 / 5 / 9),
4. checks that slot 9 contains the three instructions the run-time check looks for,
5. looks for the uniform sub-chunk storage vtable (slot 4 = `ldr x0,[x0,#8]; ret`, slot 6 = `mov w0,#1; ret`) within +-0x4000.
If all five pass, chunk pre-generation will find its hooks in that build. Struct offsets are calibrated at run time, not here.
"""
import re, struct, sys, mmap, os

here = os.path.dirname(os.path.abspath(__file__))
hdr = open(os.path.join(here, '..', 'src', 'GameBridgeDefaults.hpp')).read()
m = re.search(r'chunkSourceSlot4Signatures\(\) \{\s*return \{(.*?)\};', hdr, re.S)
pat = ''.join(re.findall(r'"([^"]*)"', m.group(1))).split()
rx = re.compile(b''.join((b'.' if t in ('?', '??') else re.escape(bytes([int(t, 16)]))) for t in pat), re.S)

f = open(sys.argv[1], 'rb'); mm = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)
hits = [x.start() for x in rx.finditer(mm)]
print('signature matches:', [hex(h) for h in hits])
if len(hits) != 1: sys.exit('FAIL: need exactly one match')
fn = hits[0]  # file offset; equals vaddr for the first LOAD segment on these builds (checked below)

phoff = struct.unpack_from('<Q', mm, 32)[0]; phentsz, phnum = struct.unpack_from('<HH', mm, 54)
loads, dyn = [], None
for i in range(phnum):
    p = struct.unpack_from('<IIQQQQQQ', mm, phoff + i * phentsz)
    if p[0] == 1: loads.append((p[3], p[2], p[5]))   # vaddr, offset, filesz
    if p[0] == 2: dyn = (p[2], p[5])
def off2va(o):
    for va, of, sz in loads:
        if of <= o < of + sz: return va + (o - of)
fnva = off2va(fn)
d = {}
for o in range(dyn[0], dyn[0] + dyn[1], 16):
    t, v = struct.unpack_from('<qQ', mm, o)
    if t == 0: break
    d.setdefault(t, []).append(v)
def va2off(v):
    for va, of, sz in loads:
        if va <= v < va + sz: return of + (v - va)
rel = {}
ra, rs = d[7][0], d[8][0]
for o in range(va2off(ra), va2off(ra) + rs, 24):
    off, info, add = struct.unpack_from('<QQq', mm, o)
    if info & 0xffffffff == 1027: rel[off] = add
slots = [o for o, a in rel.items() if a == fnva]
print('vtable slots pointing at it:', [hex(s) for s in slots])
if len(slots) != 1: sys.exit('FAIL: need exactly one vtable slot')
vt = slots[0] - 32
print('vtable', hex(vt), ' dtor %#x shutdown %#x getExisting %#x getRandom %#x getOrLoad %#x' % tuple(rel[vt + 8 * i] for i in (0, 2, 4, 5, 9)))
W = lambda va: struct.unpack_from('<I', mm, va2off(va))[0]
s9 = rel[vt + 72]
ok9 = all(w in [W(s9 + 4 * i) for i in range(0x100)] for w in (0xf9401129, 0xf9402109, 0x71002d1f))
print('slot 9 looks like getOrLoadChunk:', ok9)
uni = []
for a in range(vt - 0x4000, vt + 0x4000, 8):
    f4, f6 = rel.get(a + 32), rel.get(a + 48)
    if not f4 or not f6: continue
    try:
        if W(f4) == 0xf9400400 and W(f4 + 4) == 0xd65f03c0 and W(f6) == 0x52800020 and W(f6 + 4) == 0xd65f03c0: uni.append(a)
    except Exception: pass
print('uniform storage vtable candidates:', [hex(u) for u in uni])
sys.exit(0 if ok9 and len(uni) == 1 else 'FAIL')
