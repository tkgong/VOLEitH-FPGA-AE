// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The VOLE-ocity Authors
#include <ap_int.h>
#include <hls_stream.h>

#define L 128
#define TOTAL_VOLE      23616
#define NUM_INPUT_WIRES 768
#define NUM_GATES       135073
typedef ap_uint<18> WIRE_ID;

struct GateInfo {
    WIRE_ID in1, in2, out;
    ap_uint<1> is_and;
};

static void gf128_clmul(ap_uint<L> a, ap_uint<L> b, ap_uint<2 * L> &r) {
#pragma HLS INLINE
    ap_uint<2 * L> acc = 0;
    for (int i = 0; i < L; i++) {
#pragma HLS UNROLL factor = 8
        if (b[i]) acc ^= (ap_uint<2 * L>)a << i;
    }
    r = acc;
}

extern "C" void EvalCircuitVerify(
    ap_uint<128> Q[TOTAL_VOLE],
    ap_uint<128> Delta,
    hls::stream<ap_uint<1>> &d_strm,
    hls::stream<GateInfo> &circuit,
    hls::stream<ap_uint<2 * L>> &b_strm) {
#pragma HLS INLINE OFF
#pragma HLS BIND_STORAGE variable = Q type = ram_2p impl = uram

    for (int i = 0; i < NUM_INPUT_WIRES; i++) {
#pragma HLS PIPELINE II = 1
        ap_uint<1> d = d_strm.read();
        if (d) Q[i] = Q[i] ^ Delta;
    }
    for (int i = 0; i < NUM_GATES; i++) {
#pragma HLS PIPELINE II = 3
        GateInfo gate = circuit.read();
        WIRE_ID in1 = gate.in1;
        WIRE_ID in2 = gate.in2;
        WIRE_ID out = gate.out;
        if (gate.is_and) {
            ap_uint<1> d = d_strm.read();
            ap_uint<128> ko = Q[out] ^ (d ? Delta : ap_uint<128>(0));
            Q[out] = ko;
            ap_uint<2 * L> t, u;
            gf128_clmul(Q[in1], Q[in2], t);
            gf128_clmul(ko, Delta, u);
            b_strm.write(t ^ u);
        } else {
            Q[out] = Q[in1] ^ Q[in2];
        }
    }
}
