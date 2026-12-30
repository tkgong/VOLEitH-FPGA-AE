# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The VOLE-ocity Authors
set top  $::env(NB_TOP)
set role $::env(NB_ROLE)
set W    $::env(NB_W)
if {$top eq "vliw_gate_eval"} { set def "-DUAES=3 -DUHASH=4"; set clk 8.333 } else { set def "-DUAES=3"; set clk 3.333 }
set flags "-I$W/src $def"
open_project -reset proj
set_top $top
foreach f {CommitHashHalf GgmDual gf128 ConsistencyHash VOLECommit shake PRG GateEval} {
    add_files $W/src/$f.cpp -cflags $flags -csimflags "-O2"
}
add_files -tb $W/tb/tb_${role}_hostmodel.cpp -cflags "$flags -O2"
add_files -tb $W/host/fs_transcript.cpp -cflags "$flags -O2"
open_solution -reset sol1 -flow_target vitis
set_part xcu280-fsvh2892-2L-e
create_clock -period $clk
puts "NOBOARD csynth start [clock format [clock seconds]]"
csynth_design
config_cosim -trace_level none -O -disable_dependency_check
puts "NOBOARD cosim start [clock format [clock seconds]]"
if {[catch {cosim_design} err]} { puts "NOBOARD cosim FAILED: $err" }
puts "NOBOARD cosim done [clock format [clock seconds]]"
exit
