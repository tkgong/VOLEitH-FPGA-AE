// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The VOLE-ocity Authors
#ifndef VOLEITH_GATE_EVAL_H
#define VOLEITH_GATE_EVAL_H

#include "ap_int.h"
#include "hls_stream.h"

static const int GE_MAX_WIRES = 160000;
static const int GE_GF128_BITS = 128;
static const int GE_VOLE_WORD_BITS = 512;
static const int GE_OP_XOR = 0;
static const int GE_OP_AND = 1;
static const int GE_SHA256_AND_COUNT = 22573;
static const int GE_SHA256_STEPS = 135073;
static const int GE_SHA256_ELLHAT_CHUNKS = 47;
static const int GE_ACC_LANES = 16;
static const int GE_CONST_ZERO_WIRE = GE_MAX_WIRES - 2;
static const int GE_CONST_ONE_WIRE = GE_MAX_WIRES - 1;
static const int BGE_BANKS = 16;
static const int BGE_BANK_DEPTH = 128;
static const int BGE_OP_XOR = 0;
static const int BGE_OP_AND = 1;
static const int BGE_OP_XORC = 2;

static const int VGE_LANES = 4;
static const int VGE_AND_LANE = 3;
static const int VGE_BANK_DEPTH = 2048;
static const int VGE_ADDR_BITS = 11;
static const int VGE_FWD_DEPTH = 8;
static const int VGE_MAX_BUNDLES = 1 << 22;
static const int VGE_TERM_CACHE = 65536;
static const int VGE_MAX_AND = 65536;
static const int VGE_MAX_PRELOAD = 8192;
static const int VGE_MAX_ELLHAT_CHUNKS = 1 << 16;
static const int VGE_OP_NOP = 0;
static const int VGE_OP_XOR = 1;
static const int VGE_OP_XORC = 2;
static const int VGE_OP_AND = 3;
static const int VGE_XOP_SPILL = 1;
static const int VGE_XOP_FILL = 2;
static const int VGE_XOP_PLOAD = 3;
static const int VGE_LANE_BITS = 48;
static const int VGE_BUNDLE_BITS = VGE_LANE_BITS * VGE_LANES;

typedef ap_uint<VGE_BUNDLE_BITS> vge_bundle_t;

struct vge_lane_dec_t {
    ap_uint<2> op;
    ap_uint<1> ext;
    ap_uint<2> s0_bank;
    ap_uint<VGE_ADDR_BITS> s0_addr;
    ap_uint<2> s1_bank;
    ap_uint<VGE_ADDR_BITS> s1_addr;
    ap_uint<1> constant;
    ap_uint<VGE_ADDR_BITS> dst_addr;
};

inline vge_lane_dec_t vge_decode_lane(vge_bundle_t bundle, int lane) {
#pragma HLS inline
    ap_uint<VGE_LANE_BITS> f = bundle.range(VGE_LANE_BITS * lane + VGE_LANE_BITS - 1,
                                            VGE_LANE_BITS * lane);
    vge_lane_dec_t d;
    d.op = f.range(1, 0);
    d.s0_bank = f.range(3, 2);
    d.s0_addr = f.range(14, 4);
    d.s1_bank = f.range(16, 15);
    d.s1_addr = f.range(27, 17);
    d.constant = f[28];
    d.dst_addr = f.range(39, 29);
    d.ext = f[40];
    return d;
}

inline void vge_encode_lane(
    vge_bundle_t& bundle,
    int lane,
    int op,
    int s0_bank, int s0_addr,
    int s1_bank, int s1_addr,
    int constant,
    int dst_addr
) {
    ap_uint<VGE_LANE_BITS> f = 0;
    if (op >= 4) { f[40] = 1; op -= 3; }
    f.range(1, 0) = op;
    f.range(3, 2) = s0_bank;
    f.range(14, 4) = s0_addr;
    f.range(16, 15) = s1_bank;
    f.range(27, 17) = s1_addr;
    f[28] = constant;
    f.range(39, 29) = dst_addr;
    bundle.range(VGE_LANE_BITS * lane + VGE_LANE_BITS - 1, VGE_LANE_BITS * lane) = f;
}

struct ge_xor_gate_t {
    ap_uint<32> in1;
    ap_uint<32> in2;
    ap_uint<32> out;
};

struct ge_and_gate_t {
    ap_uint<32> in1;
    ap_uint<32> in2;
    ap_uint<32> out;
};

struct ge_step_t {
    ap_uint<1> op;
    ap_uint<32> idx;
};

struct ge_accum_t {
    ap_uint<128> a0_tilde;
    ap_uint<128> a1_tilde;
    ap_uint<32> private_pos;
    ap_uint<32> vole_pos;
    ap_uint<32> challenge_pos;
};

struct ge_bank_cmd_t {
    ap_uint<2> op;
    ap_uint<4> src0_bank;
    ap_uint<8> src0_off;
    ap_uint<4> src1_bank;
    ap_uint<8> src1_off;
    ap_uint<4> dst_bank;
    ap_uint<8> dst_off;
    ap_uint<1> constant;
    ap_uint<32> vole_idx;
};

void gate_eval(
    const ge_step_t* schedule,
    int num_steps,
    const ge_xor_gate_t* xor_gates,
    const ge_and_gate_t* and_gates,
    const ap_uint<512>* private_bits,
    int private_start,
    int private_count,
    const ap_uint<512>* u,
    const ap_uint<512>* V,
    const ap_uint<128>* challenges,
    int ellhat_chunks,
    ap_uint<512>* wire_value,
    ap_uint<128>* wire_mask,
    ap_uint<512>* d,
    ge_accum_t* out
);

void gate_eval_top(
    const ge_step_t* schedule,
    int num_steps,
    const ge_xor_gate_t* xor_gates,
    const ge_and_gate_t* and_gates,
    const ap_uint<512>* private_bits,
    int private_start,
    int private_count,
    const ap_uint<512>* u,
    const ap_uint<512>* V,
    const ap_uint<128>* challenges,
    int ellhat_chunks,
    ap_uint<512>* wire_value,
    ap_uint<128>* wire_mask,
    ap_uint<512>* d,
    ge_accum_t* out
);

void gate_eval_naive_latency_top(
    const ge_step_t* schedule,
    int num_steps,
    const ge_xor_gate_t* xor_gates,
    const ge_and_gate_t* and_gates,
    const ap_uint<512>* private_bits,
    int private_start,
    int private_count,
    const ap_uint<512>* u,
    const ap_uint<512>* V,
    const ap_uint<128>* challenges,
    int ellhat_chunks,
    ap_uint<512>* d,
    ge_accum_t* out
);

void banked_gate_eval(
    const ge_bank_cmd_t* commands,
    int num_commands,
    int bank_depth,
    const ap_uint<512>* private_bits,
    int private_count,
    const ap_uint<512>* u,
    const ap_uint<512>* V,
    const ap_uint<128>* challenges,
    int ellhat_chunks,
    ap_uint<512>* d,
    ge_accum_t* out
);

void banked_gate_eval_latency_top(
    const ge_bank_cmd_t* commands,
    int num_commands,
    int bank_depth,
    const ap_uint<512>* private_bits,
    int private_count,
    const ap_uint<512>* u,
    const ap_uint<512>* V,
    const ap_uint<128>* challenges,
    int ellhat_chunks,
    ap_uint<512>* d,
    ge_accum_t* out
);

extern "C" void vliw_gate_eval(
    const vge_bundle_t* bundles,
    int num_bundles,
    int num_ands,
    const ap_uint<512>* private_bits,
    int private_count,
    const ap_uint<512>* u,
    const ap_uint<512>* V,
    ap_uint<128> chi,
    int ellhat_chunks,
    ap_uint<512>* d,
    ap_uint<512>* terms,
    ge_accum_t* out,
    int pass,
    volatile ap_uint<512>* fsdb, ap_uint<512>* mst, ap_uint<512>* vt0p, ap_uint<512>* vt1p,
    ap_uint<512>* utp, ap_uint<512>* d2, ap_uint<32> epoch,
    const ap_uint<512>* spill
);

void vliw_gate_eval_latency_top(
    const vge_bundle_t* bundles,
    int num_bundles,
    int num_ands,
    const ap_uint<512>* private_bits,
    int private_count,
    const ap_uint<512>* u,
    const ap_uint<512>* V,
    ap_uint<128> chi,
    int ellhat_chunks,
    ap_uint<512>* d,
    ge_accum_t* out
);

#endif
