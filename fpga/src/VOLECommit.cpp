// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The VOLE-ocity Authors
#include "VOLECommit.h"
#include "PRG.h"
#include "shake.h"

void ggm_expand(ap_uint<128> root, ap_uint<128> iv,
                ap_uint<128> leaf_keys[VC_LEAVES]) {
#pragma HLS inline
    ap_uint<128> iv1 = iv + ap_uint<128>(1);

    ap_uint<128> inst[VC_TAU];
    for (int i = 0; i < VC_TAU; i += 4) {
#pragma HLS pipeline II = 1
        ap_uint<128> key[4], pt[4], o[4];
        for (int l = 0; l < 4; l++) {
            key[l] = root;
            pt[l] = (iv + ap_uint<128>(i + l)) ^ PRG_TAG_ROOT;
        }
        aes4_pt(key, pt, o);
        for (int l = 0; l < 4; l++) inst[i + l] = o[l];
    }

    for (int tg = 0; tg < VC_TAU; tg += VC_PE) {
        ap_uint<128> cur[VC_PE][VC_LEAVES_PER];
        ap_uint<128> nxt[VC_PE][VC_LEAVES_PER];
#pragma HLS array_partition variable = cur complete dim = 1
#pragma HLS array_partition variable = nxt complete dim = 1
#pragma HLS bind_storage variable = cur type = RAM_2P impl = URAM
#pragma HLS bind_storage variable = nxt type = RAM_2P impl = URAM
        for (int p = 0; p < VC_PE; p++) {
#pragma HLS unroll
            cur[p][0] = (tg + p < VC_TAU) ? inst[tg + p] : ap_uint<128>(0);
        }
        int count = 1;
        for (int d = 0; d < VC_DEPTH; d++) {
            for (int j = 0; j < count; j += 2) {
#pragma HLS pipeline II = 1
#pragma HLS loop_tripcount min = 1 max = 128
                for (int p = 0; p < VC_PE; p++) {
#pragma HLS unroll
                    ap_uint<128> na = cur[p][j];
                    ap_uint<128> nb = (j + 1 < count) ? cur[p][j + 1] : na;
                    ap_uint<128> key[4], pt[4], o[4];
                    key[0] = na; key[1] = na; key[2] = nb; key[3] = nb;
                    pt[0] = iv ^ PRG_TAG_TREE; pt[1] = iv1 ^ PRG_TAG_TREE; pt[2] = pt[0]; pt[3] = pt[1];
                    aes4_pt(key, pt, o);
                    nxt[p][2 * j] = o[0];
                    nxt[p][2 * j + 1] = o[1];
                    if (j + 1 < count) {
                        nxt[p][2 * j + 2] = o[2];
                        nxt[p][2 * j + 3] = o[3];
                    }
                }
            }
            count <<= 1;
            for (int j = 0; j < count; j++) {
#pragma HLS pipeline II = 1
#pragma HLS loop_tripcount min = 2 max = 256
                for (int p = 0; p < VC_PE; p++) {
#pragma HLS unroll
                    cur[p][j] = nxt[p][j];
                }
            }
        }
        for (int p = 0; p < VC_PE; p++) {
            if (tg + p < VC_TAU) {
                for (int j = 0; j < count; j++) {
#pragma HLS loop_tripcount min = 256 max = 256
                    leaf_keys[(tg + p) * VC_LEAVES_PER + j] = cur[p][j];
                }
            }
        }
    }
}

void h0_hcom(const ap_uint<128> leaf_keys[VC_LEAVES], ap_uint<128> iv,
             ap_uint<128> seeds[VC_LEAVES], ap_uint<256>& h_com_out) {
#pragma HLS inline
    static ap_uint<256> coms[VC_LEAVES];
#pragma HLS bind_storage variable = coms type = RAM_2P impl = URAM
    for (int k = 0; k < VC_LEAVES; k++) {
#pragma HLS loop_tripcount min = 4096 max = 4096
        ap_uint<128> seed;
        ap_uint<256> com;
        h0_shake128(leaf_keys[k], iv, seed, com);
        seeds[k] = seed;
        coms[k] = com;
    }
    compute_hcom(coms, h_com_out);
}

void convert_vole(const ap_uint<128> seeds[VC_LEAVES], ap_uint<128> iv, int l_hat,
                  ap_uint<512> u_out[VC_GOLD_MAX_CHUNKS],
                  ap_uint<512> V_out[VC_V_FRACTIONS * VC_GOLD_MAX_CHUNKS],
                  ap_uint<512> c_out[VC_NCORR * VC_GOLD_MAX_CHUNKS]) {
#pragma HLS inline
    int chunks = (l_hat + 511) >> 9;
    static ap_uint<512> u0_words[VC_GOLD_MAX_CHUNKS];
#pragma HLS bind_storage variable = u0_words type = RAM_2P impl = URAM

    for (int tg = 0; tg < VC_TAU; tg += VC_PE) {
        for (int c = 0; c < chunks; c++) {
#pragma HLS loop_tripcount min = 47 max = 47
            ap_uint<512> left[VC_PE][8], vch[VC_PE][8];
            ap_uint<1> has_left[VC_PE][8];
            ap_uint<512> u512[VC_PE];
#pragma HLS array_partition variable = left complete dim = 0
#pragma HLS array_partition variable = vch complete dim = 0
#pragma HLS array_partition variable = has_left complete dim = 0
#pragma HLS array_partition variable = u512 complete
            for (int p = 0; p < VC_PE; p++) {
#pragma HLS unroll
                for (int d = 0; d < 8; d++) {
                    left[p][d] = 0;
                    vch[p][d] = 0;
                    has_left[p][d] = 0;
                }
                u512[p] = 0;
            }
            ap_uint<32> base_ctr = ap_uint<32>(c << 2);

            for (int x = 0; x < VC_LEAVES_PER; x++) {
#pragma HLS pipeline II = 1
                for (int p = 0; p < VC_PE; p++) {
#pragma HLS unroll
                    int ti_s = tg + p;
                    ap_uint<128> seed = (ti_s < VC_TAU)
                        ? seeds[ti_s * VC_LEAVES_PER + x] : ap_uint<128>(0);
                    ap_uint<128> key[4], pt[4], o[4];
                    for (int l = 0; l < 4; l++) {
                        key[l] = seed;
                        pt[l] = (iv + ap_uint<128>(base_ctr + l)) ^ PRG_TAG_STRETCH;
                    }
                    aes4_pt(key, pt, o);
                    ap_uint<512> xx;
                    xx.range(127, 0) = o[0];
                    xx.range(255, 128) = o[1];
                    xx.range(383, 256) = o[2];
                    xx.range(511, 384) = o[3];
                    ap_uint<1> valid = 1;
                    for (int d = 0; d < 8; d++) {
#pragma HLS unroll
                        if (valid) {
                            if (has_left[p][d] == 0) {
                                left[p][d] = xx;
                                has_left[p][d] = 1;
                                valid = 0;
                            } else {
                                vch[p][d] ^= xx;
                                xx = left[p][d] ^ xx;
                                has_left[p][d] = 0;
                                valid = 1;
                            }
                        }
                    }
                    if (valid) u512[p] = xx;
                }
            }

            for (int p = 0; p < VC_PE; p++) {
#pragma HLS unroll
                int ti = tg + p;
                if (ti < VC_TAU) {
                    for (int d = 0; d < 8; d++) {
                        V_out[(8 * ti + d) * chunks + c] = vch[p][d];
                    }
                    if (ti == 0) {
                        u0_words[c] = u512[0];
                        u_out[c] = u512[0];
                    } else {
                        ap_uint<512> u0 = (tg == 0) ? u512[0] : u0_words[c];
                        c_out[(ti - 1) * chunks + c] = u0 ^ u512[p];
                    }
                }
            }
        }
    }
}

void vole_commit(ap_uint<128> root, ap_uint<128> iv, int l_hat,
                 ap_uint<512> u_out[VC_GOLD_MAX_CHUNKS],
                 ap_uint<512> V_out[VC_V_FRACTIONS * VC_GOLD_MAX_CHUNKS],
                 ap_uint<512> c_out[VC_NCORR * VC_GOLD_MAX_CHUNKS],
                 ap_uint<256>& h_com_out) {
VC_DO_PRAGMA(HLS allocation function instances = mmo1 limit = NAES)
    static ap_uint<128> leaf_keys[VC_LEAVES];
    static ap_uint<128> seeds[VC_LEAVES];
    ggm_expand(root, iv, leaf_keys);
    h0_hcom(leaf_keys, iv, seeds, h_com_out);
    convert_vole(seeds, iv, l_hat, u_out, V_out, c_out);
}

void vole_commit_top(ap_uint<128> root, ap_uint<128> iv, int l_hat,
                     ap_uint<512>* u, ap_uint<512>* V, ap_uint<512>* c,
                     ap_uint<256>* h_com) {
#pragma HLS INTERFACE m_axi port = u offset = slave bundle = gmem0 depth = 48
#pragma HLS INTERFACE m_axi port = V offset = slave bundle = gmem1 depth = 6144
#pragma HLS INTERFACE m_axi port = c offset = slave bundle = gmem2 depth = 720
#pragma HLS INTERFACE m_axi port = h_com offset = slave bundle = gmem3 depth = 1
#pragma HLS INTERFACE s_axilite port = root bundle = control
#pragma HLS INTERFACE s_axilite port = iv bundle = control
#pragma HLS INTERFACE s_axilite port = l_hat bundle = control
#pragma HLS INTERFACE s_axilite port = u bundle = control
#pragma HLS INTERFACE s_axilite port = V bundle = control
#pragma HLS INTERFACE s_axilite port = c bundle = control
#pragma HLS INTERFACE s_axilite port = h_com bundle = control
#pragma HLS INTERFACE s_axilite port = return bundle = control

    static ap_uint<512> u_oc[VC_GOLD_MAX_CHUNKS];
    static ap_uint<512> V_oc[VC_V_FRACTIONS * VC_GOLD_MAX_CHUNKS];
    static ap_uint<512> c_oc[VC_NCORR * VC_GOLD_MAX_CHUNKS];
#pragma HLS bind_storage variable = V_oc type = RAM_2P impl = URAM

    ap_uint<256> h_com_oc;
    vole_commit(root, iv, l_hat, u_oc, V_oc, c_oc, h_com_oc);
    h_com[0] = h_com_oc;

    int chunks = (l_hat + 511) >> 9;
    for (int i = 0; i < chunks; i++) {
#pragma HLS pipeline II = 1
#pragma HLS loop_tripcount min = 47 max = 47
        u[i] = u_oc[i];
    }
    for (int i = 0; i < VC_V_FRACTIONS * chunks; i++) {
#pragma HLS pipeline II = 1
#pragma HLS loop_tripcount min = 6016 max = 6016
        V[i] = V_oc[i];
    }
    for (int i = 0; i < VC_NCORR * chunks; i++) {
#pragma HLS pipeline II = 1
#pragma HLS loop_tripcount min = 705 max = 705
        c[i] = c_oc[i];
    }
}
