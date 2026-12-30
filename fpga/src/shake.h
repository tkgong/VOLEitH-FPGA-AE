// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The VOLE-ocity Authors
#ifndef VOLEITH_SHAKE_H
#define VOLEITH_SHAKE_H

#include "ap_int.h"

#ifndef UHASH
#define UHASH 12
#endif
#if UHASH >= 24
#define KECCAK_II 1
#elif UHASH >= 12
#define KECCAK_II 2
#elif UHASH >= 8
#define KECCAK_II 3
#elif UHASH >= 6
#define KECCAK_II 4
#elif UHASH >= 5
#define KECCAK_II 5
#elif UHASH >= 4
#define KECCAK_II 6
#elif UHASH >= 3
#define KECCAK_II 8
#elif UHASH >= 2
#define KECCAK_II 12
#else
#define KECCAK_II 24
#endif
#define DO_PRAGMA_(x) _Pragma(#x)
#define DO_PRAGMA(x) DO_PRAGMA_(x)

#if KECCAK_II <= 2
#define KECCAK_CALL_II 1
#elif KECCAK_II <= 4
#define KECCAK_CALL_II 2
#elif KECCAK_II <= 6
#define KECCAK_CALL_II 3
#elif KECCAK_II <= 8
#define KECCAK_CALL_II 4
#elif KECCAK_II <= 12
#define KECCAK_CALL_II 6
#else
#define KECCAK_CALL_II 12
#endif

void keccak_f1600(ap_uint<64> A[25]);

void h0_shake128(ap_uint<128> key, ap_uint<128> iv, ap_uint<128>& seed, ap_uint<256>& com);

void shake128_coms(const ap_uint<256>* coms, int n_coms, ap_uint<256>& out);

void shake128_coms_x8(const ap_uint<256>* coms, ap_uint<256> out[8]);

void compute_hcom(const ap_uint<256>* coms, ap_uint<256>& h_com);

struct Shake128Inc {
    ap_uint<64> A[25];
    ap_uint<5>  lpos;
};
void shake_inc_init(Shake128Inc& s);
void shake_inc_lane(Shake128Inc& s, ap_uint<64> lane);
void shake_inc_fin(Shake128Inc& s, ap_uint<64> tail, int ntail,
                   ap_uint<8> domain, ap_uint<8> out[96]);

#endif
