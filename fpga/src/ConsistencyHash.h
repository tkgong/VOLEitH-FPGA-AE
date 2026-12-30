// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The VOLE-ocity Authors
#ifndef CONSISTENCY_HASH_H
#define CONSISTENCY_HASH_H
#include <ap_int.h>

#define CH_MAX_CHUNKS 48
#define CH_MAX_LHAT  24576

void vole_hash_u(const ap_uint<512> u_words[CH_MAX_CHUNKS], int l,
                 ap_uint<128> r0, ap_uint<128> r1, ap_uint<128> r2, ap_uint<128> r3,
                 ap_uint<128> s0, ap_uint<128> s1,
                 ap_uint<8> u_tilda[144]);

void vole_hash_v(const ap_uint<128> v_rows[CH_MAX_LHAT], int l,
                 ap_uint<128> r0, ap_uint<128> r1, ap_uint<128> r2, ap_uint<128> r3,
                 ap_uint<128> s0, ap_uint<128> s1,
                 ap_uint<256>& h_v_out);

#endif
