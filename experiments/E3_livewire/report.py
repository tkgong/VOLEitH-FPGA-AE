#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The VOLE-ocity Authors

import os, re, csv
AE = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
R = os.path.join(AE, "results", "E3")
UNIT = {"ns": 1e-6, "us": 1e-3, "µs": 1e-3, "ms": 1.0, "s": 1e3}
def grab(path, pat, cast=float):
    if not os.path.exists(path): return None
    m = re.findall(pat, open(path, errors="replace").read())
    return cast(m[-1]) if m else None
cpu = {}
p = os.path.join(R, "cpu_raw.log")
if os.path.exists(p):
    for m in re.finditer(r"^(\w+)\s+time:\s+\[\S+ \S+ ([0-9.]+) (\S+) \S+ \S+\]", open(p, errors="replace").read(), re.M):
        cpu[m.group(1)] = float(m.group(2)) * UNIT.get(m.group(3), 1.0)
status = {}
p = os.path.join(R, "board.txt")
if os.path.exists(p):
    for l in open(p):
        f = l.split()
        if len(f) == 5: status[(f[1], f[2])] = (f[3], f[4])
exp = list(csv.DictReader(open(os.path.join(AE, "experiments", "E3_livewire", "expected.csv"))))
f3 = lambda x: "-" if x is None else "%.3f" % x
print("%-6s %6s | %6s %7s | %-17s | %-15s | %-17s | %-17s | %9s | %s" % ("", "live", "spills", "bundles", "GateEval pass 1 ms", "latency ms", "period P ms", "period V ms", "wait p1", "CPU P / V ms -> speedup"))
print("%-6s %6s | %6s %7s | %-17s | %-15s | %-17s | %-17s | %9s |" % ("", "wires", "", "", "meas (ref)", "meas (ref)", "meas (ref)", "meas (ref)", "ms"))
out = [["circuit", "live_wires", "spills", "bundles", "pass1_ms", "latency_ms", "period_p_ms", "period_v_ms", "wait_pass1_ms", "cpu_p_ms", "cpu_v_ms"]]
base = None; allpass = True
for e in exp:
    c = e["circuit"]; L = os.path.join(R, "logs", c)
    sl = os.path.join(AE, "circuits", "livewire", c, "sched.log")
    spills = grab(sl, r"spills=(\d+)", int); bundles = grab(sl, r"bundles +=\s*(\d+)", int)
    med = lambda v: sorted(v)[len(v) // 2] if v else None
    p1 = med([x for x in (grab(L + ".single%d.log" % k, r"GateEval pass1[^:]*:\s+([0-9.]+) ms") for k in (1, 2, 3)) if x])
    lat = med([x for x in (grab(L + ".single%d.log" % k, r"TOTAL prover latency\s*:\s+([0-9.]+) ms") for k in (1, 2, 3)) if x])
    pp = grab(L + ".P.log", r"->\s+([0-9.]+) ms/proof"); pv = grab(L + ".V.log", r"->\s+([0-9.]+) ms/proof")
    w1 = grab(L + ".P.log", r"wait pass1 ([0-9.]+)")
    for k in ("S1", "S2", "S3", "P", "V"):
        if (c, k) in status and status[(c, k)][1] != "PASS": allpass = False
    cp, cv = cpu.get(c + "_prove"), cpu.get(c + "_verify")
    sp = "%s / %s -> %s / %s" % (f3(cp), f3(cv), "%.1fx" % (cp / pp) if cp and pp else "-", "%.1fx" % (cv / pv) if cv and pv else "-")
    print("%-6s %6s | %6s %7s | %6s (%5s)     | %5s (%4s)    | %6s (%5s)    | %6s (%5s)    | %9s | %s" % (c, e["live_wires"],
          spills, bundles, f3(p1), e["pass1_ms"], f3(lat), e["latency_ms"], f3(pp), e["period_p_ms"], f3(pv), e["period_v_ms"], f3(w1), sp))
    out.append([c, e["live_wires"], spills, bundles, f3(p1), f3(lat), f3(pp), f3(pv), f3(w1), f3(cp), f3(cv)])
    if base is None and p1: base = p1
    last = p1
os.makedirs(R, exist_ok=True)
with open(os.path.join(R, "livewire.csv"), "w", newline="") as fh: csv.writer(fh).writerows(out)
print("\nwrote results/E3/livewire.csv")
if base and last: print("GateEval pass 1 at 32K live wires vs 1K: +%.0f%% (reference: +65%%; single runs range from +56%% to +70%%).  No spill below 2,048 values held; the pipelined period\n"
                        "moves less than pass 1 because pass 1 runs underneath the commit side (column `wait p1` = what is not hidden)." % (100 * (last - base) / base))
if status and not allpass: print("WARNING: a board run did not PASS -- see results/E3/logs")
