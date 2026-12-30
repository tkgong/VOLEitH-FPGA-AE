#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The VOLE-ocity Authors

import sys

M, NPRIV = 16000, 512
W = int(sys.argv[1]); out = sys.argv[2]
assert M % W == 0

gates = []
w = NPRIV
chain = [0]
acc = None
for b0 in range(0, M, W):
    for i in range(2 * b0, 2 * (b0 + W)):
        rhs = (i % (NPRIV - 1)) + 1
        if acc is not None and i == 2 * b0:
            rhs = acc
        gates.append((w, "add", chain[-1], rhs)); chain.append(w); w += 1
    ands = {}
    for i in range(b0, b0 + W):
        gates.append((w, "mul", chain[2 * i + 1], chain[2 * i + 2])); ands[i] = w; w += 1
    order = list(range(b0 + W - 1, b0 - 1, -1))
    if acc is None:
        acc = ands[order[0]]; order = order[1:]
    for i in order:
        gates.append((w, "add", acc, ands[i])); acc = w; w += 1

with open(out, "w") as c:
    c.write("version 2.2.0;\ncircuit;\n@type field 2;\n@begin\n")
    c.write(f"$0 ... ${NPRIV-1} <- @private(0);\n")
    for (o, op, a, b) in gates:
        c.write(f"${o} <- @{op}(0: ${a}, ${b});\n")
    c.write("@end\n")

last = {}
for k, (o, op, a, b) in enumerate(gates):
    last[a] = k; last[b] = k
live = sum(1 for p in range(NPRIV) if p in last); peak = live
for k, (o, op, a, b) in enumerate(gates):
    live += 1 if o in last else 0
    peak = max(peak, live)
    for x in {a, b}:
        if last[x] == k: live -= 1
depth = {}
for (o, op, a, b) in gates:
    depth[o] = 1 + max(depth.get(a, 0), depth.get(b, 0))
n_and = sum(1 for g in gates if g[1] == "mul")
print(f"W={W} blocks={M//W} and={n_and} xor={len(gates)-n_and} priv={NPRIV} "
      f"file_order_peak_live={peak} critical_path={max(depth.values())}")
