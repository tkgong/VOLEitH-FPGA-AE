// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The VOLE-ocity Authors
#include "GgmDual.h"
#include "PRG.h"
#include "shake.h"

ap_uint<64> m5_S[25];
void h0_leaf_sweep(const ap_uint<128> cur[GGM_HALF_LEAVES], ap_uint<128> iv,
                          ap_uint<128>* sd_out, ap_uint<256>* coms, int svc) {
#pragma HLS inline off
#pragma HLS allocation function instances = keccak_f1600 limit = 2
    if (svc) {
        ap_uint<64> tmp[25];
#pragma HLS array_partition variable = tmp complete
        for (int i = 0; i < 25; i++) {
#pragma HLS pipeline II = 1
            tmp[i] = m5_S[i];
        }
        keccak_f1600(tmp);
        for (int i = 0; i < 25; i++) {
#pragma HLS pipeline II = 1
            m5_S[i] = tmp[i];
        }
        return;
    }
    for (int j = 0; j < GGM_HALF_LEAVES; j += 2) {
DO_PRAGMA(HLS pipeline II = KECCAK_II)
        ap_uint<128> seed0, seed1;
        ap_uint<256> com0, com1;
        h0_shake128(cur[j],     iv, seed0, com0);
        h0_shake128(cur[j + 1], iv, seed1, com1);
        sd_out[j]     = seed0;
        sd_out[j + 1] = seed1;
        coms[j]       = com0;
        coms[j + 1]   = com1;
    }
}

void ggm_half_core_gen(int recon, int half, ap_uint<128> root, ap_uint<128> iv,
                   const ap_uint<128>* pdecom, const ap_uint<8>* delta,
                   ap_uint<128> sd_out[GGM_HALF_LEAVES],
                   ap_uint<256> ci_out[GGM_HALF_TAU]) {
#pragma HLS inline
    const ap_uint<128> iv1 = iv + ap_uint<128>(1);
    const int t_base = half * GGM_HALF_TAU;

    static ap_uint<256> coms[GGM_HALF_LEAVES];
#pragma HLS bind_storage variable = coms type = RAM_2P impl = URAM

    ap_uint<128> inst[GGM_HALF_TAU];
    for (int t = 0; t < GGM_HALF_TAU; t += 4) {
#pragma HLS pipeline II = 1
        ap_uint<128> key[4], pt[4], o[4];
        for (int l = 0; l < 4; l++) {
            key[l] = root;
            pt[l]  = (iv + ap_uint<128>(t_base + t + l)) ^ PRG_TAG_ROOT;
        }
        aes4_pt(key, pt, o);
        for (int l = 0; l < 4; l++) inst[t + l] = o[l];
    }

    const int TASKS_MAX = GGM_HALF_LEAVES / 4;
    const int TPL = (TASKS_MAX + VC_PE - 1) / VC_PE;
    ap_uint<128> parL[VC_PE][TPL][2];
    ap_uint<128> chdL[VC_PE][TPL][4];
#pragma HLS array_partition variable = parL complete dim = 1
#pragma HLS array_partition variable = parL complete dim = 3
#pragma HLS array_partition variable = chdL complete dim = 1
#pragma HLS array_partition variable = chdL complete dim = 3
#pragma HLS bind_storage variable = parL type = RAM_2P impl = URAM
#pragma HLS bind_storage variable = chdL type = RAM_2P impl = URAM
    for (int t = 0; t < GGM_HALF_TAU / 2; t++) {
#pragma HLS unroll
        parL[t % VC_PE][t / VC_PE][0] = recon ? ap_uint<128>(0) : inst[2 * t];
        parL[t % VC_PE][t / VC_PE][1] = recon ? ap_uint<128>(0) : inst[2 * t + 1];
    }
    int count = 1;
    for (int d = 0; d < VC_DEPTH; d++) {
        const int lg = d + 1;
        const int ntask = (GGM_HALF_TAU * count) >> 1;
        const int nslot = (ntask + VC_PE - 1) / VC_PE;
        for (int k = 0; k < nslot; k++) {
#pragma HLS pipeline II = 1
#pragma HLS loop_tripcount min = 2 max = 342
            for (int p = 0; p < VC_PE; p++) {
#pragma HLS unroll
                ap_uint<128> na = parL[p][k][0];
                ap_uint<128> nb = parL[p][k][1];
                ap_uint<128> key[4], pt[4], o[4];
                key[0] = na; key[1] = na; key[2] = nb; key[3] = nb;
                pt[0] = iv ^ PRG_TAG_TREE; pt[1] = iv1 ^ PRG_TAG_TREE; pt[2] = pt[0]; pt[3] = pt[1];
                aes4_pt(key, pt, o);
                chdL[p][k][0] = o[0]; chdL[p][k][1] = o[1];
                chdL[p][k][2] = o[2]; chdL[p][k][3] = o[3];
            }
        }
        count <<= 1;
        if (d + 1 < VC_DEPTH) {
            for (int t = 0; t < ntask; t++) {
#pragma HLS pipeline II = 1
#pragma HLS loop_tripcount min = 4 max = 512
                int lp = t % VC_PE, ls = t / VC_PE;
                for (int c = 0; c < 4; c++) {
#pragma HLS unroll
                    int tn = 2 * t + (c >> 1);
                    parL[tn % VC_PE][tn / VC_PE][c & 1] = chdL[lp][ls][c];
                }
            }
            for (int t = 0; t < GGM_HALF_TAU; t++) {
#pragma HLS pipeline II = 1
                int onp  = ((int)delta[t]) >> (VC_DEPTH - 1 - d);
                int flat = (t << lg) + (onp ^ 1);
                int tk   = flat >> 1;
                if (recon) parL[tk % VC_PE][tk / VC_PE][flat & 1] =
                               pdecom[t * VC_DEPTH + d];
            }
        }
    }
    static ap_uint<128> cur2048[GGM_HALF_LEAVES];
#pragma HLS bind_storage variable = cur2048 type = RAM_2P impl = URAM
    for (int t = 0; t < TASKS_MAX; t++) {
#pragma HLS pipeline II = 1
        int lp = t % VC_PE, ls = t / VC_PE;
        for (int c = 0; c < 4; c++) {
#pragma HLS unroll
            int flat = 4 * t + c;
            int tr   = flat >> VC_DEPTH;
            int pidx = flat & (VC_LEAVES_PER - 1);
            int dst  = (tr << VC_DEPTH) | (pidx ^ ((int)delta[tr]));
            cur2048[dst] = chdL[lp][ls][c];
        }
    }
    for (int t = 0; t < GGM_HALF_TAU; t++) {
#pragma HLS pipeline II = 1
        int idx = (t << VC_DEPTH) | 1;
        if (recon) cur2048[idx] = pdecom[t * VC_DEPTH + (VC_DEPTH - 1)];
    }
    ap_uint<128>* cur = cur2048;

    h0_leaf_sweep(cur, iv, sd_out, coms, 0);

    shake128_coms_x8(coms, ci_out);
    for (int t = 0; t < GGM_HALF_TAU; t++) {
#pragma HLS pipeline II = 1
        if (recon) sd_out[t * VC_LEAVES_PER] = 0;
    }
}

void ggm_half_core(int half, ap_uint<128> root, ap_uint<128> iv,
                   ap_uint<128> sd_out[GGM_HALF_LEAVES],
                   ap_uint<256> ci_out[GGM_HALF_TAU]) {
#pragma HLS inline
    static ap_uint<128> pd_zero[GGM_HALF_TAU * VC_DEPTH];
    static ap_uint<8>   dl_zero[GGM_HALF_TAU];
    for (int i = 0; i < GGM_HALF_TAU * VC_DEPTH; i++) { pd_zero[i] = 0; }
    for (int t = 0; t < GGM_HALF_TAU; t++) { dl_zero[t] = 0; }
    ggm_half_core_gen(0, half, root, iv, pd_zero, dl_zero, sd_out, ci_out);
}
void ggm_half_reconstruct(const ap_uint<128> pdecom[GGM_HALF_TAU * VC_DEPTH],
                          const ap_uint<8> delta[GGM_HALF_TAU],
                          ap_uint<128> iv,
                          ap_uint<128> sd_out[GGM_HALF_LEAVES]) {
#pragma HLS inline
    static ap_uint<256> ci_dummy[GGM_HALF_TAU];
    ggm_half_core_gen(1, 0, 0, iv, pdecom, delta, sd_out, ci_dummy);
}

void ggm_half(int half, ap_uint<128> root, ap_uint<128> iv,
              ap_uint<128>* seeds_half, ap_uint<256>* com_i_half) {
#pragma HLS INTERFACE m_axi port = seeds_half offset = slave bundle = gmem0 depth = 2048
#pragma HLS INTERFACE m_axi port = com_i_half offset = slave bundle = gmem1 depth = 8
#pragma HLS INTERFACE s_axilite port = return bundle = control
VC_DO_PRAGMA(HLS allocation function instances = mmo1 limit = NAES)
#pragma HLS allocation function instances = keccak_f1600 limit = 1

    static ap_uint<128> sd[GGM_HALF_LEAVES];
    static ap_uint<256> ci[GGM_HALF_TAU];
#pragma HLS bind_storage variable = sd type = RAM_2P impl = URAM

    ggm_half_core(half, root, iv, sd, ci);

    for (int k = 0; k < GGM_HALF_LEAVES; k++) {
#pragma HLS pipeline II = 1
        seeds_half[k] = sd[k];
    }
    for (int t = 0; t < GGM_HALF_TAU; t++) com_i_half[t] = ci[t];
}

void combine_hcom(const ap_uint<256> com_i[VC_TAU], ap_uint<256>& h_com) {
    shake128_coms(com_i, VC_TAU, h_com);
}
