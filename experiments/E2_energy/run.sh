#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The VOLE-ocity Authors
. "$(dirname "$0")/../../env.sh"
WHAT=${1:-all}; SET=${2:-both}
R=$AE/results/E2; mkdir -p "$R/logs"
ae_need_hosts; ae_need_depth
sudo -n true 2>/dev/null || { echo "E2 needs password-less sudo to read $RAPL/energy_uj" >&2; exit 1; }
rapl(){ sudo -n cat $RAPL/energy_uj $RAPL:0/energy_uj $RAPL:1/energy_uj 2>/dev/null | tr '\n' ' '; date +%s.%N; }
MAXE=$(sudo -n cat $RAPL/max_energy_range_uj)
watts(){ python3 - "$MAXE" "$@" <<'EOF'
import sys
mx = float(sys.argv[1]); a = list(map(float, sys.argv[2:6])); b = list(map(float, sys.argv[6:10]))
dt = b[3] - a[3]
d = [((b[i] - a[i]) % mx) / 1e6 / dt for i in range(3)]
print("pkg %.2f core %.2f sub1 %.2f dt %.1f" % (d[0], d[1], d[2], dt))
EOF
}
elec(){ timeout 30 xbutil examine -d $BDF -r electrical 2>/dev/null | awk '/^  Power  /{w=$3} /Internal FPGA Vcc  /{v=$5; a=$7} END{printf "%s,%s,%s", w, v, a}'; }
now(){ date +%s.%N; }
LIST=""
[ "$SET" != depth ] && LIST="$LIST paper:aes256:aes256_%s_interp:0.77:0.75 paper:spillhell:spillhell_%s:1.07:1.20 paper:sha256:sha256_%s:1.07:1.18 paper:sha3:sha3_%s:1.60:1.81 paper:merkle2:merkle2_%s:1.74:2.00"
[ "$SET" != paper ] && LIST="$LIST depth:merkle4:depth4_merkle_%s:3.34:3.88 depth:merkle8:depth8_merkle_%s:6.65:7.59 depth:merkle16:depth16_merkle_%s:13.0:14.9 depth:merkle32:depth32_merkle_%s:25.8:29.5"
ae_gov_begin; echo "governor during the run: $(ae_gov)" > "$R/governor.txt"
echo "RAPL zones: $(cat $RAPL/name) / $(cat $RAPL:0/name) / $(cat $RAPL:1/name)"

if [ "$WHAT" = cpu ] || [ "$WHAT" = all ]; then
  O=$R/power_cpu.txt; [ "$SET" = both ] && : > $O
  a=$(rapl); sleep 10; b=$(rapl); echo "CPU idle: $(watts $a $b)" | tee -a $O
  cd "$SW" || exit 1
  NT=$(( 2 * $(echo $LIST | wc -w) )); k=0
  echo "CPU: $NT measurements of about 35 s each (about $(( NT * 35 / 60 )) minutes); one line per measurement"
  for e in $LIST; do IFS=: read root c pat pp pv <<< "$e"
    for op in prove verify; do
      k=$((k+1)); echo "  [$k/$NT] CPU $root/$c $op: measuring ..."
      bn=$(printf "$pat" $op); L=$R/logs/cpu_$bn.log; : > $L
      env=(); [ $root = depth ] && env=(MK_BASE=$AE/circuits/merkle_depth/$c/$c MK_NAME=depth${c#merkle}_merkle)
      env "${env[@]}" cargo bench --bench benchmark -- "^${bn}\$" --profile-time 28 > $L 2>&1 &
      cp=$!
      for i in $(seq 1 600); do grep -aq "Profiling" $L && break; sleep 0.5; done
      grep -aq "Profiling" $L || echo "WARN $bn: criterion did not start" | tee -a $O
      sleep 4; a=$(rapl); sleep 15; b=$(rapl)
      kill -0 $cp 2>/dev/null || echo "WARN $bn: the loop ended inside the window" | tee -a $O
      echo "CPU $root/$c $op: $(watts $a $b)" | tee -a $O
      wait $cp; sleep 3
    done
  done
fi

if [ "$WHAT" = fpga ] || [ "$WHAT" = all ]; then
  O=$R/power_fpga.txt; [ "$SET" = both ] && : > $O
  echo "host wait mode: ${VOLE_WAIT:-spin}" | tee -a $O
  ae_host paper "$BIN/host_prover_pipe_full" 200 aes256 "$R/logs/warmup.log" 120 >/dev/null
  sleep 25
  a=$(rapl); sleep 8; b=$(rapl); s=""; for i in 1 2 3 4 5 6; do s="$s $(elec)"; sleep 1.4; done
  echo "FPGA idle (bitstream loaded, no kernel running): host $(watts $a $b) | card,V,A samples:$s" | tee -a $O
  NT=$(( 2 * $(echo $LIST | wc -w) )); k=0
  echo "FPGA: $NT measurements of about 1.5 minutes each (about $(( NT * 3 / 2 )) minutes); nothing is printed while one runs"
  for e in $LIST; do IFS=: read root c pat pp pv <<< "$e"
    for wl in P V; do
      k=$((k+1)); echo "  [$k/$NT] FPGA $root/$c $wl: 20 s settling, a short run to time the start-up, then a 50 s run under measurement ..."
      if [ $wl = P ]; then host=$BIN/host_prover_pipe_full; per=$pp; else host=$BIN/host_verifier_full_pipe_full; per=$pv; fi
      n=$(python3 -c "print(int(50000 / $per))")
      t0=$(now); ae_host $root "$host" 20 $c "$R/logs/fpga_${c}_$wl.pre.log" 300 >/dev/null; t1=$(now)
      pt=$(grep -aE "total [0-9.]+ ms +-> +[0-9.]+ ms/proof" "$R/logs/fpga_${c}_$wl.pre.log" | tail -1 | sed -E 's/.*total ([0-9.]+) ms.*/\1/')
      su=$(python3 -c "print('%.1f' % ($t1 - $t0 - ${pt:-0} / 1000.0))")
      sleep 5
      L=$R/logs/fpga_${c}_$wl.log; ts=$(now)
      ( cd "$AE/run/$root" && timeout 400 "$host" "$XCLBIN" $n $c > $L 2>&1 ) &
      hp=$!
      sleep $(python3 -c "print($su + 5)"); sa=$(now); a=$(rapl); sleep 9; b=$(rapl); s=""
      for i in $(seq 1 ${NS:-16}); do s="$s $(elec)"; sleep 1.4; done
      sb=$(now); alive=$(kill -0 $hp 2>/dev/null && echo yes || echo NO)
      wait $hp; rc=$?; te=$(now)
      [ $rc -eq 124 ] && { xbutil reset -d $BDF --force >/dev/null 2>&1; sleep 5; }
      ms=$(grep -aE "total [0-9.]+ ms +-> +[0-9.]+ ms/proof" $L | tail -1 | sed -E 's/.*total ([0-9.]+) ms.*-> +([0-9.]+) ms\/proof.*/\2/')
      st=$(grep -aE "^ *\[(PASS|FAIL)" $L | tail -1 | sed -E 's/^ *\[(PASS|FAIL).*/\1/')
      win=$(python3 -c "print('window [%.0f, %.0f] s of a %.0f s run, still running at its end: $alive' % ($sa - $ts, $sb - $ts, $te - $ts))")
      echo "FPGA $root/$c $wl: ms/proof ${ms:--} ${st:-rc$rc} | host $(watts $a $b) | card,V,A samples:$s | $win" | tee -a $O
      sleep 20
    done
  done
fi
ae_gov_end
python3 "$AE/experiments/E2_energy/report.py"
