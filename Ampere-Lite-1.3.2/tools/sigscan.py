#!/usr/bin/env python3
# Usage: tools/sigscan.py <libminecraftpe.so> "<hex bytes, ?? = wildcard>"  -> prints the file offset of every match (expect exactly one)
import re,sys,mmap
lib=sys.argv[1]
pat=sys.argv[2]
toks=pat.split()
rx=b"".join(b"." if t=="??" else re.escape(bytes([int(t,16)])) for t in toks)
r=re.compile(rx,re.DOTALL)
with open(lib,'rb') as f:
    m=mmap.mmap(f.fileno(),0,access=mmap.ACCESS_READ)
    for x in r.finditer(m):
        print(hex(x.start()))
