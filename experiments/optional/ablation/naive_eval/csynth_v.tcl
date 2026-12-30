# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The VOLE-ocity Authors

open_project -reset naive_verify_syn
set_top EvalCircuitVerify
add_files naive_eval_verify.cpp
open_solution -reset sol1
set_part xcu280-fsvh2892-2L-e
create_clock -period 7.692
csynth_design
exit
