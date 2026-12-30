#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The VOLE-ocity Authors
cd "$(dirname "$0")"
set -o pipefail
mkdir -p results
step() { echo; echo "################ $1  ($(date +%H:%M))"; shift; "$@" 2>&1 | tee "results/$LOG.log"; }
LOG=kick_the_tires step "kick the tires (1 min; 5 more the first time, to compile the CPU baseline)"                     ./kick_the_tires.sh           || { echo "kick-the-tires failed: stop"; exit 1; }
LOG=E1            step "E1 runtime (Figure 7), 6 min"               experiments/E1_runtime/run.sh all
LOG=E3            step "E3 live-wire sweep, 3 min"                  experiments/E3_livewire/run.sh all
LOG=E4            step "E4 cross-proof isolation, 1 min"            experiments/E4_isolation/run.sh
LOG=E5            step "E5 single-proof breakdown (Figure 9), 1 min" experiments/E5_breakdown/run.sh
LOG=table4        step "Table 4 from the build reports"        python3 fpga/reports/table4.py
[ "$1" = --skip-energy ] || LOG=E2 step "E2 power and energy (needs sudo for RAPL), 35 min: silent for up to 1.5 min between lines" experiments/E2_energy/run.sh all
echo; echo "done ($(date +%H:%M)).  Reports: results/E1/fig7.csv  results/E2/energy.csv  results/E3/livewire.csv  results/E4/*.log  results/E5/breakdown.csv"
