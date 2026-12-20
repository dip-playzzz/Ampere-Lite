#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
"""Release guard for the LeviMC catalog (lip.toml + .mcmod). Standard library only (Python 3.11+).

  python3 tools/verify_release.py meta [tag]        lip.toml / manifest.json / tag / logo agree with each other
  python3 tools/verify_release.py package <.mcmod>  the archive has the layout and contents the launcher and lip expect

Exit code 0 = every check passed. Run by CI before building and after packaging; also useful locally."""
import json, os, re, struct, sys, tomllib, zipfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))
ok_all = True

def check(cond, msg, warn=False):
    global ok_all
    print(('   OK    ' if cond else ('   WARN  ' if warn else '   FAIL  ')) + msg)
    if not cond and not warn: ok_all = False
    return cond

def load():
    with open(os.path.join(ROOT, 'lip.toml'), 'rb') as f: lip = tomllib.load(f)
    with open(os.path.join(ROOT, 'package', 'manifest.json')) as f: man = json.load(f)
    return lip, man

def asset_name(lip):
    try: return lip['variants'][''][0]['assets'][0]['urls'][0].rsplit('/', 1)[-1]
    except Exception: return ''

def meta(tag):
    lip, man = load()
    print('== lip.toml / manifest / tag')
    check(lip.get('format') == 4, 'format = 4')
    rid = lip.get('id', ''); m = re.fullmatch(r'github\.com/([^/\s]+)/([^/\s]+)', rid)
    check(bool(m) and not rid.startswith('https://'), f'id "{rid}" is github.com/<owner>/<repo> (no https://)')
    ver = lip.get('version', '')
    check(re.fullmatch(r'\d+\.\d+\.\d+(-[0-9A-Za-z.]+)?', ver) is not None, f'version "{ver}" is SemVer without a leading v')
    check(ver == man.get('version'), f'lip.toml version {ver} == package/manifest.json version {man.get("version")}')
    if tag: check(tag == 'v' + ver, f'release tag "{tag}" == "v{ver}"')
    info = lip.get('info', {})
    check(bool(info.get('name')) and bool(info.get('description')), 'info.name and info.description are set')
    logo = info.get('logo', '')
    if m: check(logo == f'https://raw.githubusercontent.com/{m.group(1)}/{m.group(2)}/v{ver}/assets/icon.png', 'logo is the raw URL of assets/icon.png pinned to this version\'s tag')
    p = os.path.join(ROOT, 'assets', 'icon.png')
    if check(os.path.isfile(p), 'assets/icon.png exists'):
        with open(p, 'rb') as f: head = f.read(24)
        png = head[:8] == b'\x89PNG\r\n\x1a\n'; w, h = struct.unpack('>II', head[16:24]) if png else (0, 0)
        check(png and w == h and w >= 128, f'assets/icon.png is a square PNG ({w}x{h})')
    v = lip.get('variants', {}).get('', [{}])[0]
    check(v.get('side') == 'client' and v.get('platform') == 'android-arm64', 'variant side = client, platform = android-arm64')
    a = (v.get('assets') or [{}])[0]; u = (a.get('urls') or [''])[0]
    check(a.get('type') == 'mcmod', 'asset type = mcmod')
    check(u.startswith('https://{{id}}/releases/download/v{{version}}/') and u.endswith('.mcmod'), 'asset URL uses {{id}} and v{{version}} placeholders and ends in .mcmod')
    check(asset_name(lip) == 'AmpereLite.mcmod', f'asset file name "{asset_name(lip)}" matches what tools/package.sh writes (AmpereLite.mcmod)')
    check(os.path.isfile(os.path.join(ROOT, 'README.md')), 'README.md exists (it is the full listing page)')
    lic = os.path.join(ROOT, 'LICENSE'); text = open(lic, errors='replace').read() if os.path.isfile(lic) else ''
    check('GNU GENERAL PUBLIC LICENSE' in text and 'Version 3, 29 June 2007' in text and len(text) > 30000, 'LICENSE is the full GNU GPL v3 text')
    nt = os.path.join(ROOT, 'NOTICE.md'); note = open(nt, errors='replace').read() if os.path.isfile(nt) else ''
    check('GPL-3.0-only' in note, 'NOTICE.md exists and names GPL-3.0-only')
    # Fluidium (the code this started from) has no licence: a RELEASE must not go out until the maintainer recorded the author's permission.
    check('MAINTAINER ACTION REQUIRED' not in note, 'NOTICE.md: permission for the Fluidium-derived parts is recorded (marker removed)', warn=not tag)

def package(path):
    lip, man = load()
    print(f'== {path}')
    check(os.path.basename(path) == asset_name(lip), f'file name is "{asset_name(lip)}" (exactly what lip.toml downloads)')
    try: z = zipfile.ZipFile(path)
    except Exception as e: check(False, f'is a valid zip ({e})'); return
    names = [n for n in z.namelist() if not n.endswith('/')]
    check(z.testzip() is None, 'zip integrity')
    check('manifest.json' in names, 'manifest.json is at the archive root')
    entry = man.get('entry', ''); check(entry in names, f'entry "{entry}" is at the root')
    if man.get('icon'): check(man['icon'] in names, f'icon "{man["icon"]}" is at the root')
    stray = [n for n in names if '/' in n and not n.startswith('config/')]
    check(not stray, 'no wrapping folder (only config/ may be a folder)' + (f' - found {stray[:3]}' if stray else ''))
    check(not any(n.startswith('/') or '..' in n.split('/') for n in names), 'no absolute or parent-relative paths')
    sos = [n for n in names if n.endswith('.so')]; check(sos == [entry], f'exactly one native library, the entry ({sos})')
    bad = [n for n in names if n.lower().endswith(('.apk', '.aab', '.log', '.dmp', '.dll'))]
    check(not bad, 'no APK / logs / dumps / DLLs' + (f' - found {bad}' if bad else ''))
    if entry in names:
        data = z.read(entry)[:20]
        check(data[:4] == b'\x7fELF' and data[4] == 2 and struct.unpack('<H', data[18:20])[0] == 183, 'entry is a 64-bit ELF built for AArch64 (arm64-v8a)')
    if 'manifest.json' in names:
        inner = json.loads(z.read('manifest.json'))
        check(inner.get('version') == lip.get('version'), f'packaged manifest version {inner.get("version")} == lip.toml version {lip.get("version")}')

if __name__ == '__main__':
    a = sys.argv[1:]
    if a[:1] == ['meta']: meta(a[1] if len(a) > 1 else '')
    elif a[:1] == ['package'] and len(a) > 1: package(a[1])
    else: sys.exit(__doc__)
    print('RESULT:', 'PASS' if ok_all else 'FAIL')
    sys.exit(0 if ok_all else 1)
