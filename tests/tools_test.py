#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
"""Host tests for the maintenance tools (python3 tests/tools_test.py). Instruction words are hand-encoded AArch64."""
import os, struct, sys, tempfile
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tools'))
import make_signature as ms

fails = 0
def check(c, msg):
    global fails
    if not c: print('FAIL', msg); fails += 1

def wild(*words): return ms.mask_words(list(words))
ALL, KEEP = [True] * 4, [False] * 4
check(wild(0x94000040)[0] == ALL, 'BL is fully wildcarded'); check(wild(0x14000010)[0] == ALL, 'B is fully wildcarded')
check(wild(0x90000008)[0] == ALL, 'ADRP x8 is fully wildcarded')
# ADRP x8; ADD x8, x8, #0x123  -> the ADD's immediate bytes are wildcarded, register and opcode kept
check(wild(0x90000008, 0x91048D08)[1] == [False, True, True, False], 'ADD completing an ADRP address')
check(wild(0x91048D08)[0] == KEEP, 'the same ADD without a preceding ADRP stays exact (it may be a struct offset)')
# ADRP x9 then ADD x8,x8,#imm (different register) must stay exact
check(wild(0x90000009, 0x91048D08)[1] == KEEP, 'ADD of an unrelated register stays exact')
# the ADRP association expires after a few instructions
check(wild(0x90000008, 0xD503201F, 0xD503201F, 0xD503201F, 0x91048D08)[4] == KEEP, 'ADRP association expires')
# LDR x0,[x8,#0x228]: exact normally (field offset), immediate wildcarded only when completing an ADRP address
check(wild(0xF9411500)[0] == KEEP, 'LDR with a struct-field offset stays exact')
check(wild(0x90000008, 0xF9411500)[1] == [False, True, True, False], 'LDR [x8,#imm] completing an ADRP address')
check(wild(0x58000040)[0] == [True, True, True, False], 'LDR literal')
check(wild(0xB4000040)[0] == [True, True, True, False], 'CBZ'); check(wild(0x36000040)[0] == [True, True, True, False], 'TBZ')
check(wild(0x54000040)[0] == [True, True, True, False], 'B.cond')
check(wild(0xA9BF7BFD)[0] == KEEP, 'STP x29,x30,[sp,#-16]! stays exact'); check(wild(0xD65F03C0)[0] == KEEP, 'RET stays exact')
# tokens: little-endian byte order, '??' for wildcards
data = struct.pack('<III', 0xA9BF7BFD, 0x94000040, 0xD65F03C0)
check(ms.pattern_tokens(data) == ['FD', '7B', 'BF', 'A9', '??', '??', '??', '??', 'C0', '03', '5F', 'D6'], 'token order')
# the compiled pattern matches the same function with a different call target and nothing else
rx = ms.compile_pattern(ms.pattern_tokens(data))
other_target = struct.pack('<III', 0xA9BF7BFD, 0x94123456, 0xD65F03C0); different = struct.pack('<III', 0xA9BF7BFD, 0x94000040, 0xD503201F)
check(rx.search(other_target) is not None and rx.search(different) is None, 'pattern tolerates a changed call target, not changed code')
# RVA -> file offset through a minimal ELF with one PT_LOAD whose vaddr differs from its offset
elf = bytearray(0x200); elf[:4] = b'\x7fELF'; elf[4] = 2
struct.pack_into('<Q', elf, 0x20, 0x40); struct.pack_into('<HH', elf, 0x36, 56, 1)
struct.pack_into('<IIQQQQQQ', elf, 0x40, 1, 5, 0x100, 0x1000, 0x1000, 0x80, 0x80, 0x1000)
check(ms.rva_to_offset(bytes(elf), 0x1010) == 0x110, 'rva_to_offset')
try: ms.rva_to_offset(bytes(elf), 0x5000); check(False, 'unmapped RVA must fail')
except SystemExit: pass
# end to end on a tiny fake library: auto mode finds the unique function
body = bytearray(0x200); struct.pack_into('<8I', body, 0x100, 0xA9BF7BFD, 0x94000040, 0x90000008, 0x91048D08, 0xB4000040, 0xA8C17BFD, 0xD65F03C0, 0xD503201F)
elf[0x100:0x120] = body[0x100:0x120]
with tempfile.NamedTemporaryFile(suffix='.so', delete=False) as t: t.write(bytes(elf)); path = t.name
rc = ms.main([path, '1000', '--len', '28']); os.unlink(path); check(rc == 0, 'end to end: unique at the requested function (reported as an RVA, not a file offset)')
check(ms.offset_to_rva(bytes(elf), 0x110) == 0x1010, 'offset_to_rva')

# ---- check_game_update: ELF build id + catalog lookups, on a synthetic catalog zip
import zipfile, importlib
cg = importlib.import_module('check_game_update')
note = b'\x04\x00\x00\x00\x14\x00\x00\x00\x03\x00\x00\x00GNU\x00' + bytes(range(20))
check(cg.elf_build_id(b'\x00' * 100 + note + b'\x00' * 50) == bytes(range(20)).hex(), 'elf_build_id finds the GNU note')
# a real-looking ELF whose build-id note sits 5 MiB into the file, found through PT_NOTE (the first-MiB scan alone misses this)
big = bytearray(6 << 20); big[:4] = b'\x7fELF'; big[4] = 2
struct.pack_into('<Q', big, 0x20, 0x40); struct.pack_into('<HH', big, 0x36, 56, 1)
struct.pack_into('<IIQQQQQQ', big, 0x40, 4, 4, 5 << 20, 5 << 20, 5 << 20, len(note), len(note), 4)
big[5 << 20:(5 << 20) + len(note)] = note
check(cg.elf_build_id(bytes(big)) == bytes(range(20)).hex(), 'elf_build_id through PT_NOTE, note deep in the file')
check(cg.elf_build_id(bytes(big[:5 << 20])) == '', 'a truncated file without the note gives no build id')
check(cg.elf_build_id(b'\x00' * 300) == '', 'elf_build_id without a note')
with tempfile.TemporaryDirectory() as d:
    z = os.path.join(d, 'cat.zip')
    with zipfile.ZipFile(z, 'w') as zf:
        zf.writestr('README_INDEX.md', '| **GNU Build ID (SHA-1)** | `' + bytes(range(20)).hex() + '` |\n')
        zf.writestr(cg.MAP_NAME, 'rva_hex\tsize_hex\tsource\tcategory\tlabel_or_anchor\n'
                    '0000000000001000\t40\teh_frame_only\tx\tsub_1000\n0000000000001100\ta0\tpdb\tx\tvoid Foo::bar(int)\n0000000000002000\t10\teh_frame_only\tx\tsub_2000\n')
    c = cg.Catalog(z)
    check(c.build_id() == bytes(range(20)).hex(), 'catalog build id parsed')
    check(c.function_at(0x1100) == (0x1100, 0xa0, 'void Foo::bar(int)'), 'function_at: exact start, named')
    check(c.function_at(0x1150)[0] == 0x1100, 'function_at: address inside a function')
    check(c.function_at(0x10f0) is None or c.function_at(0x10f0)[0] == 0x1000, 'function_at: before the next function')
    check(c.function_at(0x1500) is None, 'function_at: gap between functions is not covered')
    check(c.function_at(0x10) is None, 'function_at: below the first function')
print('tools tests: ' + ('FAILED' if fails else 'ok')); sys.exit(1 if fails else 0)
