#!/bin/bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The VOLE-ocity Authors
set -e
export PATH=$HOME/opt/node/bin:$PATH
CIRCOM=$HOME/opt/circom
mkdir -p build

echo "== circom compile (default -O1 constraint simplification) =="
$CIRCOM main.circom --r1cs --wasm --sym -o build -l node_modules
npx snarkjs r1cs info build/main.r1cs

echo "== groth16 setup (bench zkey, no ceremony) =="
npx snarkjs groth16 setup build/main.r1cs pot16.ptau build/main_0000.zkey
npx snarkjs zkey export verificationkey build/main_0000.zkey build/vkey.json

echo "== input + bench =="
node gen_input.js
node bench.js 10
