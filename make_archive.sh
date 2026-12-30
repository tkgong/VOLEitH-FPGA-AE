#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The VOLE-ocity Authors
set -e
A=$(cd "$(dirname "$0")" && pwd); D=$(basename "$A"); P=$(dirname "$A")
O=${1:-$P/$D.tar.gz}
case "$O" in /*) ;; *) O=$PWD/$O ;; esac
cd "$P"
EX=(--exclude="$D/results" --exclude="$D/baseline/target" --exclude="__pycache__" --exclude="*.pyc" --exclude="$D/.Xil"
    --exclude="$D/fpga/build/work" --exclude="$D/fpga/bitstream/prover_rebuilt.xclbin"
    --exclude="$D/circuits/merkle_depth/merkle2" --exclude="$D/circuits/merkle_depth/merkle4"
    --exclude="$D/circuits/merkle_depth/merkle8" --exclude="$D/circuits/merkle_depth/merkle16"
    --exclude="$D/circuits/merkle_depth/merkle32")
tar "${EX[@]}" --sort=name --owner=0 --group=0 --numeric-owner -czf "$O" "$D"
tar -tzf "$O" > "$O.list"
echo "archive: $O"
echo "size:    $(du -h "$O" | cut -f1)  ($(stat -c %s "$O") bytes), $(grep -vc '/$' "$O.list") files"
echo "sha256:  $(sha256sum "$O" | cut -d' ' -f1)"
miss=0
for f in README.md LICENSE THIRD_PARTY_NOTICES.md LICENSES/Apache-2.0.txt CITATION.cff env.sh kick_the_tires.sh run_all.sh \
         fpga/bitstream/prover.xclbin fpga/bin/host_prover_pipe_full fpga/bin_legacy/host_prover_pipe_ab fpga/src/GateEval.cpp \
         fpga/build/build_bitstream.sh baseline/Cargo.toml baseline/LICENSE circuits/paper/sha256/sha256.sieve \
         circuits/merkle_depth/merkle32.tar.xz circuits/merkle_depth/unpack.sh reference_results/E1/fig7.csv; do
  grep -qxF "$D/$f" "$O.list" || { echo "MISSING in the archive: $f"; miss=1; }
done
bad=$(grep -E "^$D/(results/|baseline/target/|fpga/build/work/|circuits/merkle_depth/merkle[0-9]+/)|prover_rebuilt\.xclbin|__pycache__" "$O.list" | head -3)
[ -n "$bad" ] && { echo "should not be in the archive: $bad"; miss=1; }
rm -f "$O.list"
[ $miss = 0 ] && echo "content check: ok" || exit 1
