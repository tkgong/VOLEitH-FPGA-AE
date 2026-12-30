#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The VOLE-ocity Authors
. "$(dirname "$0")/../../env.sh"
unset VOLE_WAIT
WHAT=${1:-board}; LIST=${2:-"lw1k lw2k lw4k lw8k lw16k lw32k"}
R=$AE/results/E3; mkdir -p "$R/logs"
ae_need_hosts
ae_gov_begin; echo "governor during the run: $(ae_gov)" > "$R/governor.txt"
if [ "$WHAT" = board ] || [ "$WHAT" = all ]; then
  : > "$R/board.txt"
  echo "board: 5 runs per circuit; one line per run"
  for c in $LIST; do
    for k in 1 2 3; do echo "LW $c S$k $(ae_host livewire "$BIN_LEGACY/host_prover" 20 $c "$R/logs/$c.single$k.log" 120)" | tee -a "$R/board.txt"; done
    echo "LW $c P $(ae_host livewire "$BIN_LEGACY/host_prover_pipe_prof" 1000 $c "$R/logs/$c.P.log" 180)" | tee -a "$R/board.txt"
    echo "LW $c V $(ae_host livewire "$BIN_LEGACY/host_verifier_full_pipe" 1000 $c "$R/logs/$c.V.log" 240)" | tee -a "$R/board.txt"
  done
fi
if [ "$WHAT" = cpu ] || [ "$WHAT" = all ]; then
  cd "$SW" || exit 1
  : > "$R/cpu_raw.log"
  echo "CPU baseline: 12 benchmarks, one line each"
  for c in $LIST; do
    MK_BASE=$AE/circuits/livewire/$c/$c MK_NAME=$c cargo bench --bench benchmark -- "^${c}_(prove|verify)\$" 2>&1 \
      | tee -a "$R/cpu_raw.log" | grep -aE "time: +\[" -B1 | grep -avE "^--$|^Benchmarking"
  done
fi
ae_gov_end
python3 "$AE/experiments/E3_livewire/report.py"
