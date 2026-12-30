# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The VOLE-ocity Authors
proc _cu_pblock {name cell crRange ce_lo ce_hi div_lo div_hi ctrl_lo ctrl_hi} {
    create_pblock $name
    add_cells_to_pblock [get_pblocks $name] [get_cells $cell]
    resize_pblock [get_pblocks $name] -add $crRange
    resize_pblock [get_pblocks $name] -add "BUFGCE_X0Y${ce_lo}:BUFGCE_X0Y${ce_hi}"
    resize_pblock [get_pblocks $name] -add "BUFGCE_DIV_X0Y${div_lo}:BUFGCE_DIV_X0Y${div_hi}"
    resize_pblock [get_pblocks $name] -add "BUFGCTRL_X0Y${ctrl_lo}:BUFGCTRL_X0Y${ctrl_hi}"
    set_property IS_SOFT FALSE [get_pblocks $name]
    puts "PBLOCK $name: $crRange + BUFGCE ${ce_lo}-${ce_hi}"
}
_cu_pblock pblock_ge  level0_i/ulp/ge  {CLOCKREGION_X0Y0:CLOCKREGION_X5Y3}     0  95   0 15   0 31
_cu_pblock pblock_CH0 level0_i/ulp/CH0 {CLOCKREGION_X0Y4:CLOCKREGION_X6Y7}    96 191  16 31  32 63
_cu_pblock pblock_CH1 level0_i/ulp/CH1 {CLOCKREGION_X0Y8:CLOCKREGION_X6Y11} 192 287  32 47  64 95
puts "PBLOCKS: X6-X7 reserved for shell"

set _att [get_cells -hierarchical -filter {NAME =~ */vge_attach_U0}]
if {[llength $_att] != 1} { error "vge_attach pin: expected exactly 1 cell, got [llength $_att]" }
create_pblock pblock_ge_attach
add_cells_to_pblock [get_pblocks pblock_ge_attach] $_att
resize_pblock [get_pblocks pblock_ge_attach] -add {CLOCKREGION_X0Y0:CLOCKREGION_X3Y3}
resize_pblock [get_pblocks pblock_ge_attach] -add {BUFGCE_X0Y0:BUFGCE_X0Y95}
resize_pblock [get_pblocks pblock_ge_attach] -add {BUFGCE_DIV_X0Y0:BUFGCE_DIV_X0Y15}
resize_pblock [get_pblocks pblock_ge_attach] -add {BUFGCTRL_X0Y0:BUFGCTRL_X0Y31}
set_property IS_SOFT FALSE [get_pblocks pblock_ge_attach]
puts "PBLOCK pblock_ge_attach: vge_attach pinned to CR X0-X3 (off the X4-X5 corridor)"
