// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The VOLE-ocity Authors
#include "gf128.h"

static ap_uint<31> clmul16(ap_uint<16> a, ap_uint<16> b) {
#pragma HLS inline
    ap_uint<31> acc = 0;
    for (int i = 0; i < 16; ++i) {
#pragma HLS unroll
        if (b[i]) acc ^= (ap_uint<31>(a) << i);
    }
    return acc;
}
static ap_uint<63> clmul32(ap_uint<32> a, ap_uint<32> b) {
#pragma HLS inline
    ap_uint<16> a0 = a.range(15, 0), a1 = a.range(31, 16);
    ap_uint<16> b0 = b.range(15, 0), b1 = b.range(31, 16);
    ap_uint<31> z0 = clmul16(a0, b0);
    ap_uint<31> z2 = clmul16(a1, b1);
    ap_uint<31> z1 = clmul16(a0 ^ a1, b0 ^ b1) ^ z0 ^ z2;
    ap_uint<63> r = ap_uint<63>(z0);
    r ^= (ap_uint<63>(z1) << 16);
    r ^= (ap_uint<63>(z2) << 32);
    return r;
}
static ap_uint<127> clmul64(ap_uint<64> a, ap_uint<64> b) {
#pragma HLS inline
    ap_uint<32> a0 = a.range(31, 0), a1 = a.range(63, 32);
    ap_uint<32> b0 = b.range(31, 0), b1 = b.range(63, 32);
    ap_uint<63> z0 = clmul32(a0, b0);
    ap_uint<63> z2 = clmul32(a1, b1);
    ap_uint<63> z1 = clmul32(a0 ^ a1, b0 ^ b1) ^ z0 ^ z2;
    ap_uint<127> r = ap_uint<127>(z0);
    r ^= (ap_uint<127>(z1) << 32);
    r ^= (ap_uint<127>(z2) << 64);
    return r;
}
static ap_uint<255> clmul128(ap_uint<128> a, ap_uint<128> b) {
#pragma HLS inline
    ap_uint<64> a0 = a.range(63, 0), a1 = a.range(127, 64);
    ap_uint<64> b0 = b.range(63, 0), b1 = b.range(127, 64);
    ap_uint<127> z0 = clmul64(a0, b0);
    ap_uint<127> z2 = clmul64(a1, b1);
    ap_uint<127> z1 = clmul64(a0 ^ a1, b0 ^ b1) ^ z0 ^ z2;
    ap_uint<255> r = ap_uint<255>(z0);
    r ^= (ap_uint<255>(z1) << 64);
    r ^= (ap_uint<255>(z2) << 128);
    return r;
}

ap_uint<128> gf128_mul_shared(ap_uint<128> a, ap_uint<128> b) {
#pragma HLS inline off
#pragma HLS pipeline II = 1
#pragma HLS latency min = 10
    ap_uint<255> acc = clmul128(a, b);
    ap_uint<128> lo = acc.range(127, 0);
    ap_uint<127> hi = acc.range(254, 128);
    ap_uint<134> t = 0;
    for (int j = 0; j < 127; ++j) {
#pragma HLS unroll
        if (hi[j]) t ^= (ap_uint<134>(0x87) << j);
    }
    ap_uint<128> r = lo ^ ap_uint<128>(t.range(127, 0));
    ap_uint<6> hi2 = t.range(133, 128);
    ap_uint<13> t2 = 0;
    for (int j = 0; j < 6; ++j) {
#pragma HLS unroll
        if (hi2[j]) t2 ^= (ap_uint<13>(0x87) << j);
    }
    return r ^ ap_uint<128>(t2);
}
