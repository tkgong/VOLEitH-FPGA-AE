#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The VOLE-ocity Authors
N=$(cd "$(dirname "$0")" && pwd); AE=$(cd "$N/../.." && pwd)
role=$1; k=$2; c=$3
case "$role" in prover|verifier) ;; *) echo "usage: cosim.sh <prover|verifier> <commit|ge> <circuit>"; exit 1;; esac
case "$k" in commit) top=commit_hash_half;; ge) top=vliw_gate_eval;; *) echo "usage: cosim.sh <prover|verifier> <commit|ge> <circuit>"; exit 1;; esac
V=""; for d in "$AE/circuits/paper/$c" "$AE/circuits/merkle_depth/$c/vectors" "$AE/circuits/livewire/$c"; do [ -f "$d/${c}_vliw_schedule.txt" ] && V=$d; done
[ -n "$V" ] || { echo "no vectors for circuit '$c' (Merkle depths: circuits/merkle_depth/unpack.sh)"; exit 1; }
VITIS_HLS=${VITIS_HLS:-/opt/xilinx/Vitis_HLS/2023.2}
command -v vitis_hls >/dev/null 2>&1 || export PATH=$VITIS_HLS/bin:$PATH
command -v vitis_hls >/dev/null 2>&1 || { echo "vitis_hls not found: put it on PATH or set VITIS_HLS=<Vitis HLS 2023.2 installation>"; exit 1; }
OUT=${NB_OUT:-$AE/results/noboard/cosim}; W=${NB_WORK:-$AE/results/noboard/work}/${role}_${k}_$c
rm -rf "$W"; mkdir -p "$W/host" "$W/tb" "$OUT"
python3 "$N/prep_src.py" "$AE/fpga/src" "$V" "$c" "$W/src" || exit 1
cp "$AE"/fpga/host/fs_transcript.cpp "$AE"/fpga/host/fs_transcript.h "$W/host/"; cp "$N"/tb/*.cpp "$W/tb/"
echo "$(date '+%F %T')  $role $k $c: high-level synthesis, then RTL co-simulation; log: $W/vitis_hls.out"
t0=$SECONDS
( cd "$W" && NB_TOP=$top NB_ROLE=$role NB_W=$W TB_CIRC=$c TB_DIR=$V/ TB_ITERS=1 TB_NO_NEG=1 vitis_hls -f "$N/cosim.tcl" > vitis_hls.out 2>&1 )
R=$W/proj/sol1/sim/report
if grep -q "C/RTL co-simulation finished: PASS" "$W/vitis_hls.out" && [ -f "$R/${top}_cosim.rpt" ]; then
  cp "$R/${top}_cosim.rpt" "$OUT/${role}_${k}_$c.cosim.rpt"
  cp "$R/verilog/result.transaction.rpt" "$OUT/${role}_${k}_$c.transactions.rpt" 2>/dev/null
  grep -aE "^\[(ok|PASS|FAIL)" "$W/vitis_hls.out" | tail -20 > "$OUT/${role}_${k}_$c.verdict.txt"
  echo "$(date '+%F %T')  $role $k $c: PASS in $(( (SECONDS - t0) / 60 )) min -> $OUT/${role}_${k}_$c.cosim.rpt"
else
  echo "$(date '+%F %T')  $role $k $c: FAILED after $(( (SECONDS - t0) / 60 )) min; see $W/vitis_hls.out"; exit 1
fi
