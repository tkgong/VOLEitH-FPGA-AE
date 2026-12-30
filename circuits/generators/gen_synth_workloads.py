#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The VOLE-ocity Authors

import random, sys, pathlib

out = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else "testvector")
random.seed(20260906)

def emit(name, npriv, body):
    d = out / name; d.mkdir(parents=True, exist_ok=True)
    with (d / f"{name}.sieve").open("w") as c:
        c.write("version 2.2.0;\ncircuit;\n@type field 2;\n@begin\n")
        c.write(f"$0 ... ${npriv-1} <- @private(0);\n")
        body(c, npriv)
        c.write("@end\n")
    with (d / f"{name}_conv_private.sieve").open("w") as p:
        p.write("version 2.2.0;\nprivate_input;\n@type field 2;\n@begin\n")
        for _ in range(npriv):
            p.write(f"    <{random.randint(0,1)}>;\n")
        p.write("@end\n")
    print(f"wrote {d}/{name}.sieve (+_conv_private)")

NPRIV_A, M_A = 8000, 6064
def body_a(c, npriv):
    w = npriv
    ands = []
    for i in range(M_A):
        a, b = i, npriv - 1 - i
        c.write(f"${w} <- @mul(0: ${a}, ${b})" + ";\n"); ands.append(w); w += 1
    acc = ands[-1]
    for i in range(M_A - 2, -1, -1):
        c.write(f"${w} <- @add(0: ${acc}, ${ands[i]})" + ";\n"); acc = w; w += 1
    for i in range(2 * M_A, npriv - 1):
        c.write(f"${w} <- @add(0: ${acc}, ${i})" + ";\n"); acc = w; w += 1

NPRIV_B, M_B = 4096, 50416
def body_b(c, npriv):
    w = npriv
    recent = list(range(npriv - 64, npriv))
    for i in range(M_B):
        x1, x2 = recent[-1], recent[-17]
        y1, y2 = recent[-2], recent[-33]
        c.write(f"${w} <- @add(0: ${x1}, ${x2})" + ";\n"); a = w; w += 1
        c.write(f"${w} <- @add(0: ${y1}, ${y2})" + ";\n"); b = w; w += 1
        c.write(f"${w} <- @mul(0: ${a}, ${b})" + ";\n")
        recent.append(w); recent.pop(0); w += 1

emit("spillstorm", NPRIV_A, body_a)
emit("bigflat",   NPRIV_B, body_b)
