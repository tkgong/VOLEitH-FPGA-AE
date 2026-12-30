#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The VOLE-ocity Authors
. "$(dirname "$0")/../../env.sh"
R=${1:-$AE/results/noboard/single}; mkdir -p "$R"
ae_need_hosts
ae_gov_begin
for c in aes256 spillhell sha256 sha3 merkle2; do
  echo "single-proof stages $c: $(ae_host paper "$BIN/host_prover_full" 100 $c "$R/$c.P.log" 600)"
  echo "single-verification stages $c: $(ae_host paper "$BIN/host_verifier_full_full" 100 $c "$R/$c.V.log" 600)"
done
ae_gov_end
