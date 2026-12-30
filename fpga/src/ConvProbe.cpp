// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The VOLE-ocity Authors
#include "CommitHashHalf.h"
void conv_probe(ap_uint<128> sbase, int l_hat,
                ap_uint<512>* Vout, ap_uint<512>* uout, ap_uint<512>* cout) {
#pragma HLS INTERFACE m_axi port = Vout bundle = g0 depth = 1536
#pragma HLS INTERFACE m_axi port = uout bundle = g0 depth = 8
#pragma HLS INTERFACE m_axi port = cout bundle = g0 depth = 64
    static ap_uint<128> sd[GGM_HALF_LEAVES + VC_PE];
    for (int i = 0; i < GGM_HALF_LEAVES + VC_PE; i++) {
#pragma HLS pipeline II = 1
        sd[i] = sbase + ap_uint<128>(i) * 0x9e3779b9;
    }
    ap_uint<128> iv = ap_uint<128>("0xa5a5a5a55a5a5a5aa5a5a5a55a5a5a5a", 16);
    static ap_uint<512> V_oc[GGM_HALF_FRACS * 8];
    static ap_uint<512> u_oc[8], c_oc[GGM_HALF_NCORR * 8];
    int chunks = (l_hat + 511) >> 9;
    convert_half(0, sd, uout, iv, l_hat, u_oc, V_oc, c_oc, 0, chunks);
    for (int r = 0; r < GGM_HALF_FRACS; r++)
        for (int k = 0; k < chunks; k++) {
#pragma HLS pipeline II = 1
            Vout[r * chunks + k] = V_oc[(k << 6) | r];
        }
    for (int k = 0; k < chunks; k++) uout[k] = u_oc[k];
    for (int s = 0; s < GGM_HALF_NCORR; s++)
        for (int k = 0; k < chunks; k++) cout[s * chunks + k] = c_oc[s * chunks + k];
}
