#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The VOLE-ocity Authors

import os, re, sys
D = sys.argv[1] if len(sys.argv) > 1 else os.path.dirname(os.path.abspath(__file__))
rd = lambda f: open(os.path.join(D, f), errors="replace").read()
num = lambda s: float(s) if "." in s else int(s)

k = {}
for l in rd("impl_1_kernel_util_routed.rpt").splitlines():
    m = re.match(r"\|\s+(\S[^|]*?)\s+\|" + r"\s*(\d+) \[\s*([0-9.]+)%\] \|" * 6, l)
    if m: k[m.group(1)] = [(int(m.group(i)), float(m.group(i + 1))) for i in range(2, 14, 2)]
s = {}
for l in rd("impl_1_slr_util_routed.rpt").splitlines():
    m = re.match(r"\|\s+(CLB|CLB LUTs|CLB Registers|Block RAM Tile|URAM)\s+\|\s*([0-9.]+) \|\s*([0-9.]+) \|\s*([0-9.]+) \|\s*([0-9.]+) \|\s*([0-9.]+) \|\s*([0-9.]+) \|", l)
    if m and m.group(1) not in s: s[m.group(1)] = [(num(m.group(2 + i)), float(m.group(5 + i))) for i in range(3)]
f = {}
for l in rd("impl_1_full_util_routed.rpt").splitlines():
    m = re.match(r"\|\s+(CLB LUTs|CLB Registers|Block RAM Tile|URAM)\s+\|\s*([0-9.]+) \|[^|]*\|[^|]*\|[^|]*\|\s*([0-9.]+) \|", l)
    if m and m.group(1) not in f: f[m.group(1)] = (num(m.group(2)), float(m.group(3)))

def row(label, v, clb=None):
    print("%-40s %9s %10s %7s %5s %7s" % (label, "{:,}".format(v[0]), "{:,}".format(v[1]), v[2], v[3], "" if clb is None else "%.1f%%" % clb))
print("%-40s %9s %10s %7s %5s %7s" % ("", "LUT", "FF", "BRAM", "URAM", "CLB"))
print("compute units (user logic only)")
for cu, where in (("CH0", "SLR1"), ("CH1", "SLR2"), ("ge", "SLR0")):
    v = k[cu]; row("  %-3s on %s  (%s)" % (cu, where, "commit_hash_half" if cu != "ge" else "vliw_gate_eval"), (v[0][0], v[2][0], v[3][0], v[4][0]))
print("full design, shell included")
for i, n in enumerate(("SLR0", "SLR1", "SLR2")):
    row("  %s   (LUT %.1f%%  FF %.1f%%  BRAM %.1f%%  URAM %.1f%%)" % (n, s["CLB LUTs"][i][1], s["CLB Registers"][i][1], s["Block RAM Tile"][i][1], s["URAM"][i][1]),
        (s["CLB LUTs"][i][0], s["CLB Registers"][i][0], s["Block RAM Tile"][i][0], s["URAM"][i][0]), s["CLB"][i][1])
row("  Total  (LUT %.1f%%  FF %.1f%%  BRAM %.1f%%  URAM %.1f%%)" % (f["CLB LUTs"][1], f["CLB Registers"][1], f["Block RAM Tile"][1], f["URAM"][1]),
    (f["CLB LUTs"][0], f["CLB Registers"][0], f["Block RAM Tile"][0], f["URAM"][0]))

CAP = {"SLR0": (439680, 879360, 672, 320), "SLR1": (432000, 864000, 672, 320), "SLR2": (432000, 864000, 672, 320)}
GROUPS = {"commit": (("Keccak", ("grp_h0_leaf_sweep", "grp_keccak_f1600", "grp_shake128_coms_x8")), ("AES", ("grp_mmo1",)), ("Arithmetic", ("grp_gf128_mul_shared",))),
          "ge": (("Arithmetic", ("vge_attach_U0", "vge_acc_stage1_U0", "vge_acc_stage2_U0", "vge_gen_challenges_U0")), ("GateEval", ("vge_execute_U0", "vge_terms_U0")))}
def hier(cu):
    rows = []; hdr = None
    for l in rd("hier_util_%s.rpt" % cu).splitlines():
        if not l.startswith("|"): continue
        c = l.split("|")[1:-1]
        if hdr is None:
            if c and c[0].strip() == "Instance": hdr = [x.strip() for x in c]
            continue
        v = dict(zip(hdr[3:], [x.strip() for x in c[3:]]))
        rows.append((c[0].strip(), (int(v["Total LUTs"]), int(v["FFs"]), int(v["RAMB36"]) + int(v["RAMB18"]) // 2, int(v["URAM"]))))
    return rows
if all(os.path.exists(os.path.join(D, "hier_util_%s.rpt" % cu)) for cu in ("CH0", "CH1", "ge")):
    print("\nblocks inside each compute unit (share of the SLR\x27s sites)")
    for cu, slr in (("CH0", "SLR1"), ("CH1", "SLR2"), ("ge", "SLR0")):
        rows = hier(cu); tot = rows[0][1]; used = [0, 0, 0, 0]; cap = CAP[slr]
        def show(name, v):
            print("  %-3s %-4s %-11s %9s (%4.1f%%) %9s (%4.1f%%) %5d (%4.1f%%) %4d (%4.1f%%)" % (cu, slr, name, "{:,}".format(v[0]), 100.0 * v[0] / cap[0],
                  "{:,}".format(v[1]), 100.0 * v[1] / cap[1], v[2], 100.0 * v[2] / cap[2], v[3], 100.0 * v[3] / cap[3]))
        for name, pre in GROUPS["ge" if cu == "ge" else "commit"]:
            v = [sum(r[1][i] for r in rows if r[0].startswith(pre)) for i in range(4)]
            used = [a + b for a, b in zip(used, v)]; show(name, v)
        show("Other", [a - b for a, b in zip(tot, used)]); show("Total", tot)
    print("  (Keccak = SHAKE engines and the leaf sweep; AES = the twelve fixed-key AES units; Arithmetic = GF(2^128) multipliers,\n"
          "   in ge the attach/accumulate/challenge stages; GateEval = execute stage and term store; Other = control, buffers, AXI)")
