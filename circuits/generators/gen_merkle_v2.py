#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The VOLE-ocity Authors

import sys, random, pathlib

def parse_bristol(path):
    toks = open(path).read().split()
    i = 0
    ngates, nwires = int(toks[i]), int(toks[i+1]); i += 2
    nin = int(toks[i]); i += 1
    in_sizes = [int(toks[i+k]) for k in range(nin)]; i += nin
    nout = int(toks[i]); i += 1
    out_sizes = [int(toks[i+k]) for k in range(nout)]; i += nout
    gates = []
    while i < len(toks):
        n_in, n_out = int(toks[i]), int(toks[i+1]); i += 2
        ins = [int(toks[i+k]) for k in range(n_in)]; i += n_in
        outs = [int(toks[i+k]) for k in range(n_out)]; i += n_out
        op = toks[i]; i += 1
        gates.append((op, ins, outs[0]))
    assert len(gates) == ngates
    return in_sizes, out_sizes, nwires, gates

def eval_bristol(nwires, gates, in_bits):
    w = [0]*nwires
    w[:len(in_bits)] = in_bits
    for op, ins, out in gates:
        if   op == "XOR": w[out] = w[ins[0]] ^ w[ins[1]]
        elif op == "AND": w[out] = w[ins[0]] & w[ins[1]]
        elif op in ("INV", "NOT"): w[out] = 1 ^ w[ins[0]]
        elif op in ("EQW",): w[out] = w[ins[0]]
        else: raise SystemExit(f"unhandled Bristol op {op}")
    return w

def main():
    depth = int(sys.argv[1]); outdir = pathlib.Path(sys.argv[2])
    bristol = sys.argv[sys.argv.index("--bristol")+1] if "--bristol" in sys.argv else \
        str(pathlib.Path(__file__).resolve().parents[2] / "baseline/edge/bristol-fashion/circuits/sha256.txt")
    in_sizes, out_sizes, nwires, gates = parse_bristol(bristol)
    assert in_sizes == [512, 256] and out_sizes == [256], (in_sizes, out_sizes)
    MSG, CHAIN, OUT0 = 512, 256, nwires - 256

    rng = random.Random(0x4d45524b)
    leaf = [rng.randint(0, 1) for _ in range(256)]
    sibs = [[rng.randint(0, 1) for _ in range(256)] for _ in range(depth)]
    idx  = [rng.randint(0, 1) for _ in range(depth)]
    IVW = [0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,
           0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19]
    iv = [(wd >> (31-b)) & 1 for wd in IVW for b in range(32)]

    privates = leaf + iv + [b for i in range(depth) for b in (sibs[i] + [idx[i]])]
    P = len(privates)

    lines = ["version 2.2.0;", "circuit;", "@type field 2;", "", "@begin",
             "$0 ... $511 <- @private(0);"]
    nxt = 512
    def fresh():
        nonlocal nxt; v = nxt; nxt += 1; return v
    W_leaf = list(range(0, 256))
    W_sib  = [None] * depth
    W_idx  = [None] * depth
    W_iv   = list(range(256, 512))

    def emit(op, a, b, o):
        if op == "add":  lines.append(f"${o} <- @add(0: ${a}, ${b});")
        elif op == "mul": lines.append(f"${o} <- @mul(0: ${a}, ${b});")
        elif op == "not": lines.append(f"${o} <- @addc(0: ${a}, <1>);")
        elif op == "cpy": lines.append(f"${o} <- @addc(0: ${a}, <0>);")

    n_and = 0
    cur = W_leaf
    for lv in range(depth):
        base = nxt; nxt += 257
        lines.append(f"${base} ... ${base+256} <- @private(0);")
        W_sib[lv] = list(range(base, base + 256)); W_idx[lv] = base + 256
        L, R = [], []
        for j in range(256):
            x = fresh(); emit("add", cur[j], W_sib[lv][j], x)
            t = fresh(); emit("mul", W_idx[lv], x, t); n_and += 1
            l = fresh(); emit("add", cur[j], t, l)
            r = fresh(); emit("add", W_sib[lv][j], t, r)
            L.append(l); R.append(r)
        wmap = {}
        for j in range(512): wmap[j] = (L + R)[j]
        for j in range(256): wmap[MSG + j] = W_iv[j]
        for op, ins, out in gates:
            o = fresh(); wmap[out] = o
            if   op == "XOR": emit("add", wmap[ins[0]], wmap[ins[1]], o);
            elif op == "AND": emit("mul", wmap[ins[0]], wmap[ins[1]], o); n_and += 1
            elif op in ("INV", "NOT"): emit("not", wmap[ins[0]], None, o)
            elif op == "EQW": emit("cpy", wmap[ins[0]], None, o)
            else: raise SystemExit(f"op {op}")
        cur = [wmap[OUT0 + j] for j in range(256)]
    pad = int(sys.argv[sys.argv.index("--pad")+1]) if "--pad" in sys.argv else 0
    for _ in range(pad):
        o = fresh(); emit("mul", cur[0], cur[0], o); n_and += 1
    lines.append("@end")

    cur_b = leaf
    for lv in range(depth):
        t = [idx[lv] & (cur_b[j] ^ sibs[lv][j]) for j in range(256)]
        l = [cur_b[j] ^ t[j] for j in range(256)]
        r = [sibs[lv][j] ^ t[j] for j in range(256)]
        w = eval_bristol(nwires, gates, l + r + iv)
        cur_b = [w[OUT0 + j] for j in range(256)]
    root_hex = "".join(f"{sum(cur_b[i*8+k]<<(7-k) for k in range(8)):02x}" for i in range(32))

    outdir.mkdir(parents=True, exist_ok=True)
    name = f"merkle{depth}"
    (outdir / f"{name}.sieve").write_text("\n".join(lines) + "\n")
    pl = ["version 2.2.0;", "private_input;", "@type field 2;", "", "@begin"]
    pl += [f"<{b}>;" for b in privates]
    pl.append("@end")
    (outdir / f"{name}_conv_private.sieve").write_text("\n".join(pl) + "\n")

    l_total = P + n_and
    print(f"wrote {outdir}/{name}.sieve (+_conv_private): depth={depth} "
          f"privates={P} ANDs={n_and} l={l_total} l_hat={l_total+272} "
          f"chunks={(l_total+272+511)>>9} root={root_hex}")
    if (l_total + 272) % 64 == 0: raise SystemExit("ERR l_hat%64==0 -- rerun with --pad 1")
    if ((l_total + 272 + 511) >> 9) > 255: print("  NOTE chunks>255 -- generator guard bypassed, verifying empirically")

if __name__ == "__main__":
    main()
