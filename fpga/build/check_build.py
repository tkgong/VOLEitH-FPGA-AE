#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The VOLE-ocity Authors

import os, re, sys
NEW, REF = sys.argv[1], sys.argv[2]
KCLK, HBM = "clk_out1_ulp_clk_wiz_0", "hbm_aclk"

def rd(d, f):
    p = os.path.join(d, f)
    return open(p, errors="replace").read() if os.path.exists(p) else ""

def timing(d):
    freq, intra, sec = {}, {}, None
    for l in rd(d, "timing_summary_final.rpt").splitlines():
        if l.startswith("| Clock Summary"): sec = "c"; continue
        if l.startswith("| Intra Clock Table"): sec = "i"; continue
        if l.startswith("| Inter Clock Table"): sec = None
        if sec == "c":
            m = re.match(r"\s*(\S+)\s+\{[^}]*\}\s+([0-9.]+)\s+([0-9.]+)", l)
            if m: freq[m.group(1)] = float(m.group(3))
        elif sec == "i":
            m = re.match(r"\s*(\S+)\s+(-?[0-9.]+)\s+(-?[0-9.]+)\s+(\d+)\s+(\d+)\s", l)
            if m: intra[m.group(1)] = (float(m.group(2)), float(m.group(3)), int(m.group(4)))
    return freq, intra

def hbm_mhz(d):
    m = re.search(r"Name:\s+hbm_aclk\s+Index:\s+\d+\s+Type:\s+SYSTEM\s+Frequency:\s+(\d+) MHz", rd(d, "xclbin.info"))
    return int(m.group(1)) if m else None

def util(d):
    u = {}
    for l in rd(d, "impl_1_kernel_util_routed.rpt").splitlines():
        m = re.match(r"\|\s+(\S[^|]*?)\s+\|" + r"\s*(\d+) \[\s*([0-9.]+)%\] \|" * 6, l)
        if m and m.group(1) in ("CH0", "CH1", "ge"): u[m.group(1)] = [int(m.group(i)) for i in (2, 6, 8, 10)]
    t = {}
    for l in rd(d, "impl_1_full_util_routed.rpt").splitlines():
        m = re.match(r"\|\s+(CLB LUTs|CLB Registers|Block RAM Tile|URAM)\s+\|\s*([0-9.]+) \|", l)
        if m and m.group(1) not in t: t[m.group(1)] = float(m.group(2))
    if len(t) == 4: u["device (with shell)"] = [t["CLB LUTs"], t["CLB Registers"], t["Block RAM Tile"], t["URAM"]]
    return u

fn, tn = timing(NEW); fr, tr = timing(REF); hn, hr = hbm_mhz(NEW), hbm_mhz(REF); un, ur = util(NEW), util(REF)
ok = True
print("---- clocks                              this build                             shipped build")
def clk(name, c):
    def one(f, t):
        return "%6.1f MHz  WNS %+.3f ns  %4d failing" % (f[c], t[c][0], t[c][2]) if c in f and c in t else "%-36s" % "(no timing summary)"
    print("  %-34s %s      %s" % (name, one(fn, tn), one(fr, tr)))
clk("kernel clock (CH0, CH1, ge)", KCLK)
clk("hbm_aclk as constrained", HBM)
print("  %-34s %-36s      %s" % ("hbm_aclk written to the xclbin", "%s MHz" % hn if hn else "?", "%s MHz" % hr if hr else "?"))
if KCLK in tn:
    if tn[KCLK][0] >= 0: print("[ok] the kernel clock meets timing at %.0f MHz" % fn[KCLK])
    else: ok = False; print("[FAIL] the kernel clock misses timing: WNS %+.3f ns, %d endpoints" % (tn[KCLK][0], tn[KCLK][2]))
    if HBM in tn and tn[HBM][0] < 0:
        print("     hbm_aclk misses its 450 MHz constraint; this clock is scalable, v++ lowered it to %s MHz (shipped build: %s MHz)" % (hn, hr))
else: print("[note] no timing summary for the new build")

print("\n---- utilization (post-route)            this build                            shipped build                 difference")
print("  %-20s %9s %10s %7s %5s   %9s %10s %7s %5s   %7s %7s" % ("", "LUT", "FF", "BRAM", "URAM", "LUT", "FF", "BRAM", "URAM", "LUT", "FF"))
fmt = lambda v: "{:,}".format(int(v)) if float(v) == int(v) else "{:,.1f}".format(v)
worst = 0.0; same_mem = True
for k in ("CH0", "CH1", "ge", "device (with shell)"):
    if k not in un or k not in ur: print("  %-20s (missing)" % k); continue
    a, b = un[k], ur[k]; d = [100.0 * (x - y) / y if y else 0.0 for x, y in zip(a, b)]
    worst = max(worst, abs(d[0]), abs(d[1])); same_mem = same_mem and a[2] == b[2] and a[3] == b[3]
    print("  %-20s %9s %10s %7s %5s   %9s %10s %7s %5s   %+6.2f%% %+6.2f%%" % ((k,) + tuple(fmt(x) for x in a) + tuple(fmt(x) for x in b) + (d[0], d[1])))
if un and ur:
    if worst == 0 and same_mem: print("[ok] utilization identical to the shipped build")
    elif worst <= 1.0 and same_mem: print("[ok] LUT and FF within %.2f%% of the shipped build, BRAM and URAM identical" % worst)
    else: print("[differs] LUT/FF differ by up to %.2f%% from the shipped build%s" % (worst, "" if same_mem else "; BRAM or URAM differ"))
sys.exit(0 if ok else 1)
