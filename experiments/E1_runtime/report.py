#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The VOLE-ocity Authors

import os, re, csv, sys
AE = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
R = os.path.join(AE, "results", "E1")
BENCH = {"paper/aes256": "aes256_%s_interp", "paper/spillhell": "spillhell_%s", "paper/sha256": "sha256_%s", "paper/sha3": "sha3_%s",
         "paper/merkle2": "merkle2_%s", "depth/merkle4": "depth4_merkle_%s",
         "depth/merkle8": "depth8_merkle_%s", "depth/merkle16": "depth16_merkle_%s", "depth/merkle32": "depth32_merkle_%s"}
UNIT = {"ns": 1e-6, "us": 1e-3, "µs": 1e-3, "ms": 1.0, "s": 1e3}

cpu = {}
p = os.path.join(R, "cpu_raw.log")
if os.path.exists(p):
    t = open(p, errors="replace").read()
    for m in re.finditer(r"^(\w+)\s+time:\s+\[\S+ \S+ ([0-9.]+) (\S+) \S+ \S+\]", t, re.M):
        cpu[m.group(1)] = float(m.group(2)) * UNIT.get(m.group(3), 1.0)
fpga = {}; bad = 0
p = os.path.join(R, "fpga.txt")
if os.path.exists(p):
    for l in open(p):
        m = re.match(r"FPGA (\S+) ([PV])\d+ (\S+) (\S+)", l)
        if not m: continue
        if m.group(4) != "PASS": bad += 1; continue
        fpga.setdefault((m.group(1), m.group(2)), []).append(float(m.group(3)))
fpga = {k: sum(v) / len(v) for k, v in fpga.items()}

def dev(a, b): return "%+5.1f%%" % (100.0 * (a - b) / b)
rows = list(csv.DictReader(open(os.path.join(AE, "experiments", "E1_runtime", "expected.csv"))))
out = [["circuit", "cpu_prove_ms", "fpga_prove_ms", "speedup_prove", "cpu_verify_ms", "fpga_verify_ms", "speedup_verify"]]
print("%-30s | %-45s | %-45s" % ("", "PROVE   cpu ms   fpga ms  speedup (paper, dev)", "VERIFY  cpu ms   fpga ms  speedup (paper, dev)"))
worst = 0.0; missing = 0
for r in rows:
    k = r["key"]; line = "%-30s" % r["label"]; o = [r["label"]]
    for op, tag, ec, ef in (("prove", "P", "cpu_p_ms", "fpga_p_ms"), ("verify", "V", "cpu_v_ms", "fpga_v_ms")):
        c = cpu.get(BENCH[k] % op); f = fpga.get((k, tag)); es = float(r[ec]) / float(r[ef])
        if c is None or f is None:
            missing += 1
            line += " | %8s %9s %8s (%4.1fx, %6s)      " % ("%.3f" % c if c else "-", "%.3f" % f if f else "-", "-", es, "-")
            o += ["%.3f" % c if c else "", "%.3f" % f if f else "", ""]
        else:
            s = c / f; d = 100.0 * (s - es) / es
            worst = max(worst, abs(d))
            line += " | %8.3f %9.3f %7.2fx (%4.1fx, %s)      " % (c, f, s, es, dev(s, es))
            o += ["%.3f" % c, "%.3f" % f, "%.2f" % s]
    print(line); out.append(o)
with open(os.path.join(R, "fig7.csv"), "w", newline="") as fh: csv.writer(fh).writerows(out)
print("\nwrote results/E1/fig7.csv")
if bad: print("WARNING: %d board run(s) did not PASS -- see results/E1/logs" % bad)
if missing: print("(%d cell(s) not measured yet: run `run.sh cpu` and `run.sh fpga`)" % missing)
else: print("largest deviation of a speedup from the paper's: %.1f%%  (expected: within 10%%; run-to-run variation is 1-5%%)" % worst)
gov = os.path.join(R, "governor.txt")
if os.path.exists(gov) and "performance" not in open(gov).read(): print("WARNING: the run was NOT under the `performance` governor.")
