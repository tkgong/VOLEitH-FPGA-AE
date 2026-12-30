#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The VOLE-ocity Authors

import random, sys, pathlib

out = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else ".")
random.seed(7)
M, NPRIV = 12000, 64

with (out / "spilltest.sieve").open("w") as c:
    c.write("version 2.2.0;\ncircuit;\n@type field 2;\n@begin\n")
    c.write(f"$0 ... ${NPRIV-1} <- @private(0);\n")
    w = NPRIV
    chain = [0]
    for i in range(2 * M):
        c.write(f"${w} <- @add(0: ${chain[-1]}, ${(i % (NPRIV-1)) + 1});\n")
        chain.append(w); w += 1
    ands = []
    for i in range(M):
        c.write(f"${w} <- @mul(0: ${chain[2*i+1]}, ${chain[2*i+2]});\n")
        ands.append(w); w += 1
    acc = ands[M-1]
    for i in range(M - 2, -1, -1):
        c.write(f"${w} <- @add(0: ${acc}, ${ands[i]});\n")
        acc = w; w += 1
    c.write("@end\n")

with (out / "spilltest_private.sieve").open("w") as p:
    p.write("version 2.2.0;\nprivate_input;\n@type field 2;\n@begin\n")
    for _ in range(NPRIV):
        p.write(f"    <{random.randint(0,1)}>;\n")
    p.write("@end\n")

print(f"wrote {out}/spilltest.sieve (+_private): {M} ANDs, {NPRIV} privates")
