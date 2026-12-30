#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The VOLE-ocity Authors

import os, struct, sys, shutil
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from parse_sieve import parse_sieve
from pathlib import Path
root = sys.argv[1]
for spec in sys.argv[2:]:
    c, path = spec.split("=")
    p = parse_sieve(Path(path))
    items = []
    for r in p.private_inputs:
        for wi in range(r.start, r.end + 1):
            items.append((r.line, wi, 1, wi))
    for k, g in enumerate(p.gates):
        items.append((g.line, k, 0, g))
    items.sort(key=lambda x: (x[0], x[1]))
    nrec = len(items); idx = {}; out = bytearray(); pc = na = 0
    for k, (_ln, _o, kind, obj) in enumerate(items):
        if kind == 1:
            out += struct.pack("<II", 1 << 30, 0); idx[obj] = k; pc += 1
        else:
            g = obj; a = idx[g.in0]
            b = (nrec + (g.const or 0)) if g.op == "xorc" else idx[g.in1]
            isand = 2 if g.op == "and" else 0
            na += 1 if isand else 0
            assert a < (1 << 30) and g.op in ("xor", "xorc", "and")
            out += struct.pack("<II", a | (isand << 30), b); idx[g.out] = k
    d = root + "/" + c; os.makedirs(d, exist_ok=True)
    with open(d + "/%s_gates.bin" % c, "wb") as f:
        f.write(struct.pack("<IIII", 0x32414756, pc, nrec, na)); f.write(out)
    if os.path.abspath(path) != os.path.abspath(d + "/%s.sieve" % c):
        shutil.copy(path, d + "/%s.sieve" % c)
    print("%-10s private=%d gates=%d and=%d  witness=%d" % (c, pc, nrec - pc, na, pc + na))
