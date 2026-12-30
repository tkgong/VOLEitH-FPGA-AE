// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The VOLE-ocity Authors
#ifndef GGM_DUAL_H
#define GGM_DUAL_H
#include <ap_int.h>
#include "VOLECommit.h"

static const int GGM_HALVES      = 2;
static const int GGM_HALF_TAU    = VC_TAU / GGM_HALVES;
static const int GGM_HALF_LEAVES = GGM_HALF_TAU * VC_LEAVES_PER;

void ggm_half(int half, ap_uint<128> root, ap_uint<128> iv,
              ap_uint<128>* seeds_half, ap_uint<256>* com_i_half);

void ggm_half_core(int half, ap_uint<128> root, ap_uint<128> iv,
                   ap_uint<128> sd_out[GGM_HALF_LEAVES],
                   ap_uint<256> ci_out[GGM_HALF_TAU]);

extern ap_uint<64> m5_S[25];
void h0_leaf_sweep(const ap_uint<128> cur[GGM_HALF_LEAVES], ap_uint<128> iv,
                   ap_uint<128>* sd_out, ap_uint<256>* coms, int svc);

void ggm_half_core_gen(int recon, int half, ap_uint<128> root, ap_uint<128> iv,
                       const ap_uint<128>* pdecom, const ap_uint<8>* delta,
                       ap_uint<128> sd_out[GGM_HALF_LEAVES],
                       ap_uint<256> ci_out[GGM_HALF_TAU]);

void ggm_half_reconstruct(const ap_uint<128> pdecom[GGM_HALF_TAU * VC_DEPTH],
                          const ap_uint<8> delta[GGM_HALF_TAU],
                          ap_uint<128> iv,
                          ap_uint<128> sd_out[GGM_HALF_LEAVES]);

void combine_hcom(const ap_uint<256> com_i[VC_TAU], ap_uint<256>& h_com);

#endif
