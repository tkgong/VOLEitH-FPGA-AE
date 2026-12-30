#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The VOLE-ocity Authors
AE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
export AE
export XCLBIN=${XCLBIN:-$AE/fpga/bitstream/prover.xclbin}
export BIN=$AE/fpga/bin
export BIN_LEGACY=$AE/fpga/bin_legacy
export SW=$AE/baseline/edge/schmivitz
export PATH=$HOME/.cargo/bin:$PATH
export VOLE_WAIT=${VOLE_WAIT-b}
XRT_SETUP=${XRT_SETUP:-/opt/xilinx/xrt/setup.sh}
[ -f "$XRT_SETUP" ] && source "$XRT_SETUP" >/dev/null 2>&1
if [ -z "$BDF" ]; then
  BDF=$(xbutil examine 2>/dev/null | sed -n 's/^\[\([0-9a-f:.]*\)\].*u280.*/\1/p' | head -1)
  export BDF=${BDF:-0000:01:00.1}
fi
RAPL=/sys/class/powercap/intel-rapl:0

ae_gov() { cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_governor 2>/dev/null; }
ae_gov_begin() {
  AE_GOV_PREV=$(ae_gov)
  if [ "$AE_GOV_PREV" != performance ]; then
    echo performance | sudo -n tee /sys/devices/system/cpu/cpu*/cpufreq/scaling_governor >/dev/null 2>&1
    [ "$(ae_gov)" = performance ] || echo "WARNING: cpufreq governor is '$(ae_gov)' and could not be changed (no sudo). Under 'ondemand' the CPU baseline is ~50% slower and every speedup is inflated." >&2
  fi
  trap ae_gov_end EXIT
  echo "governor: $(ae_gov)   $(date)"
}
ae_gov_end() {
  trap - EXIT
  if [ -n "$AE_GOV_PREV" ] && [ "$AE_GOV_PREV" != "$(ae_gov)" ]; then
    echo "$AE_GOV_PREV" | sudo -n tee /sys/devices/system/cpu/cpu*/cpufreq/scaling_governor >/dev/null 2>&1
    echo "governor restored: $(ae_gov)"
  fi
}
ae_host() {
  local out rc v st
  out=$(cd "$AE/run/$1" && timeout "${6:-900}" "$2" "$XCLBIN" "$3" "$4" 2>&1); rc=$?
  mkdir -p "$(dirname "$5")"; echo "$out" > "$5"
  if [ $rc -eq 124 ]; then
    echo "  timed out -> xbutil reset -d $BDF --force" >&2; xbutil reset -d "$BDF" --force >/dev/null 2>&1; sleep 5
  fi
  v=$(echo "$out" | grep -aE "total [0-9.]+ ms +-> +[0-9.]+ ms/proof" | tail -1 | sed -E 's/.*-> +([0-9.]+) ms\/proof.*/\1/')
  st=$(echo "$out" | grep -aE "^ *\[(PASS|FAIL)" | tail -1 | sed -E 's/^ *\[(PASS|FAIL).*/\1/')
  echo "${v:--} ${st:-rc$rc}"
}
ae_need_hosts() {
  [ -x "$BIN/host_prover_pipe_full" ] && [ -x "$BIN_LEGACY/host_prover_pipe" ] || { echo "hosts not built -> fpga/build_hosts.sh"; bash "$AE/fpga/build_hosts.sh" >/dev/null || exit 1; }
}
ae_need_depth() {
  [ -e "$AE/circuits/merkle_depth/merkle32/vectors/merkle32_vliw_schedule.txt" ] || { echo "unpacking the per-depth Merkle circuits (766 MB)"; bash "$AE/circuits/merkle_depth/unpack.sh" >/dev/null; }
}
