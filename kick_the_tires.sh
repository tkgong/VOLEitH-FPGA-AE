#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The VOLE-ocity Authors
. "$(dirname "$0")/env.sh"
R=$AE/results/kick; mkdir -p "$R"
sum=(); ok(){ sum+=("OK    $1"); echo "[ok] $1"; }; bad(){ sum+=("FAIL  $1"); echo "[FAIL] $1"; }

echo "== 1. environment"
command -v xbutil >/dev/null && ok "XRT: $(xbutil --version 2>/dev/null | sed -n 's/^Version *: *//p' | head -1)" || bad "XRT not found (source /opt/xilinx/xrt/setup.sh)"
xbutil examine 2>/dev/null | grep -q "u280" && ok "Alveo U280 at $BDF: $(xbutil examine 2>/dev/null | sed -n 's/^\[[0-9a-f:.]*\] *: *\([^ ]*\).*/\1/p' | head -1)" || bad "no U280 visible to xbutil"
[ -f "$XCLBIN" ] && ok "bitstream $(md5sum "$XCLBIN" | cut -c1-12)… ($(du -h "$XCLBIN" | cut -f1))" || bad "bitstream missing: $XCLBIN"
command -v cargo >/dev/null && ok "$(cd "$SW" && cargo --version) (the toolchain pinned in baseline/rust-toolchain)" || bad "cargo not found (rustup; toolchain in baseline/rust-toolchain)"
sudo -n true 2>/dev/null && ok "password-less sudo (governor switch, RAPL for E2)" || echo "[note] no password-less sudo: set the governor to 'performance' by hand; E2 (energy) needs root to read RAPL"
echo "     cpufreq governor now: $(ae_gov)   CPU: $(grep -m1 'model name' /proc/cpuinfo | sed 's/.*: //')"

echo "== 2. hosts"
ae_need_hosts
[ -x "$BIN/host_prover_pipe_full" ] && [ -x "$BIN_LEGACY/host_prover_pipe" ] && ok "host binaries present" || bad "host binaries missing"

echo "== 3. host protocol code against the CPU prover's dumps (no FPGA)"
( cd "$AE/run/paper" && "$BIN/pt_test" testvector/sha256 ) > "$R/pt_test.log" 2>&1
grep -q "^ALL OK" "$R/pt_test.log" && ok "pt_test sha256: ALL OK ($(grep -c '^\[ok\]' "$R/pt_test.log") checks)" || bad "pt_test (see $R/pt_test.log)"

ae_gov_begin
echo "== 4. board: SHA-256, complete protocol"
r=$(ae_host paper "$BIN/host_prover_full" 20 sha256 "$R/sha256.single.log" 300)
lat=$(grep -a "TOTAL prover latency" "$R/sha256.single.log" | sed -E 's/.*: *([0-9.]+) ms.*/\1/' | tail -1)
[[ "$r" == *PASS ]] && ok "single proof: latency ${lat:-?} ms, bit-exact vs CPU prover" || bad "single proof ($R/sha256.single.log)"
r=$(ae_host paper "$BIN/host_prover_pipe_full" 500 sha256 "$R/sha256.P.log" 300)
[[ "$r" == *PASS ]] && ok "pipelined prover: ${r% *} ms/proof (paper: 1.07), 500 proofs bit-exact" || bad "pipelined prover ($R/sha256.P.log)"
r=$(ae_host paper "$BIN/host_verifier_full_pipe_full" 500 sha256 "$R/sha256.V.log" 300)
[[ "$r" == *PASS ]] && ok "pipelined verifier: ${r% *} ms/proof (paper: 1.18), accepts honest, rejects corrupted" || bad "pipelined verifier ($R/sha256.V.log)"

echo "== 5. CPU baseline: SHA-256 prove (criterion; 20 s, and silent for about 5 minutes the first time, while the workspace compiles)"
( cd "$SW" && cargo bench --bench benchmark -- '^sha256_prove$' ) > "$R/cpu.log" 2>&1
t=$(tr '\n' ' ' < "$R/cpu.log" | sed -nE 's/.*sha256_prove +time: +\[[0-9.]+ ms ([0-9.]+) ms.*/\1/p')
[ -n "$t" ] && ok "CPU sha256_prove: $t ms (paper: 7.06)" || bad "CPU benchmark ($R/cpu.log)"
ae_gov_end

echo; echo "===== summary ====="; printf '%s\n' "${sum[@]}"
printf '%s\n' "${sum[@]}" | grep -q "^FAIL" && exit 1 || echo "kick-the-tires: all OK"
