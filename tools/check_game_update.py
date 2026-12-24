#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
"""Checks a new libminecraftpe.so against the mod's resolution-hook signature and prints a verdict.

  python3 tools/check_game_update.py [--catalog CATALOG] libminecraftpe.so [another.so ...]

For each file it prints the game version string, how many times the default DynamicResolutionController pattern (src/GameBridgeDefaults.hpp)
matches (must be exactly 1), and whether the function that follows the match still has the structure hkDrc relies on: a u8 load of obj+0x10,
double stores to obj+0x90 and obj+0x00 at the same instruction positions as on the reference builds (26.66 / 26.70 / 26.71).

--catalog (optional): a function catalog of the SAME build, as a .zip or an extracted folder containing README_INDEX.md and
09_eh_frame_complete_map/. It adds three checks: the catalog's GNU build id equals the file's (an addressed-for-another-build catalog is
refused), the match is a real function START in the catalog's unwind map, and its size (plus its name when the catalog has one).
Static check only: it cannot prove the function is the right one on a new build, and nothing here has been run on a device.
Needs only python3 (no packages). Exit code 0 when every file passes."""
import argparse, bisect, io, mmap, os, re, struct, sys, zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
DEFAULTS = os.path.join(HERE, '..', 'src', 'GameBridgeDefaults.hpp')
EXPECT = {'ldrb [obj+0x10]': (0xFFC00000, 0x39400000, 0x10, [40]),     # ldrb w,[x,#0x10]
          'str d [obj+0x90]': (0xFFC00000, 0xFD000000, 18, [111, 121]),  # str d,[x,#0x90]
          'str d [obj+0x00]': (0xFFC00000, 0xFD000000, 0, [57, 85])}     # str d,[x,#0]
MAP_NAME = '09_eh_frame_complete_map/all_821484_eh_frame_functions.tsv'

def load_pattern():
    src = open(DEFAULTS).read()
    block = re.findall(r'return \{(.*?)\};', src, re.S)[0]
    toks = ' '.join(re.findall(r'"([^"]*)"', block)).split()
    return toks, re.compile(b''.join(b'.' if t.startswith('?') else re.escape(bytes([int(t, 16)])) for t in toks), re.S)

def elf_build_id(m):
    """GNU build id (hex), read the way readelf does: through the PT_NOTE program headers. Falls back to a scan of the first MiB for
    inputs that are not complete ELF files; '' if there is none."""
    try:
        if m[:4] == b'\x7fELF' and m[4] == 2:
            phoff, = struct.unpack_from('<Q', m, 0x20); phentsize, phnum = struct.unpack_from('<HH', m, 0x36)
            for i in range(phnum):
                p_type, _f, p_off, _va, _pa, p_filesz, _ms, _al = struct.unpack_from('<IIQQQQQQ', m, phoff + i * phentsize)
                if p_type != 4: continue                               # PT_NOTE
                pos, end = p_off, min(p_off + p_filesz, len(m))        # a truncated or corrupt file must not crash the tool
                while pos + 12 <= end:
                    namesz, descsz, ntype = struct.unpack_from('<III', m, pos); name = bytes(m[pos + 12:pos + 12 + namesz])
                    desc = pos + 12 + ((namesz + 3) & ~3)
                    if ntype == 3 and name.rstrip(b'\x00') == b'GNU' and desc + descsz <= len(m): return bytes(m[desc:desc + descsz]).hex()
                    pos = desc + ((descsz + 3) & ~3)
    except struct.error:
        pass
    i = m.find(b'\x04\x00\x00\x00\x14\x00\x00\x00\x03\x00\x00\x00GNU\x00', 0, 1 << 20)
    return bytes(m[i + 16:i + 36]).hex() if i >= 0 else ''

class Catalog:
    """Reads README_INDEX.md and the unwind map from a catalog zip or folder (the map is parsed once, on first use)."""
    def __init__(self, path):
        self.path = path; self._starts = None
        if os.path.isdir(path): self._open = lambda n: open(os.path.join(path, n), 'rb')
        else:
            self._zip = zipfile.ZipFile(path); self._open = lambda n: io.BytesIO(self._zip.read(n))
    def build_id(self):
        text = self._open('README_INDEX.md').read().decode('utf-8', 'replace')
        m = re.search(r'GNU Build ID[^`]*`([0-9a-fA-F]{40})`', text)
        return m.group(1).lower() if m else ''
    def function_at(self, rva):
        """(start, size, label) of the function containing rva, or None."""
        if self._starts is None:
            self._starts, self._info = [], {}
            f = io.TextIOWrapper(self._open(MAP_NAME), encoding='utf-8'); next(f)
            for line in f:
                p = line.rstrip('\n').split('\t')
                if len(p) >= 5:
                    a = int(p[0], 16); self._starts.append(a); self._info[a] = (int(p[1], 16), p[4])
            self._starts.sort()
        i = bisect.bisect_right(self._starts, rva) - 1
        if i < 0: return None
        s = self._starts[i]; size, label = self._info[s]
        return (s, size, label) if rva < s + max(size, 1) else None

def check(path, toks, rx, catalog=None):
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
        if catalog is not None:
            bid, cbid = elf_build_id(m), catalog.build_id()
            same = bool(bid) and bid == cbid; ok &= same
            print(f'   catalog build id : {cbid or "(not found)"} vs file {bid or "(none)"}  {"OK" if same else "MISMATCH - this catalog describes a different build, its addresses mean nothing here"}')
            if same:
                fn = catalog.function_at(hits[0])
                if fn is None: ok = False; print('   catalog function : no function covers this address  MISSING')
                else:
                    start, size, label = fn; exact = start == hits[0]; ok &= exact
                    print(f'   catalog function : starts at 0x{start:x}, size 0x{size:x}, {"named " + label if not label.startswith("sub_") else "unnamed"}  ' +
                          ('OK (the match is a function start)' if exact else f'CHECK (the match is 0x{hits[0] - start:x} bytes INSIDE this function)'))
        print('   VERDICT:', 'PASS - same structure as the reference builds' if ok else 'CHECK - pattern matches but something differs; disassemble before trusting hkDrc')
        return ok

if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0]); ap.add_argument('files', nargs='+'); ap.add_argument('--catalog')
    a = ap.parse_args()
    toks, rx = load_pattern(); cat = Catalog(a.catalog) if a.catalog else None
    results = [check(p, toks, rx, cat) for p in a.files]
    sys.exit(0 if all(results) else 1)
