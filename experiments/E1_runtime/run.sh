#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The VOLE-ocity Authors
. "$(dirname "$0")/../../env.sh"
WHAT=${1:-all}; REPS=${2:-2}
R=$AE/results/E1; mkdir -p "$R/logs"
ae_need_hosts; ae_need_depth
ae_gov_begin; echo "governor during the run: $(ae_gov)" > "$R/governor.txt"

if [ "$WHAT" = cpu ] || [ "$WHAT" = all ]; then
  cd "$SW" || exit 1
  : > "$R/cpu_raw.log"
  echo "CPU baseline: 18 benchmarks, one line each (the larger Merkle depths take up to a minute)"
  cargo bench --bench benchmark -- '^(aes256_prove_interp|aes256_verify_interp|spillhell_prove|spillhell_verify|sha256_prove|sha256_verify|sha3_prove|sha3_verify|merkle2_prove|merkle2_verify)$' 2>&1 \
    | tee -a "$R/cpu_raw.log" | grep -aE "time: +\[" -B1 | grep -avE "^--$|^Benchmarking"
  for d in 4 8 16 32; do
    MK_BASE=$AE/circuits/merkle_depth/merkle$d/merkle$d MK_NAME=depth${d}_merkle \
      cargo bench --bench benchmark -- "^depth${d}_merkle_(prove|verify)\$" 2>&1 \
      | tee -a "$R/cpu_raw.log" | grep -aE "time: +\[" -B1 | grep -avE "^--$|^Benchmarking"
  done
fi

if [ "$WHAT" = fpga ] || [ "$WHAT" = all ]; then
  : > "$R/fpga.txt"
  echo "FPGA: 18 pipelined runs, $REPS time(s); one line per run"
  one() {
    echo "FPGA $1/$2 P$4 $(ae_host $1 "$BIN/host_prover_pipe_full" $3 $2 "$R/logs/$1_$2.P$4.log")" | tee -a "$R/fpga.txt"
    echo "FPGA $1/$2 V$4 $(ae_host $1 "$BIN/host_verifier_full_pipe_full" $3 $2 "$R/logs/$1_$2.V$4.log")" | tee -a "$R/fpga.txt"
  }
  for rep in $(seq 1 "$REPS"); do
    for c in aes256 spillhell sha256 sha3 merkle2; do one paper $c 1000 $rep; done
    one depth merkle4 300 $rep; one depth merkle8 200 $rep; one depth merkle16 100 $rep; one depth merkle32 60 $rep
  done
fi
ae_gov_end
python3 "$AE/experiments/E1_runtime/report.py"
