#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The VOLE-ocity Authors

import sys, math, os, re
AE = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
R = os.path.join(AE, "results", "E4")

def stats(v):
    n = len(v); m = sum(v) / n
    return n, m, math.sqrt(sum((x - m) ** 2 for x in v) / (n - 1))

ok = True
for c in sys.argv[1:] or ["aes256", "sha256", "merkle2", "lw8k"]:
    print("== %s" % c)
    for f in ("rand", "alt", "fault1", "fault2"):
        p = os.path.join(R, "%s.%s.log" % (c, f))
        m = re.search(r"different witness: (\d+) \| MISMATCHING PROOFS: (\d+) of (\d+)", open(p, errors="replace").read()) if os.path.exists(p) else None
        if not m: print("  %-6s: no result (%s)" % (f, p)); ok = False; continue
        diff, mis, n = map(int, m.groups())
        good = (mis == 0) if f in ("rand", "alt") else (mis == diff and diff > 0)
        want = "expected 0" if f in ("rand", "alt") else "expected %d = every proof whose predecessor had a different witness, no other" % diff
        print("  %-6s: %4d mismatching of %4d proofs (%d had a predecessor with a different witness) -- %s -> %s" % (f, mis, n, diff, want, "OK" if good else "UNEXPECTED"))
        ok &= good
    p = os.path.join(R, c + ".rand.csv")
    if not os.path.exists(p): continue
    rows = [l.strip().split(",") for l in open(p)]
    rows = [(int(a), int(b), int(d), float(e)) for a, b, d, e in rows][50:-1]
    med = sorted(r[3] for r in rows)[len(rows) // 2]
    kept = [r for r in rows if r[3] < med * 1.10]
    print("  timing: %d iterations, %d kept (%.2f%% above median+10%% dropped)" % (len(rows), len(kept), 100.0 * (len(rows) - len(kept)) / len(rows)))
    for label, col in (("witness of proof i", 1), ("witness of proof i+1", 2)):
        g = {}
        for r in kept: g.setdefault(r[col], []).append(r[3])
        res = {k: stats(v) for k, v in sorted(g.items())}
        print("    by %-21s: " % label + "  ".join("w%d %.4f ms (n=%d)" % (k, m, n) for k, (n, m, sd) in res.items()))
        worst = (0, None)
        for a in res:
            for b in res:
                if a < b:
                    na, ma, sa = res[a]; nb, mb, sb = res[b]
                    se = math.sqrt(sa * sa / na + sb * sb / nb); t = abs(ma - mb) / se
                    if t >= worst[0]: worst = (t, (a, b, ma - mb, 1.96 * se))
        a, b, d, ci = worst[1]
        print("       largest pairwise difference: w%d vs w%d = %+.2f us (95%% CI +-%.2f us, |t| = %.2f) -> %s"
              % (a, b, 1000 * d, 1000 * ci, worst[0], "not significant" if worst[0] < 2.6 else "significant at this sample size"))
print("\nisolation verdict: %s" % ("all runs as expected" if ok else "SEE LINES MARKED UNEXPECTED"))
print("timing: the paper's run showed pairwise differences of at most 1.76 +- 1.66 us on periods of 0.75-1.75 ms; with 24 comparisons per\n"
      "circuit set, one |t| above 2 is expected by chance.  This is a wall-clock test on a general-purpose host, not a cycle-exact one.")
