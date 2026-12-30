#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The VOLE-ocity Authors
import csv, os, re

AE = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CIRCUITS = [("aes256", "AES-256"), ("spillhell", "Synthetic C"), ("sha256", "SHA-256"), ("sha3", "Keccak-f"),
            ("merkle2", "Merkle 2")]
COSIM = [os.path.join(AE, "results/noboard/cosim"), os.path.join(AE, "experiments/noboard/cosim")]
SINGLE = os.path.join(AE, "reference_results/noboard/single")
PIPE = os.path.join(AE, "reference_results/E1/logs")
CALIB = "sha256"
STAGES = {"prover": ("ggm", "conv", "hash", "pass1", "pass2"), "verifier": ("mode6", "hash", "pass4", "pass5")}


def clock_khz():
    m = re.search(r"freqHz=(\d+):ge", open(os.path.join(AE, "fpga/build/link_prover.cfg")).read())
    return int(m.group(1)) / 1000.0


def transactions(role, kernel, c):
    for d in COSIM:
        p = os.path.join(d, "%s_%s_%s.transactions.rpt" % (role, kernel, c))
        if os.path.exists(p):
            return [int(x) for x in re.findall(r"transaction\s+\d+:\s+(\d+)", open(p).read())]
    return None


def cycles(role, c):
    ch, ge = transactions(role, "commit", c), transactions(role, "ge", c)
    if role == "prover":
        if not ch or not ge or len(ch) < 6 or len(ge) < 2:
            return None
        m4, m2, m3 = max(ch[0], ch[1]), max(ch[2], ch[4]), max(ch[3], ch[5])
        return {"ggm": m4 - m2, "conv": m2, "hash": m3, "pass1": ge[0], "pass2": ge[1]}
    if not ch or not ge or len(ch) < 8 or len(ge) < 2:
        return None
    return {"mode6": max(ch[2], ch[3]), "hash": max(ch[5], ch[7]), "pass4": ge[0], "pass5": ge[1]}


def grab(path, pats):
    if not os.path.exists(path):
        return None
    t = open(path, errors="replace").read()
    out = {}
    for k, pat in pats.items():
        m = re.search(pat, t)
        if not m:
            return None
        out[k] = float(m.group(1))
    return out


def board(role, c):
    if role == "prover":
        return grab(os.path.join(SINGLE, c + ".P.log"), {
            "ggm": r"GGM\+coms \(mode0[^:]*:\s*([\d.]+) ms", "conv": r"Convert\s+\(mode2[^:]*:\s*([\d.]+) ms",
            "hash": r"VOLEHash \(mode3[^:]*:\s*([\d.]+) ms", "pass1": r"GateEval pass1[^:]*:\s*([\d.]+) ms",
            "pass2": r"GateEval pass2[^:]*:\s*([\d.]+) ms",
            "x_coms": r"pcie-d2h coms[^:]*:\s*([\d.]+) ms", "x_corr": r"pcie-d2h u0\+corrections[^:]*:\s*([\d.]+) ms",
            "x_vt": r"pcie-d2h vt\+ut\+u[^:]*:\s*([\d.]+) ms",
            "h_com": r"host\s+h_com fold\s*:\s*([\d.]+) ms", "chall1": r"host\s+chall1[^:]*:\s*([\d.]+) ms",
            "chi": r"host\s+chi round[^:]*:\s*([\d.]+) ms",
            "masks": r"proof tail per proof: masks ([\d.]+) ms", "tail": r"chall3/opening ([\d.]+) ms"})
    a = grab(os.path.join(SINGLE, c + ".V.log"), {
        "mode6": r"GGM Reconstruction \+ Convert \(mode6[^:]*:\s*([\d.]+) ms",
        "hash": r"VOLE Hash check \(mode 3[^:]*:\s*([\d.]+) ms",
        "pass4": r"GateEval pass4[^:]*:\s*([\d.]+) ms", "pass5": r"GateEval pass5[^:]*:\s*([\d.]+) ms",
        "decide": r"decision per proof[^:]*:\s*([\d.]+) ms"})
    b = grab(os.path.join(PIPE, "paper_%s.V1.log" % c), {
        "f1": r"chall1' \(incl[^)]*\) ([\d.]+) \|", "q": r"q\* under mode3 ([\d.]+) \|", "f2": r"h_V'\+chi' ([\d.]+) ms"})
    if a is None or b is None:
        return None
    a.update(b)
    return a


def period(role, k, b, o):
    t = {s: k[s] + o[s] for s in k}
    if role == "prover":
        a = max(t["ggm"], b["chall1"] + b["x_corr"])
        h = max(t["hash"], b["h_com"] + b["x_coms"])
        c = b["chi"] + b["x_vt"]
        w1 = max(0.0, t["pass1"] - (a + h + c))
        p2 = max(t["pass2"], b["masks"])
        wc = max(0.0, t["conv"] - (c + w1 + p2 + b["tail"]))
        return a + h + c + w1 + p2 + b["tail"] + wc
    w6 = max(0.0, t["mode6"] - b["f2"])
    wg = max(0.0, t["pass4"] + t["pass5"] - (w6 + b["f1"])) + b["decide"]
    w3 = max(0.0, t["hash"] - (wg + b["q"]))
    return w6 + b["f1"] + wg + b["q"] + w3 + b["f2"]


def kernels_only(role, k):
    if role == "prover":
        return max(k["conv"] + k["ggm"] + k["hash"], k["pass1"] + k["pass2"])
    return max(k["mode6"] + k["hash"], k["pass4"] + k["pass5"])


def report(role, khz, ref):
    st = STAGES[role]
    col = "fpga_prove_ms" if role == "prover" else "fpga_verify_ms"
    cpucol = "cpu_prove_ms" if role == "prover" else "cpu_verify_ms"
    data = {}
    for c, _ in CIRCUITS:
        cyc, b = cycles(role, c), board(role, c)
        if cyc and b:
            data[c] = (cyc, {s: v / khz for s, v in cyc.items()}, b)
    print("\n==== %s ====" % role.upper())
    print("per stage: co-simulation against the board (one %s at a time, time around the kernel launch)"
          % ("proof" if role == "prover" else "verification"))
    print("%-12s %-7s %10s %9s %9s %12s" % ("circuit", "stage", "cycles", "est. ms", "board ms", "board - est."))
    for c, name in CIRCUITS:
        if c in data:
            cyc, k, b = data[c]
            for s in st:
                print("%-12s %-7s %10d %9.3f %9.3f %+9.3f ms" % (name, s, cyc[s], k[s], b[s], b[s] - k[s]))
    if CALIB in data:
        _, k, b = data[CALIB]
        o = {s: b[s] - k[s] for s in st}
        print("launch overhead of each stage (XRT, PCIe) = board - estimate on %s: %s"
              % (CALIB, ", ".join("%s %+.3f ms" % (s, o[s]) for s in st)))
    else:
        o = {s: 0.0 for s in st}
        print("no co-simulation or board log for %s: no launch overhead is added" % CALIB)
    print("\npipelined period per %s" % ("proof" if role == "prover" else "verification"))
    print("%-12s %12s %8s %10s %8s %9s   %s" % ("circuit", "kernels only", "error", "estimate", "error", "board ms",
                                              "speedup over the CPU: estimate (measured)"))
    e1, e2 = [], []
    for c, name in CIRCUITS:
        bp, cpu = float(ref[name][col]), float(ref[name][cpucol])
        if c not in data:
            print("%-12s %12s %8s %10s %8s %9.3f   (cosim.sh %s commit %s; cosim.sh %s ge %s)"
                  % (name, "-", "-", "-", "-", bp, role, c, role, c))
            continue
        _, k, b = data[c]
        ko, pe = kernels_only(role, k), period(role, k, b, o)
        e1.append(100.0 * (ko - bp) / bp)
        e2.append(100.0 * (pe - bp) / bp)
        print("%-12s %12.3f %+7.1f%% %10.3f %+7.1f%% %9.3f   %.1fx (%.1fx)" % (name, ko, e1[-1], pe, e2[-1], bp, cpu / pe, cpu / bp))
    if e2:
        print("error against the board over %d circuits: kernels only %+.1f%% to %+.1f%%; estimate %+.1f%% to %+.1f%%"
              % (len(e2), min(e1), max(e1), min(e2), max(e2)))


def main():
    khz = clock_khz()
    ref = {}
    with open(os.path.join(AE, "reference_results/E1/fig7.csv")) as f:
        for r in csv.DictReader(f):
            ref[r["circuit"]] = r
    print("kernel clock %.0f MHz (fpga/build/link_prover.cfg; met after routing, fpga/reports/timing_summary_final.rpt)" % (khz / 1000))
    print("FPGA time of a stage = cycles of the RTL co-simulation / clock frequency")
    report("prover", khz, ref)
    report("verifier", khz, ref)
    print("\nkernels only = occupancy of the busiest compute units per proof: the larger of the commit units")
    print("               (prover: Convert + GGM + VOLEHash; verifier: reconstruction + VOLEHash) and GateEval (both passes)")
    print("estimate     = the main loop of the pipelined host (fpga/host/host_*_pipe_full.cpp) replayed with the")
    print("               co-simulated kernel times, the host steps and the launch overheads above")
    print("CPU times, board times and host steps: reference_results/ (the evaluation machine)")


main()
