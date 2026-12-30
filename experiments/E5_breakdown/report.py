#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The VOLE-ocity Authors

import os, re, csv, sys, glob
AE = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
R = os.path.join(AE, "results", "E5"); C = sys.argv[1] if len(sys.argv) > 1 else "sha256"
med = lambda v: sorted(v)[len(v) // 2] if v else None
def vals(tag, pat):
    out = []
    for f in sorted(glob.glob(os.path.join(R, "logs", "%s.%s*.log" % (C, tag)))):
        m = re.findall(pat, open(f, errors="replace").read())
        if m: out.append(float(m[-1]))
    return out
N = r"\s*:\s+([0-9.]+) ms"
P = [("GGM + VOLE convert",      [r"compute\s+GGM\+coms[^:]*" + N, r"compute\s+Convert\s[^:]*" + N]),
     ("VOLEHash",                [r"compute\s+VOLEHash[^:]*" + N]),
     ("GateEval",                [r"compute\s+GateEval pass1[^:]*" + N, r"compute\s+GateEval pass2[^:]*" + N]),
     ("Host Fiat-Shamir",        [r"SUM compute [0-9.]+ \+ pcie [0-9.]+ \+ host ([0-9.]+)"]),
     ("PCIe/XRT",                [r"SUM compute [0-9.]+ \+ pcie ([0-9.]+)"])]
V = [("GGM rec. + VOLE convert", [r"GGM Reconstruction \+ Convert[^:]*" + N]),
     ("VOLEHash",                [r"VOLE Hash check[^:]*" + N]),
     ("GateEval",                [r"GateEval pass4[^:]*" + N, r"GateEval pass5[^:]*" + N]),
     ("Host Fiat-Shamir",        [r"Host Fiat-Shamir[^:]*" + N]),
     ("PCIe/XRT",                [r"PCIe/XRT[^:]*" + N])]
EXTRA = {"P": [("single-proof latency (stages overlapped)", r"TOTAL prover latency" + N),
               ("  of which witness extension + seed (host)", r"witness extension \+ seed per proof: ([0-9.]+) ms"),
               ("  of which masks (host, under pass 2)", r"proof tail per proof: masks ([0-9.]+) ms"),
               ("  of which chall3 + opening (host)", r"b~/a~/chall3/opening ([0-9.]+) ms"),
               ("GGM + Convert as ONE kernel call (as run)", r"GGM\+Convert MERGED[^:]*" + N)],
         "V": [("single-proof latency (stages overlapped)", r"TOTAL verify" + N)]}
exp = {}
p = os.path.join(AE, "experiments", "E5_breakdown", "expected.csv")
if os.path.exists(p):
    for r in csv.DictReader(open(p)): exp[(r["role"], r["component"])] = float(r["ms"])
out = [["role", "component", "ms", "share_percent"]]; worst = 0.0
for role, tag, comps in (("Prover", "P", P), ("Verifier", "V", V)):
    rows = []
    for name, pats in comps:
        parts = [med(vals(tag, q)) for q in pats]
        rows.append((name, None if None in parts else sum(parts)))
    n = len(glob.glob(os.path.join(R, "logs", "%s.%s*.log" % (C, tag))))
    if any(v is None for _, v in rows): print("%s: no complete log in results/E5/logs (%d found)" % (role, n)); continue
    tot = sum(v for _, v in rows); etot = sum(exp.get((role, nm), 0) for nm, _ in rows)
    print("%s, %s, median of %d runs                     ms   share   (reference ms, share; deviation)" % (role, C, n))
    for name, v in rows + [("serialized total", tot)]:
        e = etot if name == "serialized total" else exp.get((role, name))
        ref = "" if not e else "(%.3f, %4.1f%%; %+5.1f%%)" % (e, 100 * e / etot, 100 * (v - e) / e)
        if e and name != "PCIe/XRT": worst = max(worst, abs(100 * (v - e) / e))
        print("  %-42s %6.3f  %5.1f%%   %s" % (name, v, 100 * v / tot, ref))
        out.append([role, name, "%.3f" % v, "%.1f" % (100 * v / tot)])
    for name, q in EXTRA[tag]:
        v = med(vals(tag, q))
        if v is not None: print("  %-42s %6.3f" % (name, v)); out.append([role, name.strip(), "%.3f" % v, ""])
    print()
os.makedirs(R, exist_ok=True)
with open(os.path.join(R, "breakdown.csv"), "w", newline="") as fh: csv.writer(fh).writerows(out)
print("wrote results/E5/breakdown.csv")
if worst: print("largest deviation of a component from the reference: %.1f%%  (expected: within 10%%; PCIe/XRT is tens of microseconds and excluded)" % worst)
st = os.path.join(R, "board.txt")
if os.path.exists(st) and any(l.split()[-1] != "PASS" for l in open(st) if l.strip()): print("WARNING: a run did not PASS -- see results/E5/logs")
