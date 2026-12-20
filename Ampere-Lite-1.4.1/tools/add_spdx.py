#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
"""Adds a two-line licence header to first-party source files (idempotent):  python3 tools/add_spdx.py [--check]
Skips third_party/, shim/, build/ and dist/. --check only reports files that lack the header (exit 1 if any)."""
import os, sys
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))
TEXT = ['SPDX-License-Identifier: GPL-3.0-only', 'Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.']
SKIP = {'third_party', 'shim', 'build', 'dist', '.git'}
SLASH = ('.cpp', '.hpp', '.h', '.c')
HASH = ('.py', '.sh')
def targets():
    for d, dirs, files in os.walk(ROOT):
        dirs[:] = [x for x in dirs if x not in SKIP]
        for f in files:
            if f.endswith(SLASH + HASH) or f == 'CMakeLists.txt': yield os.path.join(d, f)
def main(check):
    missing = []
    for p in sorted(targets()):
        lines = open(p, encoding='utf-8').read().split('\n')
        if any('SPDX-License-Identifier' in l for l in lines[:6]): continue
        missing.append(os.path.relpath(p, ROOT))
        if check: continue
        c = '//' if p.endswith(SLASH) else '#'; hdr = [f'{c} {t}' for t in TEXT]
        at = 1 if lines and lines[0].startswith('#!') else 0
        open(p, 'w', encoding='utf-8').write('\n'.join(lines[:at] + hdr + lines[at:]))
    print(('missing header in ' if check else 'added header to ') + f'{len(missing)} file(s)')
    for m in missing: print('  ', m)
    return 1 if (check and missing) else 0
sys.exit(main('--check' in sys.argv))
