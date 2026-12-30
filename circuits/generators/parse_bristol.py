#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The VOLE-ocity Authors

from __future__ import annotations

import argparse
from pathlib import Path

from parse_sieve import Gate, ParsedCircuit, WireRange


def parse_bristol(path: Path) -> ParsedCircuit:
    gates: list[Gate] = []
    add_count = 0
    addc_count = 0
    mul_count = 0
    max_wire = -1

    with path.open("r", encoding="utf-8") as f:
        header = f.readline().split()
        num_gates = int(header[0])
        num_wires = int(header[1])

        in_spec = f.readline().split()
        n_inputs = int(in_spec[0])
        in_bits = [int(x) for x in in_spec[1:1 + n_inputs]]

        out_spec = f.readline().split()
        n_outputs = int(out_spec[0])
        out_bits = [int(x) for x in out_spec[1:1 + n_outputs]]

        total_in = sum(in_bits)
        total_out = sum(out_bits)
        max_wire = num_wires - 1

        for line_no, raw in enumerate(f, start=4):
            line = raw.strip()
            if not line:
                continue
            parts = line.split()
            n_in = int(parts[0])
            n_out = int(parts[1])
            wires = parts[2:2 + n_in + n_out]
            op = parts[2 + n_in + n_out].upper()

            if op == "XOR":
                in0, in1, out = int(wires[0]), int(wires[1]), int(wires[2])
                gates.append(Gate("xor", out, in0, in1, line=line_no))
                add_count += 1
            elif op == "AND":
                in0, in1, out = int(wires[0]), int(wires[1]), int(wires[2])
                gates.append(Gate("and", out, in0, in1, line=line_no))
                mul_count += 1
            elif op in ("INV", "NOT"):
                in0, out = int(wires[0]), int(wires[1])
                gates.append(Gate("xorc", out, in0, -1, const=1, line=line_no))
                addc_count += 1
            elif op in ("EQW",):
                in0, out = int(wires[0]), int(wires[1])
                gates.append(Gate("xorc", out, in0, -1, const=0, line=line_no))
                addc_count += 1
            else:
                raise ValueError(f"unsupported Bristol op {op!r} at line {line_no}")

    private_inputs = [WireRange(0, total_in - 1, 0, 2)]
    outputs = [WireRange(num_wires - total_out, num_wires - 1, 0, 3)]

    return ParsedCircuit(
        path=str(path),
        gates=gates,
        private_inputs=private_inputs,
        outputs=outputs,
        max_wire=max_wire,
        add_count=add_count,
        addc_count=addc_count,
        mul_count=mul_count,
    )


def main() -> int:
    parser = argparse.ArgumentParser(description="Parse a Bristol-fashion circuit")
    parser.add_argument("circuit", type=Path)
    args = parser.parse_args()
    c = parse_bristol(args.circuit)
    print(f"circuit       = {c.path}")
    print(f"gates_total   = {len(c.gates)}")
    print(f"xor/and       = {c.add_count} / {c.mul_count}")
    print(f"inv(xorc)     = {c.addc_count}")
    print(f"input_bits    = {sum(r.count for r in c.private_inputs)}")
    print(f"output_bits   = {sum(r.count for r in c.outputs)}")
    print(f"max_wire      = {c.max_wire}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
