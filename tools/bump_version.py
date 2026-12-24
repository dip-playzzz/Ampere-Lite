#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
"""python3 tools/bump_version.py 1.3.3  - sets the version in package/manifest.json, lip.toml and the tag-pinned logo URL in lip.toml."""
import json, os, re, sys
if len(sys.argv) != 2 or not re.fullmatch(r'\d+\.\d+\.\d+(-[0-9A-Za-z.]+)?', sys.argv[1]): sys.exit(__doc__)
v = sys.argv[1]; root = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))
p = os.path.join(root, 'package', 'manifest.json'); m = json.load(open(p)); m['version'] = v
open(p, 'w').write(json.dumps(m, indent=2) + '\n')
p = os.path.join(root, 'lip.toml'); t = open(p).read()
t = re.sub(r'(?m)^version = ".*"$', f'version = "{v}"', t, count=1)
t = re.sub(r'(raw\.githubusercontent\.com/[^/]+/[^/]+/)v[^/]+(/assets/icon\.png)', rf'\g<1>v{v}\2', t)
open(p, 'w').write(t)
print(f'version set to {v}. Next: commit, push, then publish a release with tag v{v} (target = this branch).')
