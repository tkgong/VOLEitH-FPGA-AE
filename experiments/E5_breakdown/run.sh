#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The VOLE-ocity Authors
. "$(dirname "$0")/../../env.sh"
unset VOLE_WAIT
C=${1:-sha256}; REPS=${2:-3}
R=$AE/results/E5; mkdir -p "$R/logs"
ae_need_hosts
ae_gov_begin; echo "governor during the run: $(ae_gov)" > "$R/governor.txt"
: > "$R/board.txt"
for k in $(seq 1 "$REPS"); do
  echo "BD $C P$k $(ae_host paper "$BIN/host_prover_full" 100 $C "$R/logs/$C.P$k.log" 300)" | tee -a "$R/board.txt"
  echo "BD $C V$k $(ae_host paper "$BIN/host_verifier_full_full" 100 $C "$R/logs/$C.V$k.log" 300)" | tee -a "$R/board.txt"
done
ae_gov_end
python3 "$AE/experiments/E5_breakdown/report.py" "$C"
