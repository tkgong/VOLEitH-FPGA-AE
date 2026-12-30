#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The VOLE-ocity Authors
import os, re, shutil, sys

src, vec, circ, dst = sys.argv[1:5]
hdr = {}
with open("%s/%s_vliw_schedule.txt" % (vec, circ)) as f:
    for line in f:
        t = line.split()
        if t[0] == "B":
            break
        hdr[t[0]] = int(t[1])
l_hat = int(open(vec + "/gateeval_rootiv.hex").read().split()[2])
chunks = (l_hat + 511) >> 9
nb, ands, priv = hdr["VLIW_BUNDLES"], hdr["AND"], hdr["PRIVATE"]
spill = hdr.get("SPILL_SLOTS", 0)
GE = {"bundles": nb + 8, "private_bits": (priv >> 9) + 2, "u": chunks, "V": 128 * chunks,
      "d": chunks, "terms": ands + spill + 16, "d2": chunks, "spill": ands + spill + 16}
CH = {"u0_io": chunks, "u": chunks, "V": 64 * chunks, "c": 8 * chunks,
      "Vpf": 128 * chunks, "upf": 2 * chunks}
if os.path.isdir(dst):
    shutil.rmtree(dst)
shutil.copytree(src, dst)


def top_line(path, name):
    lines = open(path, encoding="utf-8").read().split("\n")
    return max(i for i, s in enumerate(lines, start=1) if re.match(r"\s*(void|int)\s+%s\s*\(" % name, s))


def bump(path, table, lo):
    out, n = [], 0
    for i, line in enumerate(open(path, encoding="utf-8").read().split("\n"), start=1):
        m = re.search(r"pragma HLS (?:INTERFACE|interface)\s+m_axi\s+port\s*=\s*(\w+)", line)
        if m and i >= lo and m.group(1) in table:
            new = re.sub(r"depth\s*=\s*\d+", "depth = %d" % table[m.group(1)], line)
            n += new != line
            line = new
        out.append(line)
    open(path, "w", encoding="utf-8").write("\n".join(out))
    return n


a = bump(dst + "/GateEval.cpp", GE, top_line(dst + "/GateEval.cpp", "vliw_gate_eval"))
b = bump(dst + "/CommitHashHalf.cpp", CH, top_line(dst + "/CommitHashHalf.cpp", "commit_hash_half"))
print("%s: chunks=%d bundles=%d ands=%d private=%d spill_slots=%d; interface depths set: ge %d, commit %d"
      % (circ, chunks, nb, ands, priv, spill, a, b))
