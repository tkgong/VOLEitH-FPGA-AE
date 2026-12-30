#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The VOLE-ocity Authors
STAGES=("$@"); set --
FLOW=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
. "$FLOW/../../env.sh"
PLATFORM=${PLATFORM:-xilinx_u280_gen3x16_xdma_1_202211_1}
WORK=${WORK:-$FLOW/work}
VITIS=${VITIS:-/opt/xilinx/Vitis/2023.2}
if ! command -v v++ >/dev/null 2>&1; then
  if [ -f "$VITIS/settings64.sh" ]; then source "$VITIS/settings64.sh" >/dev/null 2>&1
  elif [ -x "$VITIS/bin/v++" ]; then export XILINX_VITIS=$VITIS PATH=$VITIS/bin:$PATH; fi
fi
if ! command -v vivado >/dev/null 2>&1 && [ -x "${VITIS/Vitis/Vivado}/bin/vivado" ]; then export PATH=${VITIS/Vitis/Vivado}/bin:$PATH; fi
[ ${#STAGES[@]} -eq 0 ] && STAGES=(check hls link package report)

case "$WORK$FLOW" in *" "*) echo "the artifact path and WORK must not contain spaces (Vivado hook paths): '$FLOW' '$WORK'"; exit 1;; esac
X=$WORK/_x.hw.$PLATFORM
B=$WORK/build_dir.hw.$PLATFORM
NEW=$B/prover.xclbin
IMP=$X/reports/link/imp
DCP=$X/link/vivado/vpl/prj/prj.runs/impl_1/level0_wrapper_postroute_physopt.dcp

mk()   { make -C "$WORK" -f "$FLOW/Makefile" FLOW="$FLOW" PLATFORM="$PLATFORM" "$@"; }
hms()  { printf '%dh%02dm%02ds' $(($1 / 3600)) $(($1 % 3600 / 60)) $(($1 % 60)); }
note() { echo "$(date '+%F %T')  $*" >> "$WORK/logs/STATUS"; }

st_check() {
  local bad=0 v p free mem
  if command -v v++ >/dev/null 2>&1; then
    v=$(v++ --version 2>/dev/null | grep -oE 'v20[0-9]{2}\.[0-9]' | head -1)
    [ "$v" = v2023.2 ] && echo "[ok] v++ $v" || echo "[note] v++ $v; the shipped bitstream was built with v2023.2 (results of another version will differ, and ucs_preplace.tcl names cells of the 2023.2 shell netlist)"
  else echo "[FAIL] v++ not found: put it on PATH or set VITIS=<Vitis 2023.2 installation>"; bad=1; fi
  command -v vivado >/dev/null 2>&1 && echo "[ok] $(vivado -version 2>/dev/null | head -1)" || { echo "[FAIL] vivado not found"; bad=1; }
  p=""; for d in ${PLATFORM_REPO_PATHS//:/ } /opt/xilinx/platforms; do [ -f "$d/$PLATFORM/$PLATFORM.xpfm" ] && p=$d/$PLATFORM; done
  [ -n "$p" ] && echo "[ok] platform $p" || { echo "[FAIL] platform $PLATFORM not found in /opt/xilinx/platforms or PLATFORM_REPO_PATHS (package xilinx-u280-gen3x16-xdma-1-202211-1-dev)"; bad=1; }
  free=$(df -BG --output=avail "$WORK" | tail -1 | tr -dc 0-9)
  [ "$free" -ge 10 ] && echo "[ok] $free GB free in $WORK (the build writes 8 GB)" || { echo "[FAIL] $free GB free in $WORK; the build writes 8 GB"; bad=1; }
  mem=$(awk '/MemTotal/{printf "%d", $2 / 1048576}' /proc/meminfo)
  [ "$mem" -ge 60 ] && echo "[ok] $mem GB memory (peak use 52 GB)" || echo "[note] $mem GB memory; the reference build peaked at 52 GB on a 64 GB machine"
  echo "     $(nproc) hardware threads; Vivado is limited to 8 by place_pre.tcl"
  return $bad
}

st_hls() {
  mkdir -p "$WORK/src" && cp -p -u "$AE"/fpga/src/* "$WORK/src/" || return 1
  mk hls || return 1
  local k a b
  for k in commit_hash_half vliw_gate_eval; do
    a=$X/reports/$k/hls_reports/${k}_csynth.rpt; b=$AE/fpga/reports/${k}_csynth.rpt
    if [ -f "$a" ] && diff <(grep -v '^\* Date:' "$a") <(grep -v '^\* Date:' "$b") >/dev/null; then
      echo "[ok] $k: HLS synthesis report identical to the one of the shipped build"
    else
      echo "[differs] $k: HLS synthesis report differs from fpga/reports/${k}_csynth.rpt (other tool version or changed sources): $a"
    fi
  done
}

st_link()    { mk link; }

st_package() {
  mk package || return 1
  cp "$NEW" "$AE/fpga/bitstream/prover_rebuilt.xclbin" && echo "new bitstream: fpga/bitstream/prover_rebuilt.xclbin  ($(md5sum "$NEW" | cut -c1-12)…, $(du -h "$NEW" | cut -f1))"
  echo "use it with:   XCLBIN=\$PWD/fpga/bitstream/prover_rebuilt.xclbin ./kick_the_tires.sh      (the same for run_all.sh)"
}

collect() {
  local RP=$WORK/reports T k
  [ -f "$IMP/impl_1_kernel_util_routed.rpt" ] || { echo "no post-route reports in $IMP: run the link stage first"; return 1; }
  mkdir -p "$RP"
  cp "$IMP"/impl_1_{full,kernel,slr}_util_routed.rpt "$RP/"
  T=$IMP/impl_1_hw_bb_locked_timing_summary_postroute_physopted.rpt; [ -f "$T" ] || T=$IMP/impl_1_hw_bb_locked_timing_summary_routed.rpt
  sed '/^| Timing Details/,$d' "$T" > "$RP/timing_summary_final.rpt"
  [ -f "$B/prover.link.xclbin.info" ] && cp "$B/prover.link.xclbin.info" "$RP/xclbin.info"
  for k in commit_hash_half vliw_gate_eval; do cp "$X/reports/$k/hls_reports/${k}_csynth.rpt" "$RP/" 2>/dev/null; done
  return 0
}

st_report() {
  collect || return 1
  python3 "$FLOW/check_build.py" "$WORK/reports" "$AE/fpga/reports"; local rc=$?
  echo; echo "---- Table 4 from the new build ($WORK/reports)"
  python3 "$AE/fpga/reports/table4.py" "$WORK/reports"
  [ -f "$WORK/reports/hier_util_ge.rpt" ] || echo "(block rows: run the table4 stage)"
  return $rc
}

st_table4() {
  collect || return 1
  [ -f "$DCP" ] || { echo "routed checkpoint missing: $DCP"; return 1; }
  vivado -mode batch -nojournal -log "$WORK/logs/hier_vivado.log" -source "$AE/fpga/reports/hier_reports.tcl" -tclargs "$DCP" "$WORK/reports" > /dev/null || { echo "vivado failed: $WORK/logs/hier_vivado.log"; return 1; }
  python3 "$AE/fpga/reports/table4.py" "$WORK/reports"
}

st_test() {
  [ -f "$NEW" ] || { echo "no bitstream at $NEW"; return 1; }
  XCLBIN=$NEW bash "$AE/kick_the_tires.sh"
}

for s in "${STAGES[@]}"; do
  case "$s" in
    status)
      [ -f "$WORK/logs/STATUS" ] && cat "$WORK/logs/STATUS" || echo "no build in $WORK"
      [ -f "$WORK/logs/link.log" ] && grep -aE "^\[[0-9:]+\] (Starting|Finished|Run vpl)|AUTO-FREQ|^ERROR" "$WORK/logs/link.log" | tail -4
      continue;;
    clean)
      if [ -f "$WORK/logs/STATUS" ] || [ ! -e "$WORK" ]; then rm -rf "$WORK"; echo "removed $WORK"; else echo "$WORK was not created by this script; not removed"; exit 1; fi
      continue;;
    check|hls|link|package|report|table4|test) ;;
    *) echo "unknown stage '$s'"; echo "stages: check hls link package report | table4 test status clean (no argument = check hls link package report)"; exit 1;;
  esac
  mkdir -p "$WORK/logs"
  echo; echo "==== $s    $(date)"; note "$s start"; t0=$SECONDS
  ( set -o pipefail; "st_$s" 2>&1 | tee "$WORK/logs/$s.log" ); rc=$?
  if [ $rc -eq 0 ]; then note "$s done   $(hms $((SECONDS - t0)))"; echo "==== $s done in $(hms $((SECONDS - t0)))"
  else note "$s FAILED rc=$rc   $(hms $((SECONDS - t0)))"; echo "==== $s FAILED (rc=$rc); log: $WORK/logs/$s.log"; exit $rc; fi
done
