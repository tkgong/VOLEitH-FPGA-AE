# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The VOLE-ocity Authors

SHELL    := /bin/bash
PLATFORM ?= xilinx_u280_gen3x16_xdma_1_202211_1
FLOW     ?= $(patsubst %/,%,$(dir $(abspath $(lastword $(MAKEFILE_LIST)))))

TEMP_DIR  := ./_x.hw.$(PLATFORM)
BUILD_DIR := ./build_dir.hw.$(PLATFORM)
PKG_DIR   := ./package.hw
VPP       := v++ -t hw --platform $(PLATFORM) --temp_dir $(TEMP_DIR) --save-temps

HDRS := $(wildcard src/*.h) $(wildcard src/*.hpp)

CH_SRCS := src/CommitHashHalf.cpp src/GgmDual.cpp src/gf128.cpp src/ConsistencyHash.cpp \
           src/VOLECommit.cpp src/shake.cpp src/PRG.cpp
CH_XO   := $(TEMP_DIR)/commit_hash_half.xo

GE_SRCS := src/GateEval.cpp src/gf128.cpp
GE_XO   := $(TEMP_DIR)/vliw_gate_eval.xo

LINK   := $(BUILD_DIR)/prover.link.xclbin
XCLBIN := $(BUILD_DIR)/prover.xclbin
FLOORPLAN := $(FLOW)/place_pre.tcl $(FLOW)/ucs_preplace.tcl $(FLOW)/ge_pblock.tcl

.PHONY: all hls link package
all: package
hls: $(CH_XO) $(GE_XO)
link: $(LINK)
package: $(XCLBIN)

$(CH_XO): $(CH_SRCS) $(HDRS)
	mkdir -p $(TEMP_DIR)
	$(VPP) -c -Isrc -D UAES=3 -k commit_hash_half -o $@ $(CH_SRCS)

$(GE_XO): $(GE_SRCS) $(HDRS)
	mkdir -p $(TEMP_DIR)
	$(VPP) -c -Isrc -D UAES=3 -D UHASH=4 --hls.clock 120000000:vliw_gate_eval -k vliw_gate_eval -o $@ $(GE_SRCS)

link_prover.cfg: $(FLOW)/link_prover.cfg
	sed 's#@FLOW@#$(FLOW)#g' $< > $@

$(LINK): $(CH_XO) $(GE_XO) link_prover.cfg $(FLOORPLAN)
	mkdir -p $(BUILD_DIR)
	$(VPP) -l --config link_prover.cfg -o $@ $(CH_XO) $(GE_XO)

$(XCLBIN): $(LINK)
	$(VPP) -p $(LINK) --package.out_dir $(PKG_DIR) -o $@
