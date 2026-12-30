#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The VOLE-ocity Authors
. "$(dirname "$0")/../../env.sh"
unset VOLE_WAIT
LIST=${1:-"aes256 sha256 merkle2 lw8k"}
R=$AE/results/E4; mkdir -p "$R"
ae_need_hosts
B=$BIN_LEGACY/host_prover_pipe_ab
ae_gov_begin; echo "governor during the run: $(ae_gov)" > "$R/governor.txt"
line() { grep -aE "AB:" | sed -E 's/ +/ /g; s/^ //' | cut -c1-200; }
cd "$AE/run/isolation" || exit 1
echo "4 runs per circuit; each line is completed when its run ends (up to 20 s)"
for c in $LIST; do
  echo "##### $c"
  echo -n "  rand  : "; AB_CSV=$R/$c.rand.csv timeout 300 $B "$XCLBIN" 4000 $c 4 rand > "$R/$c.rand.log" 2>&1;  line < "$R/$c.rand.log"
  echo -n "  alt   : "; AB_CSV=$R/$c.alt.csv  timeout 300 $B "$XCLBIN" 2000 $c 2 alt  > "$R/$c.alt.log" 2>&1;   line < "$R/$c.alt.log"
  echo -n "  fault1: "; AB_FAULT=1 timeout 300 $B "$XCLBIN" 400 $c 4 rand > "$R/$c.fault1.log" 2>&1; line < "$R/$c.fault1.log"
  echo -n "  fault2: "; AB_FAULT=2 timeout 300 $B "$XCLBIN" 400 $c 4 rand > "$R/$c.fault2.log" 2>&1; line < "$R/$c.fault2.log"
done
ae_gov_end
python3 "$AE/experiments/E4_isolation/stat.py" $LIST
