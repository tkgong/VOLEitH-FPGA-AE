#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The VOLE-ocity Authors
set -e
. "$(dirname "$0")/../../env.sh"
d=${1:?usage: make_vectors.sh <depth>}
T=$AE/fpga/tools; c=merkle$d; D=$AE/circuits/merkle_depth/$c
[ -e "$D" ] && [ "$FORCE" != 1 ] && { echo "$D exists (FORCE=1 to rebuild)"; exit 1; }
mkdir -p "$D/vectors"
BR=$AE/baseline/edge/bristol-fashion/circuits/sha256.txt
out=$(python3 "$AE/circuits/generators/gen_merkle_v2.py" "$d" "$D" --bristol "$BR" 2>&1) || true
if echo "$out" | grep -q "ERR l_hat"; then out=$(python3 "$AE/circuits/generators/gen_merkle_v2.py" "$d" "$D" --bristol "$BR" --pad 1 2>&1); fi
echo "$out" | grep -a wrote | sed 's/ root=.*//' | cut -c1-160
cp "$D/${c}_conv_private.sieve" "$D/vectors/"
cp "$D/$c.sieve" "$SW/circuits/mkv2_$d.sieve"; cp "$D/${c}_conv_private.sieve" "$SW/circuits/mkv2_${d}_conv_private.sieve"
( cd "$SW" && GATEEVAL_DUMP=1 DUMP_CIRC=mkv2_$d cargo test --release --test integration_test -- --ignored --exact test::dump_synth --nocapture 2>&1 | grep -aE "DUMP_DONE|panicked|^error" | head -3
  mv -f gateeval_meta_dump.hex gateeval_rootiv.hex gateeval_uv_dump.hex vole_hash_dump.hex vole_hash_uv.hex vole_open_dump.hex proof_fs_dump.hex "$D/vectors/" )
rm -f "$SW/circuits/mkv2_$d.sieve" "$SW/circuits/mkv2_${d}_conv_private.sieve" "$SW"/*.hex
( cd "$T" && VLIW_PLOAD=1 VLIW_GATE_WINDOW=8192 PYTHONPATH=$T python3 vliw_schedule_v2.py "$D/$c.sieve" --private "$D/${c}_conv_private.sieve" \
    --out "$D/vectors/${c}_vliw_schedule.txt" --hazard-gap 1 2>&1 | grep -aE "^gates|^bundles|^ipc|peak_bank|occupancy|verify|FATAL|Error" | cut -c1-150 ) | tee "$D/vectors/sched.log"
python3 "$T/export_gates.py" "$D/vectors" "$c=$D/$c.sieve" | sed "s#^#gates: #"
mv "$D/vectors/$c/${c}_gates.bin" "$D/vectors/" && rm -rf "$D/vectors/$c"
ln -sfn ../../../circuits/merkle_depth/$c/vectors "$AE/run/depth/testvector/$c"
ls "$D/vectors"
