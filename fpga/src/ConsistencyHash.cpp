// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The VOLE-ocity Authors
#include "ConsistencyHash.h"
#include "shake.h"
#include "gf128.h"

#define gf128_mul gf128_mul_shared

void vole_hash_u(const ap_uint<512> u_words[CH_MAX_CHUNKS], int l,
                 ap_uint<128> r0, ap_uint<128> r1, ap_uint<128> r2, ap_uint<128> r3,
                 ap_uint<128> s0, ap_uint<128> s1,
                 ap_uint<8> u_tilda[144]) {
    const int x0_len = l + 128;
    const int n = (x0_len + 127) / 128;

    ap_uint<128> acc0 = 0, acc1 = 0;
    for (int j = n - 1; j >= 0; j--) {
#pragma HLS loop_tripcount min = 1 max = 192
        ap_uint<128> chunk = u_words[j >> 2].range(128 * (j & 3) + 127, 128 * (j & 3));
        int valid = x0_len - 128 * j;
        if (valid < 128) {
            ap_uint<128> mask = 0;
            if (valid > 0) mask = (ap_uint<128>(1) << valid) - ap_uint<128>(1);
            chunk &= mask;
        }
        acc0 = chunk ^ gf128_mul(s0, acc0);
        acc1 = chunk ^ gf128_mul(s1, acc1);
    }
    ap_uint<128> h0 = gf128_mul(s0, acc0);
    ap_uint<128> h1 = gf128_mul(s1, acc1);
    ap_uint<128> h2 = gf128_mul(r0, h0) ^ gf128_mul(r1, h1);
    ap_uint<128> h3 = gf128_mul(r2, h0) ^ gf128_mul(r3, h1);

    for (int i = 0; i < 144; i++) {
#pragma HLS unroll
        ap_uint<1> bit = (i < 128) ? h2[i] : h3[i - 128];
        int ui = x0_len + i;
        ap_uint<1> x1b = u_words[ui >> 9][ui & 511];
        u_tilda[i] = (ap_uint<8>)(bit ^ x1b);
    }
}

void vole_hash_v(const ap_uint<128> v_rows[CH_MAX_LHAT], int l,
                 ap_uint<128> r0, ap_uint<128> r1, ap_uint<128> r2, ap_uint<128> r3,
                 ap_uint<128> s0, ap_uint<128> s1,
                 ap_uint<256>& h_v_out) {
    const int x0_len = l + 128;
    const int n = (x0_len + 127) / 128;

    ap_uint<128> acc0[128], acc1[128];
    for (int j = 0; j < 128; j++) { acc0[j] = 0; acc1[j] = 0; }

    for (int b = n - 1; b >= 0; b--) {
#pragma HLS loop_tripcount min = 1 max = 192
        ap_uint<128> col[128];
        for (int j = 0; j < 128; j++) col[j] = 0;
        for (int k = 0; k < 128; k++) {
            int r = 128 * b + k;
            ap_uint<128> row = (r < x0_len) ? v_rows[r] : (ap_uint<128>)0;
            for (int j = 0; j < 128; j++) col[j][k] = row[j];
        }
        for (int j = 0; j < 128; j++) {
            acc0[j] = col[j] ^ gf128_mul(s0, acc0[j]);
            acc1[j] = col[j] ^ gf128_mul(s1, acc1[j]);
        }
    }

    ap_uint<256> vt[72];
    for (int i = 0; i < 72; i++) vt[i] = 0;
    for (int j = 0; j < 128; j++) {
        ap_uint<128> h0 = gf128_mul(s0, acc0[j]);
        ap_uint<128> h1 = gf128_mul(s1, acc1[j]);
        ap_uint<128> h2 = gf128_mul(r0, h0) ^ gf128_mul(r1, h1);
        ap_uint<128> h3 = gf128_mul(r2, h0) ^ gf128_mul(r3, h1);
        for (int i = 0; i < 144; i++) {
            ap_uint<1> bit = (i < 128) ? h2[i] : h3[i - 128];
            int ri = x0_len + i;
            ap_uint<1> x1b = v_rows[ri][j];
            int gi = j * 144 + i;
            vt[gi >> 8][gi & 255] = bit ^ x1b;
        }
    }

    shake128_coms(vt, 72, h_v_out);
}
