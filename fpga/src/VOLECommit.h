// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The VOLE-ocity Authors
#ifndef VOLEITH_VOLE_COMMIT_H
#define VOLEITH_VOLE_COMMIT_H

#include "ap_int.h"

static const int VC_TAU = 16;
static const int VC_DEPTH = 8;
static const int VC_LEAVES_PER = 256;
static const int VC_LEAVES = VC_TAU * VC_LEAVES_PER;
static const int VC_NCORR = VC_TAU - 1;
#ifdef VC_CACHE_CHUNKS_OVERRIDE
static const int VC_CACHE_CHUNKS = VC_CACHE_CHUNKS_OVERRIDE;
#else
static const int VC_CACHE_CHUNKS = 48;
#endif
static const int VC_TILE_CHUNKS  = VC_CACHE_CHUNKS / 2;
static const int VC_MAX_CHUNKS   = VC_CACHE_CHUNKS;
static const int VC_MAX_LHAT     = VC_CACHE_CHUNKS * 512;
static const int VC_GOLD_MAX_CHUNKS = 2048;
static const int VC_V_FRACTIONS = 128;
#ifndef UAES
#define UAES 2
#endif
#if UAES >= 6
#define NAES 24
#elif UAES >= 5
#define NAES 20
#elif UAES >= 4
#define NAES 16
#elif UAES >= 3
#define NAES 12
#elif UAES >= 2
#define NAES 8
#else
#define NAES 4
#endif
#define VC_DO_PRAGMA_(x) _Pragma(#x)
#define VC_DO_PRAGMA(x) VC_DO_PRAGMA_(x)
static const int VC_PE = UAES;

void ggm_expand(ap_uint<128> root, ap_uint<128> iv,
                ap_uint<128> leaf_keys[VC_LEAVES]);
void h0_hcom(const ap_uint<128> leaf_keys[VC_LEAVES], ap_uint<128> iv,
             ap_uint<128> seeds[VC_LEAVES], ap_uint<256>& h_com_out);
void convert_vole(const ap_uint<128> seeds[VC_LEAVES], ap_uint<128> iv, int l_hat,
                  ap_uint<512> u_out[VC_GOLD_MAX_CHUNKS],
                  ap_uint<512> V_out[VC_V_FRACTIONS * VC_GOLD_MAX_CHUNKS],
                  ap_uint<512> c_out[VC_NCORR * VC_GOLD_MAX_CHUNKS]);

void vole_commit(ap_uint<128> root, ap_uint<128> iv, int l_hat,
                 ap_uint<512> u_out[VC_GOLD_MAX_CHUNKS],
                 ap_uint<512> V_out[VC_V_FRACTIONS * VC_GOLD_MAX_CHUNKS],
                 ap_uint<512> c_out[VC_NCORR * VC_GOLD_MAX_CHUNKS],
                 ap_uint<256>& h_com_out);

void vole_commit_top(ap_uint<128> root, ap_uint<128> iv, int l_hat,
                     ap_uint<512>* u, ap_uint<512>* V, ap_uint<512>* c,
                     ap_uint<256>* h_com);

#endif
