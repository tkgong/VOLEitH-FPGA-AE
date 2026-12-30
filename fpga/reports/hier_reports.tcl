# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The VOLE-ocity Authors
set dcp [lindex $argv 0]
set out [lindex $argv 1]
file mkdir $out
open_checkpoint $dcp
foreach cu {CH0 CH1 ge} {
  report_utilization -hierarchical -hierarchical_depth 4 -cells [get_cells level0_i/ulp/$cu] -file $out/hier_util_$cu.rpt
}
report_utilization -hierarchical -hierarchical_depth 3 -file $out/hier_util_top.rpt
report_power -hier all -hierarchical_depth 5 -file $out/power_routed.rpt
close_design
