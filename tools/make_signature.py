#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
"""Builds a version-tolerant byte signature for an AArch64 function and tests how often it matches.

  python3 tools/make_signature.py LIB RVA [--len 64 | --auto] [--also LIB2 LIB3 ...]

RVA is the function's start address (hex), e.g. from a function catalog. The generator reads the function's first bytes and wildcards the
instructions whose encoding changes between builds although the code does not: branch and call targets (B / BL / B.cond / CBZ / CBNZ / TBZ /
TBNZ), page addresses (ADRP / ADR), the low bits of an address built with ADRP (the following ADD and LDR / STR immediates) and literal loads.
Everything else, including struct-field offsets, is kept exact on purpose: those carry meaning.
--auto grows the pattern until it matches exactly once in LIB. --also reports the match count in other builds, the quickest way to see whether a
pattern survives a game update. Static analysis only: a unique match shows the bytes are unique, not that the function is the right one."""
import argparse, mmap, re, struct, sys

def mask_words(words):
    """words: list of 32-bit instruction words. Returns one list of 4 booleans (byte 0..3, True = wildcard) per word."""
    out, adrp = [], {}                                    # adrp: register -> instructions left in which its page offset may be applied
    for w in words:
        wild = [False] * 4
        adrp = {r: n - 1 for r, n in adrp.items() if n > 1}
        if (w & 0x7C000000) == 0x14000000:                # B / BL
            wild = [True] * 4
        elif (w & 0x1F000000) == 0x10000000:              # ADRP / ADR
            wild = [True] * 4; adrp[w & 31] = 3
        elif (w & 0x7F800000) == 0x11000000 and ((w >> 5) & 31) in adrp:   # ADD xN, xM, #imm12 completing an ADRP address
            wild = [False, True, True, False]
        elif (w & 0x3B000000) == 0x39000000 and ((w >> 5) & 31) in adrp:   # LDR / STR [xM, #imm12] completing an ADRP address
            wild = [False, True, True, False]
        elif (w & 0x3B000000) == 0x18000000:              # LDR (literal)
            wild = [True, True, True, False]
        elif (w & 0x7E000000) in (0x34000000, 0x36000000):  # CBZ / CBNZ / TBZ / TBNZ
            wild = [True, True, True, False]
        elif (w & 0xFF000010) == 0x54000000:              # B.cond
            wild = [True, True, True, False]
        out.append(wild)
    return out

def pattern_tokens(data):
    words = struct.unpack('<%dI' % (len(data) // 4), data[:len(data) // 4 * 4])
    toks = []
    for w, wild in zip(words, mask_words(words)):
        for i in range(4): toks.append('??' if wild[i] else '%02X' % ((w >> (8 * i)) & 0xFF))
    return toks

def compile_pattern(tokens):
    return re.compile(b''.join(b'.' if t == '??' else re.escape(bytes([int(t, 16)])) for t in tokens), re.S)

def rva_to_offset(m, rva):
    """Translate a virtual address to a file offset through the ELF program headers."""
    if m[:4] != b'\x7fELF' or m[4] != 2: raise SystemExit('not a 64-bit ELF file')
    phoff, = struct.unpack_from('<Q', m, 0x20); phentsize, phnum = struct.unpack_from('<HH', m, 0x36)
    for i in range(phnum):
        p_type, _flags, p_off, p_vaddr, _pa, p_filesz, _msz, _al = struct.unpack_from('<IIQQQQQQ', m, phoff + i * phentsize)
        if p_type == 1 and p_vaddr <= rva < p_vaddr + p_filesz: return p_off + (rva - p_vaddr)
    raise SystemExit(f'RVA 0x{rva:x} is not inside a loadable segment')

def offset_to_rva(m, off):
    """Inverse of rva_to_offset (hits are found as file offsets but reported as the addresses a catalog uses)."""
    phoff, = struct.unpack_from('<Q', m, 0x20); phentsize, phnum = struct.unpack_from('<HH', m, 0x36)
    for i in range(phnum):
        p_type, _flags, p_off, p_vaddr, _pa, p_filesz, _msz, _al = struct.unpack_from('<IIQQQQQQ', m, phoff + i * phentsize)
        if p_type == 1 and p_off <= off < p_off + p_filesz: return p_vaddr + (off - p_off)
    return off

def scan(m, tokens, limit=4):
    rx, hits = compile_pattern(tokens), []
    for x in rx.finditer(m):
        hits.append(x.start())
        if len(hits) >= limit: break
    return [offset_to_rva(m, h) for h in hits]

def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0]); ap.add_argument('lib'); ap.add_argument('rva')
    ap.add_argument('--len', type=int, default=64, help='bytes to use, multiple of 4 (default 64)'); ap.add_argument('--auto', action='store_true', help='grow until unique')
    ap.add_argument('--also', nargs='*', default=[], help='other builds to test the pattern against')
    a = ap.parse_args(argv); rva = int(a.rva, 16)
    with open(a.lib, 'rb') as f:
        m = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ); off = rva_to_offset(m, rva)
        lengths = range(32, 513, 16) if a.auto else [a.len]; chosen = None
        for n in lengths:
            toks = pattern_tokens(bytes(m[off:off + n])); hits = scan(m, toks)
            chosen = (n, toks, hits)
            if len(hits) == 1: break
        n, toks, hits = chosen
        wild = sum(1 for t in toks if t == '??')
        print(f'{a.lib}: function 0x{rva:x}, {n} bytes ({wild} wildcarded) -> {len(hits)} match(es) {[hex(h) for h in hits]}')
        print('pattern:', ' '.join(toks))
        print('   ' + ('unique and anchored at the requested function' if hits == [rva] else 'unique, but NOT at the requested address' if len(hits) == 1 else 'NOT unique: use --auto or a longer --len' if hits else 'no match'))
    for other in a.also:
        with open(other, 'rb') as f:
            mm = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ); h = scan(mm, toks)
            print(f'{other}: {len(h)} match(es) {[hex(x) for x in h]}')
    return 0 if len(hits) == 1 else 1

if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
