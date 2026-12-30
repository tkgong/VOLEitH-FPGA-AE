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

extern "C" void EvalCircuit(
    ap_uint<1> u[TOTAL_VOLE],
    ap_uint<128> V[TOTAL_VOLE],
    hls::stream<ap_uint<1>> &witness,
    hls::stream<GateInfo> &circuit,
    hls::stream<ap_uint<1>> &d_strm,
    hls::stream<ap_uint<1>> &d_strm_cp,
    hls::stream<ap_uint<2 * L>> &a0_strm,
    hls::stream<ap_uint<L>> &a1_strm) {
#pragma HLS INLINE OFF
    ap_uint<1> extended_witness[TOTAL_VOLE];
#pragma HLS BIND_STORAGE variable = extended_witness type = ram_2p impl = bram
#pragma HLS BIND_STORAGE variable = u type = ram_2p impl = bram
#pragma HLS BIND_STORAGE variable = V type = ram_2p impl = uram

    for (int i = 0; i < NUM_INPUT_WIRES; i++) {
#pragma HLS PIPELINE II = 1
        extended_witness[i] = witness.read();
        ap_uint<1> d = extended_witness[i] - u[i];
        d_strm.write(d);
        d_strm_cp.write(d);
    }
    for (int i = 0; i < NUM_GATES; i++) {
#pragma HLS PIPELINE II = 3
        GateInfo gate = circuit.read();
        WIRE_ID in1 = gate.in1;
        WIRE_ID in2 = gate.in2;
        WIRE_ID out = gate.out;
        if (gate.is_and) {
            extended_witness[out] = extended_witness[in1] & extended_witness[in2];
            ap_uint<1> d = extended_witness[out] - u[out];
            d_strm.write(d);
            d_strm_cp.write(d);
            ap_uint<2 * L> a0;
            gf128_clmul(V[in1], V[in2], a0);
            ap_uint<L> a1 = extended_witness[in1] * V[in2] + extended_witness[in2] * V[in1] - V[out];
            a0_strm.write(a0);
            a1_strm.write(a1);
        } else {
            extended_witness[out] = extended_witness[in1] ^ extended_witness[in2];
            u[out] = u[in1] ^ extended_witness[in2];
            V[out] = V[in1] ^ V[in2];
        }
    }
}
