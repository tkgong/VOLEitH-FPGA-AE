#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The VOLE-ocity Authors
set -e
cd "$(dirname "$0")"
source "${XRT_SETUP:-/opt/xilinx/xrt/setup.sh}" >/dev/null 2>&1 || true
XRT=${XILINX_XRT:-/opt/xilinx/xrt}
HLS_INC=${HLS_INC:-$(ls -d /opt/xilinx/Vitis_HLS/*/include /tools/Xilinx/Vitis_HLS/*/include 2>/dev/null | tail -1)}
[ -f "$HLS_INC/ap_int.h" ] || { echo "ap_int.h not found: set HLS_INC=<Vitis_HLS>/include" >&2; exit 1; }
L="-L$XRT/lib -luuid -lxrt_coreutil -pthread"
mkdir -p bin bin_legacy

F="-I$XRT/include -I$HLS_INC -Ihost -Wno-unknown-pragmas -w -O2 -g -maes -msse4.1 -mavx2 -mpclmul -std=c++17 -DUAES=3"
for h in host_prover_full host_prover_pipe_full; do
  g++ $F -o bin/$h host/$h.cpp host/fs_transcript.cpp src/shake.cpp src/gf128.cpp src/PRG.cpp $L
done
for h in host_verifier_full_full host_verifier_full_pipe_full; do
  g++ $F -o bin/$h host/$h.cpp src/gf128.cpp src/PRG.cpp src/GgmDual.cpp src/shake.cpp host/fs_transcript.cpp $L
done
g++ -I$HLS_INC -Ihost -Wno-unknown-pragmas -w -O2 -maes -msse4.1 -mavx2 -mpclmul -std=c++17 -DUAES=3 \
    -o bin/pt_test host/pt_test.cpp host/fs_transcript.cpp src/gf128.cpp src/PRG.cpp src/shake.cpp -pthread

G="-I$XRT/include -I$HLS_INC -Wno-unknown-pragmas -w -O2 -g -std=c++17"
H=host_legacy
for h in host_prover host_prover_pipe host_prover_pipe_prof host_prover_pipe_ab; do
  g++ $G -o bin_legacy/$h $H/$h.cpp $H/fs_transcript.cpp src/shake.cpp $L
done
for h in host_verifier_full host_verifier_full_pipe; do
  g++ $G -DUAES=3 -o bin_legacy/$h $H/$h.cpp src/gf128.cpp src/PRG.cpp src/GgmDual.cpp src/shake.cpp $H/fs_transcript.cpp $L
done
ls -la bin bin_legacy
