#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The VOLE-ocity Authors
. "$(dirname "$0")/../../env.sh"
T=$AE/fpga/tools; O=$AE/results/E3/regen; mkdir -p "$O"
for W in ${*:-500 1000 2000 4000 8000 16000}; do
  c=lw$((2*W/1000))k; S=$AE/circuits/livewire/$c
  python3 "$AE/circuits/generators/gen_lw.py" $W "$O/$c.sieve" >/dev/null
  ( cd "$T" && PYTHONPATH=$T python3 vliw_schedule_lw.py "$O/$c.sieve" --private "$AE/circuits/livewire/lw32k/lw32k_conv_private.sieve" \
      --out "$O/${c}_vliw_schedule.txt" --hazard-gap 1 2>&1 | grep -E "^bundles|peak_bank|held|verify|FATAL|Error" | cut -c1-150 ) > "$O/$c.sched.log"
  a=$(cmp -s "$O/$c.sieve" "$S/$c.sieve" && echo identical || echo DIFFERENT)
  b=$(cmp -s "$O/${c}_vliw_schedule.txt" "$S/${c}_vliw_schedule.txt" && echo identical || echo DIFFERENT)
  echo "$c (W=$W): circuit $a, schedule $b | $(grep -E "held" "$O/$c.sched.log" | sed 's/^held *= *//') | $(grep verify "$O/$c.sched.log" | sed 's/^ *//')"
done
cmp -s "$AE/circuits/livewire/lw32k/lw32k.sieve" "$AE/circuits/paper/spillhell/spillhell.sieve" && echo "lw32k.sieve is byte-identical to the paper's Synthetic C (circuits/paper/spillhell/spillhell.sieve)"
