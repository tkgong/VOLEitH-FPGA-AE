#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The VOLE-ocity Authors

import os, re, csv, math
AE = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
R = os.path.join(AE, "results", "E2"); R1 = os.path.join(AE, "results", "E1")
BENCH = {"paper/aes256": "aes256_%s_interp", "paper/spillhell": "spillhell_%s", "paper/sha256": "sha256_%s", "paper/sha3": "sha3_%s",
         "paper/merkle2": "merkle2_%s", "depth/merkle4": "depth4_merkle_%s", "depth/merkle8": "depth8_merkle_%s",
         "depth/merkle16": "depth16_merkle_%s", "depth/merkle32": "depth32_merkle_%s"}
UNIT = {"ns": 1e-6, "us": 1e-3, "µs": 1e-3, "ms": 1.0, "s": 1e3}
mean = lambda v: sum(v) / len(v)

e1 = {r["key"]: r for r in csv.DictReader(open(os.path.join(AE, "experiments", "E1_runtime", "expected.csv")))}
T = {(k, "P", "cpu"): float(r["cpu_p_ms"]) for k, r in e1.items()}
T.update({(k, "V", "cpu"): float(r["cpu_v_ms"]) for k, r in e1.items()})
T.update({(k, "P", "fpga"): float(r["fpga_p_ms"]) for k, r in e1.items()})
T.update({(k, "V", "fpga"): float(r["fpga_v_ms"]) for k, r in e1.items()})
src = "the paper's Figure 7 times"
pc, pf = os.path.join(R1, "cpu_raw.log"), os.path.join(R1, "fpga.txt")
if os.path.exists(pc) and os.path.exists(pf):
    cpu = {m.group(1): float(m.group(2)) * UNIT.get(m.group(3), 1.0)
           for m in re.finditer(r"^(\w+)\s+time:\s+\[\S+ \S+ ([0-9.]+) (\S+) \S+ \S+\]", open(pc, errors="replace").read(), re.M)}
    fp = {}
    for l in open(pf):
        m = re.match(r"FPGA (\S+) ([PV])\d+ ([0-9.]+) PASS", l)
        if m: fp.setdefault((m.group(1), m.group(2)), []).append(float(m.group(3)))
    got = 0
    for k, b in BENCH.items():
        for op, tag in (("prove", "P"), ("verify", "V")):
            if b % op in cpu and (k, tag) in fp:
                T[(k, tag, "cpu")] = cpu[b % op]; T[(k, tag, "fpga")] = mean(fp[(k, tag)]); got += 1
    src = "times measured by E1 on this machine" if got == 2 * len(BENCH) else "E1 times where measured (%d of %d), the paper's elsewhere" % (got, 2 * len(BENCH))

cw = {}; fw = {}; notes = []
p = os.path.join(R, "power_cpu.txt")
if os.path.exists(p):
    for l in open(p):
        m = re.match(r"CPU (\S+) (prove|verify): pkg ([0-9.]+) core ([0-9.]+) sub1 ([0-9.]+)", l)
        if m: cw[(m.group(1), "P" if m.group(2) == "prove" else "V")] = (float(m.group(4)), float(m.group(3)) + float(m.group(5)))
        if l.startswith("WARN"): notes.append(l.strip())
p = os.path.join(R, "power_fpga.txt")
if os.path.exists(p):
    for l in open(p):
        m = re.match(r"FPGA (\S+) ([PV]): ms/proof (\S+) (\S+) \| host pkg ([0-9.]+) core [0-9.]+ sub1 ([0-9.]+).*?samples:([^|]*)", l)
        if not m: continue
        v = [tuple(map(float, x.split(","))) for x in m.group(7).split() if x.count(",") == 2]
        if m.group(4) != "PASS" or not v: notes.append("FPGA %s %s: %s, %d sensor readings" % (m.group(1), m.group(2), m.group(4), len(v))); continue
        card = mean([x[0] for x in v]); fab = mean([x[1] * x[2] for x in v]); host = float(m.group(5)) + float(m.group(6))
        fw[(m.group(1), m.group(2))] = (fab, card + host, card, host)
        if "still running at its end: NO" in l: notes.append("FPGA %s %s: the run ended inside the sampling window" % (m.group(1), m.group(2)))

exp = list(csv.DictReader(open(os.path.join(AE, "experiments", "E2_energy", "expected.csv"))))
COLS = (("fabP", 0, "P"), ("fabV", 0, "V"), ("fullP", 1, "P"), ("fullV", 1, "V"))
print("time per proof: " + src)
print("proofs/J: CPU, VOLE-ocity, gain  (paper's gain, deviation of the measured gain)\n")
print("%-22s | %-33s | %-33s | %-33s | %-33s" % ("", "CORE FABRIC, prove", "CORE FABRIC, verify", "FULL SYSTEM, prove", "FULL SYSTEM, verify"))
rows = {}; worst = 0.0; out = [["circuit"] + [c + s for c, _, _ in COLS for s in ("_cpu", "_fpga", "_gain")]]
for r in exp:
    k = r["key"]; line = "%-22s" % r["label"]; vals = []
    for col, scope, op in COLS:
        eg = float(r[col + "_fpga"]) / float(r[col + "_cpu"])
        if (k, op) in cw and (k, op) in fw:
            c = 1000.0 / (cw[(k, op)][scope] * T[(k, op, "cpu")]); f = 1000.0 / (fw[(k, op)][scope] * T[(k, op, "fpga")]); g = f / c
            d = 100.0 * (g - eg) / eg; worst = max(worst, abs(d)); vals += [c, f, g]
            line += " | %6.3f %7.2f %5.1fx (%4.1fx %+5.1f%%)" % (c, f, g, eg, d)
        else:
            vals += [None, None, None]; line += " | %6s %7s %6s (%4.1fx %6s)" % ("-", "-", "-", eg, "-")
    rows[k] = vals; print(line); out.append([r["label"]] + ["" if v is None else "%.4g" % v for v in vals])
mk = [k for k in rows if "merkle" in k and None not in rows[k]]
if len(mk) == 5:
    g = [math.exp(mean([math.log(rows[k][i]) for k in mk])) for i in range(12)]
    print("%-22s" % "Merkle Mem. (geomean)" + "".join(" | %6.3f %7.2f %5.1fx %15s" % (g[i], g[i + 1], g[i + 2], "") for i in (0, 3, 6, 9)))
    print("%-22s | paper: 0.35 11.51 32.7x              | 0.37 10.40 27.8x                  | 0.33 2.30 7.0x                    | 0.35 2.26 6.4x" % "")
    out.append(["Merkle Mem. (geomean of 5 depths)"] + ["%.4g" % v for v in g])
print("\npower (W), prove / verify:  CPU core | CPU pkg+dram | FPGA fabric | FPGA card | FPGA host pkg+dram | FPGA full system")
for r in exp:
    k = r["key"]
    if (k, "P") in cw and (k, "V") in cw and (k, "P") in fw and (k, "V") in fw:
        print("  %-22s %5.1f / %5.1f | %5.1f / %5.1f | %5.2f / %5.2f | %4.1f / %4.1f | %4.1f / %4.1f | %4.1f / %4.1f" % (r["label"],
              cw[(k, "P")][0], cw[(k, "V")][0], cw[(k, "P")][1], cw[(k, "V")][1], fw[(k, "P")][0], fw[(k, "V")][0],
              fw[(k, "P")][2], fw[(k, "V")][2], fw[(k, "P")][3], fw[(k, "V")][3], fw[(k, "P")][1], fw[(k, "V")][1]))
os.makedirs(R, exist_ok=True)
with open(os.path.join(R, "energy.csv"), "w", newline="") as fh: csv.writer(fh).writerows(out)
with open(os.path.join(R, "tab_energy.tex"), "w") as fh:
    for o in out[1:]:
        if "" in o: continue
        v = list(map(float, o[1:])); fmt = lambda x: ("%.2f" if x >= 1 else "%.3f") % x
        fh.write(o[0] + "\n" + "".join("& %s & %s & $%.1f\\times$\n" % (fmt(v[i]), fmt(v[i + 1]), v[i + 2]) for i in (0, 3, 6, 9)).rstrip("\n") + " \\\\\n")
for n in notes: print("NOTE " + n)
if worst: print("\nlargest deviation of a gain from the paper's: %.1f%%  (expected: fabric within ~10%%; full system within ~15%%, "
                "the host's power under the FPGA varies from run to run)" % worst)
print("wrote results/E2/energy.csv and results/E2/tab_energy.tex")
