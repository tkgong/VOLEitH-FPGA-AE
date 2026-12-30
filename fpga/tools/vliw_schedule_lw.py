#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The VOLE-ocity Authors

from __future__ import annotations

import argparse
import os
import heapq
from collections import defaultdict, deque
from dataclasses import dataclass
from pathlib import Path

from parse_sieve import Gate, ParsedCircuit, parse_sieve
from parse_bristol import parse_bristol

LANES = 4
AND_WINDOW = int(os.environ.get("VLIW_AND_WINDOW", "1"))
AND_LANE = 3
XOR_LANES = (0, 1, 2)

OP_NOP = 0
OP_XOR = 1
OP_XORC = 2
OP_AND = 3
OP_SPILL = 4
OP_FILL = 5
N_SAFE = 4096
OP_PLOAD = 6
PLOAD_MODE = os.environ.get("VLIW_PLOAD", "0") == "1"
GATE_WINDOW = int(os.environ.get("VLIW_GATE_WINDOW", "0"))

OP_CODE = {"xor": OP_XOR, "xorc": OP_XORC, "and": OP_AND}


@dataclass
class Slot:
    bank: int
    addr: int


@dataclass
class LaneInstr:
    op: int = OP_NOP
    s0: Slot | None = None
    s1: Slot | None = None
    const: int = 0
    dst: int = 0
    gate_idx: int = -1
    and_idx: int = 0


def gate_inputs(g: Gate) -> list[int]:
    if g.op == "xorc":
        return [g.in0]
    return [g.in0, g.in1]


def compute_heights(circuit: ParsedCircuit, consumers: dict[int, list[int]]) -> list[int]:
    n = len(circuit.gates)
    height = [0] * n
    for gi in range(n - 1, -1, -1):
        out = circuit.gates[gi].out
        h = 0
        for ci in consumers.get(out, ()):
            if height[ci] + 1 > h:
                h = height[ci] + 1
        height[gi] = h
    return height


class BankAllocator:

    def __init__(self, lanes: int, reserved: list[int]):
        self.next_fresh = list(reserved)
        self.free: list[list[int]] = [[] for _ in range(lanes)]
        self.peak = list(reserved)
        self.cur = sum(reserved); self.max_total = self.cur; self.cur_b = list(reserved); self.max_b = list(reserved)

    VGE_BANK_DEPTH = 2048

    def full(self, bank: int) -> bool:
        return (not self.free[bank]) and self.next_fresh[bank] >= self.VGE_BANK_DEPTH

    def alloc(self, bank: int) -> int:
        self.cur += 1; self.cur_b[bank] += 1
        if self.cur > self.max_total: self.max_total = self.cur
        if self.cur_b[bank] > self.max_b[bank]: self.max_b[bank] = self.cur_b[bank]
        if self.free[bank]:
            return heapq.heappop(self.free[bank])
        addr = self.next_fresh[bank]
        if addr >= self.VGE_BANK_DEPTH:
            raise AssertionError(
                f"internal: alloc on full bank {bank} -- spill logic must "
                f"free a slot before alloc (11-bit addresses would wrap)")
        self.next_fresh[bank] += 1
        if self.next_fresh[bank] > self.peak[bank]:
            self.peak[bank] = self.next_fresh[bank]
        return addr

    def release(self, bank: int, addr: int) -> None:
        self.cur -= 1; self.cur_b[bank] -= 1
        heapq.heappush(self.free[bank], addr)


def schedule_vliw(
    circuit: ParsedCircuit,
    hazard_gap: int,
) -> tuple[list[list[LaneInstr]], dict[int, Slot], dict]:
    gates = circuit.gates
    n = len(gates)

    consumers: dict[int, list[int]] = defaultdict(list)
    pending_inputs = [0] * n
    for gi, g in enumerate(gates):
        for w in gate_inputs(g):
            consumers[w].append(gi)

    height = compute_heights(circuit, consumers)

    placement: dict[int, Slot] = {}
    private_wires: list[int] = []
    for r in circuit.private_inputs:
        for w in range(r.start, r.end + 1):
            i = len(private_wires)
            if not PLOAD_MODE:
                placement[w] = Slot(i % LANES, i // LANES)
            private_wires.append(w)
    reserved = [0] * LANES
    if not PLOAD_MODE:
        for i in range(len(private_wires)):
            reserved[i % LANES] = max(reserved[i % LANES], i // LANES + 1)
    for bk, r in enumerate(reserved):
        if r > BankAllocator.VGE_BANK_DEPTH:
            raise SystemExit(
                f"FATAL: {len(private_wires)} private inputs need {r} preload "
                f"slots in bank {bk} (> {BankAllocator.VGE_BANK_DEPTH}); the "
                f"private-preload path has no spill support")

    alloc = BankAllocator(LANES, reserved)
    import atexit; atexit.register(lambda: print('occupancy             = peak_simultaneous_total=%d  per_bank_occupied_peak=%s' % (alloc.max_total, alloc.max_b)))

    occupants: list[dict[int, int]] = [dict() for _ in range(LANES)]
    for w, sl in placement.items():
        occupants[sl.bank][sl.addr] = w
    scheduled = [False] * n
    spilled: dict[int, tuple[int, int, int]] = {}
    spill_slot_next = 0
    n_spills = 0
    n_fills = 0

    avail: dict[int, int] = {} if PLOAD_MODE else {w: 0 for w in private_wires}
    remaining_uses: dict[int, int] = {w: len(c) for w, c in consumers.items()}

    for gi, g in enumerate(gates):
        cnt = 0
        for w in gate_inputs(g):
            if w not in avail:
                cnt += 1
        pending_inputs[gi] = cnt

    ready_xor: list[tuple[int, int]] = []
    and_ordinal: dict[int, int] = {}
    for gi, g in enumerate(gates):
        if g.op == "and":
            and_ordinal[gi] = len(and_ordinal)
    and_ready: list[tuple[int, int]] = []
    and_issued_ord: list[int] = []
    and_floor = 0
    wit_ord = and_ordinal
    pload_seq: list[tuple[int, int]] = []
    pl_ptr = 0
    if PLOAD_MODE:
        items = []
        for r in circuit.private_inputs:
            for w in range(r.start, r.end + 1):
                items.append((r.line, 0, w, -1))
        for gi, g in enumerate(gates):
            if g.op == "and":
                items.append((g.line, 1, g.out, gi))
        items.sort()
        wit_ord = {}
        for k, (_ln, kind, w, gi) in enumerate(items):
            if kind == 0:
                pload_seq.append((k, w))
            else:
                wit_ord[gi] = k
    n_ploads = 0
    oldest = [0]
    win_wait: list[int] = []

    def make_ready(gi: int) -> None:
        if GATE_WINDOW and gi >= oldest[0] + GATE_WINDOW:
            heapq.heappush(win_wait, gi)
            return
        if gates[gi].op == "and":
            heapq.heappush(and_ready, (-height[gi], gi))
        else:
            heapq.heappush(ready_xor, (-height[gi], gi))

    future_ready: dict[int, list[int]] = defaultdict(list)
    future_free: dict[int, list[Slot]] = defaultdict(list)

    for gi in range(n):
        if pending_inputs[gi] == 0:
            make_ready(gi)

    bundles: list[list[LaneInstr]] = []
    issued = 0
    nop_slots = 0
    op_counts = {OP_XOR: 0, OP_XORC: 0, OP_AND: 0}

    def consume_operand(w: int, b: int) -> None:
        remaining_uses[w] -= 1
        if remaining_uses[w] == 0:
            s = placement[w]
            future_free[b + hazard_gap].append(s)

    _held = [0, 0]
    atexit.register(lambda: print('held                  = peak_values_held=%d  peak_parked_in_hbm=%d  spills=%d fills=%d' % (_held[0], _held[1], n_spills, n_fills)))
    b = 0
    while issued < n or pl_ptr < len(pload_seq):
        if GATE_WINDOW:
            while oldest[0] < n and scheduled[oldest[0]]:
                oldest[0] += 1
            while win_wait and win_wait[0] < oldest[0] + GATE_WINDOW:
                make_ready(heapq.heappop(win_wait))
        for gi in future_ready.pop(b, ()):
            make_ready(gi)
        for s in future_free.pop(b, ()):
            alloc.release(s.bank, s.addr)
            occupants[s.bank].pop(s.addr, None)

        bundle = [LaneInstr() for _ in range(LANES)]
        issued_this_bundle = 0
        filled_this_bundle = False

        spilled_this_bundle = False
        for _k in range(LANES):
            _sp_lane = (b + _k) % LANES
            if spilled_this_bundle:
                break
            if not alloc.full(_sp_lane):
                continue
            victim, vkey = -1, -1
            for addr_, w_ in occupants[_sp_lane].items():
                if remaining_uses.get(w_, 0) <= 0 or w_ in spilled:
                    continue
                if avail.get(w_, 0) > b:
                    continue
                nxt = min((ci for ci in consumers.get(w_, ()) if not scheduled[ci]),
                          default=1 << 60)
                if nxt > vkey:
                    vkey, victim = nxt, w_
            if victim < 0:
                continue
            vs = placement.pop(victim)
            occupants[_sp_lane].pop(vs.addr, None)
            slot = spill_slot_next; spill_slot_next += 1
            li = bundle[_sp_lane]
            li.op = OP_SPILL
            li.s0 = Slot(_sp_lane, vs.addr)
            li.s1 = Slot(0, slot >> 11)
            li.dst = slot & 2047
            spilled[victim] = (slot, _sp_lane, b)
            future_free[b + 1].append(Slot(_sp_lane, vs.addr))
            n_spills += 1
            issued_this_bundle += 1
            spilled_this_bundle = True

        def operands_ok(gi: int) -> bool:
            nonlocal n_fills, issued_this_bundle, filled_this_bundle
            g = gates[gi]
            for w in gate_inputs(g):
                if w in spilled:
                    slot, bank, sb = spilled[w]
                    if b - sb < N_SAFE:
                        future_ready[sb + N_SAFE].append(gi)
                        return False
                    if filled_this_bundle:
                        future_ready[b + 1].append(gi)
                        return False
                    if bundle[bank].op != OP_NOP or alloc.full(bank):
                        future_ready[b + 1].append(gi)
                        return False
                    dst = alloc.alloc(bank)
                    li = bundle[bank]
                    li.op = OP_FILL
                    li.s0 = Slot(0, slot >> 11)
                    li.s1 = Slot(0, slot & 2047)
                    li.dst = dst
                    placement[w] = Slot(bank, dst)
                    occupants[bank][dst] = w
                    avail[w] = b + hazard_gap
                    del spilled[w]
                    n_fills += 1
                    filled_this_bundle = True
                    issued_this_bundle += 1
                    future_ready[b + hazard_gap].append(gi)
                    return False
                if avail.get(w, 0) > b:
                    future_ready[avail[w]].append(gi)
                    return False
            return True

        def emit(lane: int, gi: int) -> None:
            nonlocal issued, issued_this_bundle
            assert not scheduled[gi], f"gate {gi} emitted twice"
            g = gates[gi]
            ins = gate_inputs(g)
            for w_ in ins:
                assert w_ in placement, (
                    f"gate {gi} operand {w_}: spilled={w_ in spilled} "
                    f"avail={avail.get(w_)} b={b}")
            li = bundle[lane]
            li.op = OP_CODE[g.op]
            li.gate_idx = gi
            li.s0 = placement[ins[0]]
            li.s1 = placement[ins[1]] if len(ins) > 1 else Slot(0, 0)
            li.const = g.const or 0
            li.and_idx = and_ordinal.get(gi, 0)
            dst_addr = alloc.alloc(lane)
            li.dst = dst_addr
            placement[g.out] = Slot(lane, dst_addr)
            occupants[lane][dst_addr] = g.out
            scheduled[gi] = True
            avail[g.out] = b + hazard_gap
            op_counts[li.op] += 1
            for w in ins:
                consume_operand(w, b)
            for ci in consumers.get(g.out, ()):
                pending_inputs[ci] -= 1
                if pending_inputs[ci] == 0:
                    future_ready[b + hazard_gap].append(ci)
            issued += 1
            issued_this_bundle += 1

        and_lane_used = False
        while and_issued_ord and and_issued_ord[0] == and_floor:
            heapq.heappop(and_issued_ord); and_floor += 1
        pload_this_bundle = False
        if pl_ptr < len(pload_seq) and pload_seq[pl_ptr][0] == and_floor:
            cands = [ln for ln in range(LANES)
                     if bundle[ln].op == OP_NOP and not alloc.full(ln)]
            if cands:
                ln = min(cands, key=lambda x: len(occupants[x]))
                pw = pload_seq[pl_ptr][1]
                dst = alloc.alloc(ln)
                li = bundle[ln]
                li.op = OP_PLOAD; li.s0 = Slot(0, 0); li.s1 = Slot(0, 0); li.dst = dst
                placement[pw] = Slot(ln, dst)
                occupants[ln][dst] = pw
                avail[pw] = b + hazard_gap
                if not consumers.get(pw):
                    future_free[b + hazard_gap].append(Slot(ln, dst))
                for ci in consumers.get(pw, ()):
                    pending_inputs[ci] -= 1
                    if pending_inputs[ci] == 0:
                        future_ready[b + hazard_gap].append(ci)
                heapq.heappush(and_issued_ord, and_floor)
                pl_ptr += 1
                n_ploads += 1
                issued_this_bundle += 1
                pload_this_bundle = True
        if and_ready and not pload_this_bundle:
            deferred = []
            pick = None
            while and_ready:
                h, gi = heapq.heappop(and_ready)
                if scheduled[gi]:
                    continue
                if wit_ord[gi] < and_floor + AND_WINDOW:
                    pick = gi; break
                deferred.append((h, gi))
            for c in deferred: heapq.heappush(and_ready, c)
            if pick is not None and bundle[AND_LANE].op == OP_NOP \
                    and not alloc.full(AND_LANE) and operands_ok(pick):
                heapq.heappush(and_issued_ord, wit_ord[pick])
                emit(AND_LANE, pick)
                and_lane_used = True
            elif pick is not None:
                heapq.heappush(and_ready, (-height[pick], pick))

        for lane in XOR_LANES:
            if alloc.full(lane):
                continue
            while ready_xor and bundle[lane].op == OP_NOP:
                _, gi = heapq.heappop(ready_xor)
                if scheduled[gi]:
                    continue
                if operands_ok(gi):
                    emit(lane, gi)
                    break

        if not and_lane_used and not alloc.full(AND_LANE):
            while ready_xor and bundle[AND_LANE].op == OP_NOP:
                _, gi = heapq.heappop(ready_xor)
                if scheduled[gi]:
                    continue
                if operands_ok(gi):
                    emit(AND_LANE, gi)
                    break

        nop_slots += LANES - issued_this_bundle
        bundles.append(bundle)
        b += 1
        _h = alloc.cur + len(spilled)
        if _h > _held[0]: _held[0] = _h
        if len(spilled) > _held[1]: _held[1] = len(spilled)

        if b > 40 * n:
            raise RuntimeError("scheduler livelock: no progress")

    stats = {
        "and_window": AND_WINDOW,
        "bundles": len(bundles),
        "gates": n,
        "ipc": n / len(bundles),
        "nop_slots": nop_slots,
        "slot_utilization": n / (len(bundles) * LANES),
        "peak_bank_depth": alloc.peak,
        "op_counts": op_counts,
        "spills": n_spills,
        "fills": n_fills,
        "spill_slots": spill_slot_next,
        "ploads": n_ploads,
    }
    return bundles, placement, stats


def parse_private_bits(path: Path) -> list[int]:
    bits = []
    for line in path.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if line.startswith("<") and line.endswith(">;"):
            bits.append(int(line[1:-2]) & 1)
    return bits


def reference_eval(circuit: ParsedCircuit, private_bits: list[int]) -> dict[int, int]:
    value: dict[int, int] = {}
    pos = 0
    for r in circuit.private_inputs:
        for w in range(r.start, r.end + 1):
            value[w] = private_bits[pos]
            pos += 1
    for g in circuit.gates:
        if g.op == "xor":
            value[g.out] = value[g.in0] ^ value[g.in1]
        elif g.op == "xorc":
            value[g.out] = value[g.in0] ^ (g.const or 0)
        elif g.op == "and":
            value[g.out] = value[g.in0] & value[g.in1]
    return value


def simulate_vliw(
    circuit: ParsedCircuit,
    bundles: list[list[LaneInstr]],
    private_bits: list[int],
    bank_depth: int,
    hazard_gap: int,
) -> tuple[list[list[int]], list[int]]:
    rf = [[0] * bank_depth for _ in range(LANES)]
    written_at = [[-(10**9)] * bank_depth for _ in range(LANES)]

    pos = 0
    ppos = 0
    for r in ([] if PLOAD_MODE else circuit.private_inputs):
        for w in range(r.start, r.end + 1):
            i = pos
            rf[i % LANES][i // LANES] = private_bits[pos]
            written_at[i % LANES][i // LANES] = -hazard_gap
            pos += 1

    and_outputs: list[int] = []
    spill_mem: dict[int, int] = {}
    spill_at: dict[int, int] = {}
    for bi, bundle in enumerate(bundles):
        results = []
        for lane, li in enumerate(bundle):
            if li.op == OP_NOP:
                continue
            if li.op == OP_PLOAD:
                results.append((lane, li.dst, private_bits[ppos]))
                ppos += 1
                continue
            if li.op == OP_SPILL:
                if li.s0.bank != lane:
                    raise AssertionError(f"SPILL reads foreign bank at bundle {bi}")
                if written_at[li.s0.bank][li.s0.addr] > bi - hazard_gap:
                    raise AssertionError(f"SPILL hazard at bundle {bi}")
                slot = (li.s1.addr << 11) | li.dst
                spill_mem[slot] = rf[li.s0.bank][li.s0.addr]
                spill_at[slot] = bi
                continue
            if li.op == OP_FILL:
                slot = (li.s0.addr << 11) | li.s1.addr
                if slot not in spill_mem:
                    raise AssertionError(f"FILL of never-spilled slot {slot} at bundle {bi}")
                if bi - spill_at[slot] < 1:
                    raise AssertionError(f"FILL same bundle as SPILL, slot {slot}")
                results.append((lane, li.dst, spill_mem[slot]))
                continue
            x = rf[li.s0.bank][li.s0.addr]
            if written_at[li.s0.bank][li.s0.addr] > bi - hazard_gap:
                raise AssertionError(
                    f"hazard violation bundle {bi} lane {lane} src0 "
                    f"{li.s0.bank}/{li.s0.addr}"
                )
            if li.op == OP_XORC:
                z = x ^ li.const
            else:
                y = rf[li.s1.bank][li.s1.addr]
                if written_at[li.s1.bank][li.s1.addr] > bi - hazard_gap:
                    raise AssertionError(
                        f"hazard violation bundle {bi} lane {lane} src1 "
                        f"{li.s1.bank}/{li.s1.addr}"
                    )
                z = (x & y) if li.op == OP_AND else (x ^ y)
            results.append((lane, li.dst, z))
            if li.op == OP_AND:
                and_outputs.append((li.and_idx, z))
        for lane, dst, z in results:
            rf[lane][dst] = z
            written_at[lane][dst] = bi
    return rf, and_outputs


def verify(
    circuit: ParsedCircuit,
    bundles: list[list[LaneInstr]],
    private_path: Path,
    bank_depth: int,
    hazard_gap: int,
) -> None:
    private_bits = parse_private_bits(private_path)
    ref = reference_eval(circuit, private_bits)

    _, and_outputs = simulate_vliw(circuit, bundles, private_bits, bank_depth, hazard_gap)

    ref_and_outputs = [ref[g.out] for g in circuit.gates if g.op == "and"]
    seen = [None] * len(ref_and_outputs)
    for k, z in and_outputs:
        if seen[k] is not None:
            raise AssertionError(f"AND ordinal {k} issued twice")
        seen[k] = z
    if any(v is None for v in seen):
        raise AssertionError("some AND ordinal never issued")
    bad = [k for k, v in enumerate(seen) if v != ref_and_outputs[k]]
    if bad:
        raise AssertionError(f"AND value mismatch vs reference at ordinals {bad[:10]} ({len(bad)} total)")

    print(f"  verify              = PASS ({len(and_outputs)} AND outputs match)")


def write_trace(
    out_path: Path,
    circuit: ParsedCircuit,
    bundles: list[list[LaneInstr]],
    stats: dict,
    hazard_gap: int,
    bank_depth: int,
) -> None:
    private_bits = sum(r.count for r in circuit.private_inputs)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    with out_path.open("w", encoding="utf-8") as f:
        f.write(f"VLIW_BUNDLES {len(bundles)}\n")
        f.write(f"LANES {LANES}\n")
        f.write(f"BANK_DEPTH {bank_depth}\n")
        f.write(f"HAZARD_GAP {hazard_gap}\n")
        f.write(f"PRIVATE {private_bits}\n")
        if PLOAD_MODE:
            f.write(f"PLOAD {private_bits}\n")
        f.write(f"AND {stats['op_counts'][OP_AND]}\n")
        f.write(f"XOR {stats['op_counts'][OP_XOR]}\n")
        f.write(f"XORC {stats['op_counts'][OP_XORC]}\n")
        if stats.get("spill_slots", 0):
            f.write(f"SPILL_SLOTS {stats['spill_slots']}\n")
        for bi, bundle in enumerate(bundles):
            parts = [f"B {bi}"]
            for li in bundle:
                s0 = li.s0 or Slot(0, 0)
                s1 = li.s1 or Slot(0, 0)
                parts.append(
                    f"{li.op} {s0.bank} {s0.addr} {s1.bank} {s1.addr} "
                    f"{li.const} {li.dst}" + (f" {li.and_idx}" if AND_WINDOW > 1 else "")
                )
            f.write(" ".join(parts) + "\n")


def main() -> int:
    parser = argparse.ArgumentParser(description="Compile circuit to 4-issue VLIW schedule")
    parser.add_argument("circuit", type=Path, help="input .sieve circuit")
    parser.add_argument("--private", type=Path, help="private input .sieve for verification")
    parser.add_argument("--out", type=Path, required=True, help="output VLIW trace")
    parser.add_argument("--hazard-gap", type=int, default=4,
                        help="min bundles between producer and consumer (HW pipeline depth)")
    parser.add_argument("--bristol", action="store_true",
                        help="parse input as Bristol-fashion instead of .sieve")
    parser.add_argument("--verify-zeros", action="store_true",
                        help="self-check the schedule with an all-zero input "
                             "(use when no FAEST witness exists, e.g. Bristol)")
    args = parser.parse_args()

    circuit = parse_bristol(args.circuit) if args.bristol else parse_sieve(args.circuit)
    bundles, _, stats = schedule_vliw(circuit, args.hazard_gap)

    bank_depth = max(stats["peak_bank_depth"])
    hw_depth = 1
    while hw_depth < bank_depth:
        hw_depth <<= 1

    print(f"circuit               = {args.circuit}")
    print(f"gates                 = {stats['gates']}")
    print(f"and_window            = {stats['and_window']}  (hardware sliding-tile size)")
    print(f"bundles               = {stats['bundles']}")
    print(f"ipc                   = {stats['ipc']:.3f}")
    print(f"slot_utilization      = {stats['slot_utilization']:.3f}")
    print(f"peak_bank_depth       = {stats['peak_bank_depth']} -> hw {hw_depth}")
    print(f"hazard_gap            = {args.hazard_gap}")
    print(f"op_counts             = xor:{stats['op_counts'][OP_XOR]} "
          f"xorc:{stats['op_counts'][OP_XORC]} and:{stats['op_counts'][OP_AND]}")

    if args.private:
        verify(circuit, bundles, args.private, hw_depth, args.hazard_gap)
    elif args.verify_zeros:
        n_priv = sum(r.count for r in circuit.private_inputs)
        zeros = [0] * n_priv
        ref = reference_eval(circuit, zeros)
        _, and_out = simulate_vliw(circuit, bundles, zeros, hw_depth, args.hazard_gap)
        ref_and = [ref[g.out] for g in circuit.gates if g.op == "and"]
        if and_out != ref_and:
            raise AssertionError("zero-input AND sequence mismatch")
        print(f"  verify              = PASS (zero-input, {len(and_out)} AND outputs match)")

    write_trace(args.out, circuit, bundles, stats, args.hazard_gap, hw_depth)
    print(f"wrote_trace           = {args.out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
