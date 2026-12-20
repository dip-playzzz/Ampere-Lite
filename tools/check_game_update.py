#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
"""Checks a new libminecraftpe.so against the mod's resolution-hook signature and prints a verdict.

  python3 tools/check_game_update.py libminecraftpe.so [another.so ...]

For each file it prints the game version string, how many times the default DynamicResolutionController pattern (src/GameBridgeDefaults.hpp)
matches (must be exactly 1), and whether the function that follows the match still has the structure hkDrc relies on: a u8 load of obj+0x10,
double stores to obj+0x90 and obj+0x00 at the same instruction positions as on the reference builds (26.66 / 26.70 / 26.71).
Static check only: it cannot prove the function is the right one on a new build, and nothing here has been run on a device.
Needs only python3 (no packages). Exit code 0 when every file passes."""
import mmap, os, re, struct, sys

HERE = os.path.dirname(os.path.abspath(__file__))
DEFAULTS = os.path.join(HERE, '..', 'src', 'GameBridgeDefaults.hpp')
EXPECT = {'ldrb [obj+0x10]': (0xFFC00000, 0x39400000, 0x10, [40]),     # ldrb w,[x,#0x10]
          'str d [obj+0x90]': (0xFFC00000, 0xFD000000, 18, [111, 121]),  # str d,[x,#0x90]
          'str d [obj+0x00]': (0xFFC00000, 0xFD000000, 0, [57, 85])}     # str d,[x,#0]

def load_pattern():
    src = open(DEFAULTS).read()
    block = re.findall(r'return \{(.*?)\};', src, re.S)[0]
    toks = ' '.join(re.findall(r'"([^"]*)"', block)).split()
    return toks, re.compile(b''.join(b'.' if t.startswith('?') else re.escape(bytes([int(t, 16)])) for t in toks), re.S)

def check(path, toks, rx):
    print(f'== {path}')
    with open(path, 'rb') as f:
        m = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)
        vers = sorted({v.decode() for v in re.findall(rb'1\.2[0-9]\.[0-9]+\.[0-9]+(?:_RC[0-9]+)?', m)})
        print('   version strings :', ', '.join(vers) or '(none found)')
        hits = [x.start() for x in rx.finditer(m)]
        print(f'   pattern ({len(toks)} bytes): {len(hits)} match(es)', [hex(h) for h in hits[:4]])
        if len(hits) != 1:
            print('   VERDICT: FAIL - the pattern must match exactly once. A new pattern is needed (see the README).'); return False
        w = struct.unpack('<512I', bytes(m[hits[0]:hits[0] + 2048]))
        ok = True
        for name, (mask, val, imm, want) in EXPECT.items():
            got = [i for i, x in enumerate(w) if (x & mask) == val and ((x >> 10) & 0xFFF) == imm]
            good = all(p in got for p in want); ok &= good
            print(f'   {name:18s}: expected word(s) {want} -> found at {got[:4]}  {"OK" if good else "MISSING"}')
        print('   VERDICT:', 'PASS - same structure as the reference builds' if ok else 'CHECK - pattern matches but the following function differs; disassemble before trusting hkDrc')
        return ok

if __name__ == '__main__':
    if len(sys.argv) < 2: sys.exit(__doc__)
    toks, rx = load_pattern()
    results = [check(p, toks, rx) for p in sys.argv[1:]]
    sys.exit(0 if all(results) else 1)
