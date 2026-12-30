#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The VOLE-ocity Authors

from __future__ import annotations

import argparse
import json
import re
from dataclasses import asdict, dataclass
from pathlib import Path
from typing import Iterable


PRIVATE_RE = re.compile(r"^\$(\d+)\s+\.\.\.\s+\$(\d+)\s+<-\s+@private\((\d+)\);")
PRIVATE1_RE = re.compile(r"^\$(\d+)\s+<-\s+@private\((\d+)\);")
ADD_RE = re.compile(r"^\$(\d+)\s+<-\s+@add\(\d+:\s+\$(\d+),\s+\$(\d+)\);")
MUL_RE = re.compile(r"^\$(\d+)\s+<-\s+@mul\(\d+:\s+\$(\d+),\s+\$(\d+)\);")
ADDC_RE = re.compile(r"^\$(\d+)\s+<-\s+@addc\(\d+:\s+\$(\d+),\s+<?([01])>?\);")
OUTPUT_RE = re.compile(r"^\$(\d+)(?:\s+\.\.\.\s+\$(\d+))?\s+->\s+@output\((\d+)\);")


@dataclass
class Gate:
    op: str
    out: int
    in0: int
    in1: int
    const: int | None = None
    line: int = 0


@dataclass
class WireRange:
    start: int
    end: int
    channel: int
    line: int

    @property
    def count(self) -> int:
        return self.end - self.start + 1


@dataclass
class ParsedCircuit:
    path: str
    gates: list[Gate]
    private_inputs: list[WireRange]
    outputs: list[WireRange]
    max_wire: int
    add_count: int
    addc_count: int
    mul_count: int


def _update_max_wire(current: int, wires: Iterable[int]) -> int:
    for wire in wires:
        if wire > current:
            current = wire
    return current


def parse_sieve(path: Path) -> ParsedCircuit:
    gates: list[Gate] = []
    private_inputs: list[WireRange] = []
    outputs: list[WireRange] = []
    max_wire = -1
    add_count = 0
    addc_count = 0
    mul_count = 0

    with path.open("r", encoding="utf-8") as f:
        for line_no, raw in enumerate(f, start=1):
            line = raw.strip()
            if not line or line.startswith("//") or line.startswith("#"):
                continue
            if (
                line.startswith("version ")
                or line == "circuit;"
                or line.startswith("@type ")
                or line in ("@begin", "@begin;", "@end", "@end;")
            ):
                continue

            m = PRIVATE_RE.match(line)
            if m:
                start, end, channel = map(int, m.groups())
                private_inputs.append(WireRange(start, end, channel, line_no))
                max_wire = _update_max_wire(max_wire, (start, end))
                continue

            m = PRIVATE1_RE.match(line)
            if m:
                wire, channel = map(int, m.groups())
                if (private_inputs and private_inputs[-1].channel == channel
                        and private_inputs[-1].end == wire - 1):
                    prev = private_inputs[-1]
                    private_inputs[-1] = WireRange(prev.start, wire, channel, prev.line)
                else:
                    private_inputs.append(WireRange(wire, wire, channel, line_no))
                max_wire = _update_max_wire(max_wire, (wire, wire))
                continue

            m = OUTPUT_RE.match(line)
            if m:
                start = int(m.group(1))
                end = int(m.group(2)) if m.group(2) is not None else start
                channel = int(m.group(3))
                outputs.append(WireRange(start, end, channel, line_no))
                max_wire = _update_max_wire(max_wire, (start, end))
                continue

            m = ADD_RE.match(line)
            if m:
                out, in0, in1 = map(int, m.groups())
                gates.append(Gate("xor", out, in0, in1, line=line_no))
                add_count += 1
                max_wire = _update_max_wire(max_wire, (out, in0, in1))
                continue

            m = ADDC_RE.match(line)
            if m:
                out = int(m.group(1))
                in0 = int(m.group(2))
                const = int(m.group(3))
                gates.append(Gate("xorc", out, in0, -1, const=const, line=line_no))
                addc_count += 1
                max_wire = _update_max_wire(max_wire, (out, in0))
                continue

            m = MUL_RE.match(line)
            if m:
                out, in0, in1 = map(int, m.groups())
                gates.append(Gate("and", out, in0, in1, line=line_no))
                mul_count += 1
                max_wire = _update_max_wire(max_wire, (out, in0, in1))
                continue

            raise ValueError(f"unsupported sieve line {line_no}: {line}")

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


def write_json(parsed: ParsedCircuit, out_path: Path) -> None:
    payload = asdict(parsed)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    with out_path.open("w", encoding="utf-8") as f:
        json.dump(payload, f, indent=2)
        f.write("\n")


def print_summary(parsed: ParsedCircuit) -> None:
    private_bits = sum(r.count for r in parsed.private_inputs)
    output_bits = sum(r.count for r in parsed.outputs)
    print(f"circuit: {parsed.path}")
    print(f"  gates_total = {len(parsed.gates)}")
    print(f"  xor/add     = {parsed.add_count}")
    print(f"  xorc/addc   = {parsed.addc_count}")
    print(f"  and/mul     = {parsed.mul_count}")
    print(f"  private_bits= {private_bits}")
    print(f"  output_bits = {output_bits}")
    print(f"  max_wire    = {parsed.max_wire}")
    if parsed.private_inputs:
        print("  private ranges:")
        for r in parsed.private_inputs:
            print(f"    ${r.start}..${r.end} channel={r.channel} bits={r.count}")
    if parsed.outputs:
        print("  output ranges:")
        for r in parsed.outputs:
            print(f"    ${r.start}..${r.end} channel={r.channel} bits={r.count}")


def main() -> int:
    parser = argparse.ArgumentParser(description="Parse swanky/schmivitz .sieve circuits")
    parser.add_argument("circuit", type=Path, help="input .sieve circuit path")
    parser.add_argument("--json", type=Path, help="optional parsed JSON output")
    args = parser.parse_args()

    parsed = parse_sieve(args.circuit)
    print_summary(parsed)
    if args.json:
        write_json(parsed, args.json)
        print(f"  wrote_json  = {args.json}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
