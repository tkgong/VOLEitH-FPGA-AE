// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The VOLE-ocity Authors
#ifndef COMMIT_HASH_HALF_H
#define COMMIT_HASH_HALF_H
#include <ap_int.h>
#include "hls_stream.h"
#include "VOLECommit.h"
#include "GgmDual.h"

static const int GGM_HALF_FRACS  = GGM_HALF_TAU * 8;
static const int GGM_HALF_NCORR  = 8;
static const int GGM_HALF_VTILDA = (GGM_HALF_FRACS * 144) / 256;

void convert_half(int half, const ap_uint<128> seeds_half[GGM_HALF_LEAVES + VC_PE],
                  ap_uint<512> u0_io[VC_MAX_CHUNKS], ap_uint<128> iv, int l_hat,
                  ap_uint<512> u_out[VC_MAX_CHUNKS],
                  ap_uint<512> V_half[GGM_HALF_FRACS * VC_MAX_CHUNKS],
                  ap_uint<512> c_half[GGM_HALF_NCORR * VC_MAX_CHUNKS],
                  int c_lo = 0, int c_hi = -1);

void volehash_half(int half,
                   ap_uint<512> V_oc[2 * GGM_HALF_FRACS * VC_TILE_CHUNKS],
                   ap_uint<512> u_oc[2 * VC_TILE_CHUNKS], int cur,
                   int l, int l_hat,
                   ap_uint<128> r0, ap_uint<128> r1, ap_uint<128> r2, ap_uint<128> r3,
                   ap_uint<128> s0, ap_uint<128> s1,
                   ap_uint<256> v_tilda_half[GGM_HALF_VTILDA], ap_uint<8> u_tilda[144],
                   int c_lo, int c_hi, bool first, bool last,
                   bool do_blocks,
                   hls::stream<ap_uint<256> > &pfsLo,
                   hls::stream<ap_uint<256> > &pfsHi, int pf_tn);

void merge_hv(const ap_uint<256> v_tilda_h0[GGM_HALF_VTILDA],
              const ap_uint<256> v_tilda_h1[GGM_HALF_VTILDA], ap_uint<256>& h_v_out);

#define CH5_W_DBA   0
#define CH5_W_DBB   1
#define CH5_W_DBC   2
#define CH5_W_DBV   5
#define CH5_W_CH1   3
#define CH5_W_COMS  8
#define CH5_W_SLABS 16
extern "C" void commit_hash_half(int mode, int half, ap_uint<128> root, ap_uint<128> iv, int l, int l_hat,
                      ap_uint<128> r0, ap_uint<128> r1, ap_uint<128> r2, ap_uint<128> r3,
                      ap_uint<128> s0, ap_uint<128> s1,
                      ap_uint<128>* seeds_io, ap_uint<512>* u0_io,
                      ap_uint<512>* u, ap_uint<512>* V, ap_uint<512>* c,
                      ap_uint<256>* com_i_half, ap_uint<256>* v_tilda_half,
                      ap_uint<8>* u_tilda,
                      ap_uint<128> mu_lo, ap_uint<128> mu_hi, ap_uint<32> epoch,
                      ap_uint<512>* scratch,
                      const ap_uint<256>* Vpf, const ap_uint<256>* upf);

#endif
