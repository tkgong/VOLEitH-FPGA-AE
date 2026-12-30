// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The VOLE-ocity Authors
#include "CommitHashHalf.h"
#include "hls_stream.h"
#include "PRG.h"
#include "shake.h"
#include "gf128.h"
#include "ConsistencyHash.h"

void convert_half(int half, const ap_uint<128> seeds_half[GGM_HALF_LEAVES + VC_PE],
                  ap_uint<512> u0_io[VC_MAX_CHUNKS], ap_uint<128> iv, int l_hat,
                  ap_uint<512> u_out[VC_MAX_CHUNKS],
                  ap_uint<512> V_half[GGM_HALF_FRACS * VC_MAX_CHUNKS],
                  ap_uint<512> c_half[GGM_HALF_NCORR * VC_MAX_CHUNKS],
                  int c_lo, int c_hi) {
#pragma HLS inline
    int chunks_full = (l_hat + 511) >> 9;
    if (c_hi < 0) c_hi = chunks_full;
    int chunks = c_hi - c_lo;

    ap_uint<512> vch[8];
    ap_uint<512> uacc = 0;
#pragma HLS array_partition variable = vch complete
    for (int d0 = 0; d0 < 8; d0++) {
#pragma HLS unroll
        vch[d0] = 0;
    }
    for (int c = 0; c < chunks; c++) {
#pragma HLS loop_tripcount min = 19 max = 48
        ap_uint<32> base_ctr = ap_uint<32>((c_lo + c) << 2);

        {
            const int GPT = (VC_LEAVES_PER + VC_PE - 1) / VC_PE;
            const int SPT = GPT + 9;
            ap_uint<4>  til = 0;
            ap_uint<7>  k = 0;
            ap_uint<10> g = 0;
            for (ap_uint<10> it = 0; it < GGM_HALF_TAU * SPT; it++) {
#pragma HLS pipeline II = 1
#pragma HLS loop_tripcount min = 760 max = 760
#pragma HLS dependence variable = vch inter true distance = 1
#pragma HLS dependence variable = uacc inter true distance = 1
                const bool active = (k < GPT);
                const int lo_leaf = (int)til << VC_DEPTH;
                const int hi_leaf = lo_leaf + VC_LEAVES_PER;
                ap_uint<512> A_u = 0;
                ap_uint<512> A_v[8];
#pragma HLS array_partition variable = A_v complete
                for (int d = 0; d < 8; d++) A_v[d] = 0;
                for (int p = 0; p < VC_PE; p++) {
#pragma HLS unroll
                    int lf   = (active ? (int)g : 0) * VC_PE + p;
                    bool ok  = active && (lf >= lo_leaf) && (lf < hi_leaf);
                    ap_uint<128> seed = seeds_half[lf];
                    ap_uint<128> key[4], pt[4], o[4];
                    for (int l = 0; l < 4; l++) { key[l] = seed; pt[l] = (iv + ap_uint<128>(base_ctr + l)) ^ PRG_TAG_STRETCH; }
                    aes4_pt(key, pt, o);
                    ap_uint<512> xx;
                    xx.range(127, 0)   = o[0];
                    xx.range(255, 128) = o[1];
                    xx.range(383, 256) = o[2];
                    xx.range(511, 384) = o[3];
                    ap_uint<512> m = ok ? xx : ap_uint<512>(0);
                    ap_uint<8> xb  = ap_uint<8>(lf & (VC_LEAVES_PER - 1));
                    A_u ^= m;
                    for (int d = 0; d < 8; d++) {
#pragma HLS unroll
                        if (xb[d]) A_v[d] ^= m;
                    }
                }
                if (active) {
                    uacc ^= A_u;
                    for (int d = 0; d < 8; d++) {
#pragma HLS unroll
                        vch[d] ^= A_v[d];
                    }
                } else {
                    const ap_uint<4> r = k - GPT;
                    if (r < 8) {
                        const int vrow = ((int)til << 3) | (int)r;
                        for (int d = 0; d < 8; d++) {
#pragma HLS unroll
                            if (r == d) { V_half[(c << 6) | vrow] = vch[d]; vch[d] = 0; }
                        }
                    } else {
                        if (half == 0 && til == 0) {
                            u_out[c] = uacc;
                        } else {
                            const int slab = (half == 0) ? ((int)til - 1) : (int)til;
                            c_half[slab * chunks + c] = uacc;
                        }
                        uacc = 0;
                    }
                }
                if (++k == SPT)  { k = 0; til++; g = ((int)til << VC_DEPTH) / VC_PE; }
                else if (active) { g++; }
            }
        }
    }
}

void volehash_half(int half,
                   ap_uint<512> V_oc[2 * GGM_HALF_FRACS * VC_TILE_CHUNKS],
                   ap_uint<512> u_oc[2 * VC_TILE_CHUNKS], int cur,
                   int l, int l_hat,
                   ap_uint<128> r0, ap_uint<128> r1, ap_uint<128> r2, ap_uint<128> r3,
                   ap_uint<128> s0, ap_uint<128> s1,
                   ap_uint<256> v_tilda_half[GGM_HALF_VTILDA], ap_uint<8> u_tilda[144],
                   int c_lo, int c_hi, bool first, bool last, bool do_blocks,
                   hls::stream<ap_uint<256> > &pfsLo,
                   hls::stream<ap_uint<256> > &pfsHi, int pf_tn) {
#pragma HLS inline
    const int F = GGM_HALF_FRACS;
    const int x0_len = l + 128;
    const int n = (x0_len + 127) / 128;
    const int chunks_full = (l_hat + 511) >> 9;
    if (c_hi < 0) c_hi = chunks_full;
    const int chunks = c_hi - c_lo;
    const int VBANK = GGM_HALF_FRACS * VC_TILE_CHUNKS;
    const int vR = cur ? VBANK : 0,          vW = cur ? 0 : VBANK;
    const int uR = cur ? VC_TILE_CHUNKS : 0, uW = cur ? 0 : VC_TILE_CHUNKS;
    const int UC = F;
    const int NC = F + (half == 0 ? 1 : 0);

    static ap_uint<128> acc0[GGM_HALF_FRACS + 1], acc1[GGM_HALF_FRACS + 1];
    static ap_uint<128> p0c, p1c;
    static ap_uint<128> s0_16, s1_16;
    static ap_uint<128> pw0[4 * VC_CACHE_CHUNKS], pw1[4 * VC_CACHE_CHUNKS];
    static ap_uint<128> hA0[GGM_HALF_FRACS + 1], hA1[GGM_HALF_FRACS + 1];
    static ap_uint<128> h2v[GGM_HALF_FRACS + 1], h3v[GGM_HALF_FRACS + 1];
    if (first) {
        for (int j = 0; j < NC; j++) { acc0[j] = 0; acc1[j] = 0; }
        p0c = 1; p1c = 1;
        ap_uint<128> a0 = s0, a1 = s1;
        for (int q2 = 0; q2 < 8; q2++) {
#pragma HLS pipeline off
            ap_uint<128> av = (q2 & 1) ? a1 : a0;
            ap_uint<128> qv = gf128_mul_shared(av, av);
            if (!(q2 & 1)) a0 = qv; else a1 = qv;
        }
        s0_16 = a0; s1_16 = a1;
    }

    int b_hi = 4 * c_hi - 1; if (b_hi > n - 1) b_hi = n - 1;
    int b_lo = 4 * c_lo;
    int pf_fr = 0, pf_k = 0;
    ap_uint<1> pf_more = (pf_tn > 0);
    if (do_blocks) {
        int nblk = b_hi - b_lo + 1;
        int nseed = nblk < 16 ? nblk : 16;
        for (int i2 = 0; i2 < 2 * nseed; i2++) {
#pragma HLS pipeline off
#pragma HLS loop_tripcount min = 2 max = 32
            int i = i2 >> 1;
            ap_uint<128> pc = (i2 & 1) ? p1c : p0c;
            ap_uint<128> sc = (i2 & 1) ? s1  : s0;
            if (!(i2 & 1)) pw0[i] = pc; else pw1[i] = pc;
            ap_uint<128> nx2 = gf128_mul_shared(pc, sc);
            if (!(i2 & 1)) p0c = nx2; else p1c = nx2;
        }
        for (int i2 = 32; i2 < 2 * nblk; i2++) {
#pragma HLS pipeline II = 1
#pragma HLS dependence variable = pw0 inter distance = 30 true
#pragma HLS dependence variable = pw1 inter distance = 30 true
#pragma HLS loop_tripcount min = 1 max = 352
            int i = i2 >> 1;
            ap_uint<128> pv = (i2 & 1) ? pw1[i - 16] : pw0[i - 16];
            ap_uint<128> sv = (i2 & 1) ? s1_16 : s0_16;
            ap_uint<128> rv2 = gf128_mul_shared(pv, sv);
            if (!(i2 & 1)) pw0[i] = rv2; else pw1[i] = rv2;
        }
        if (nblk > 16) for (int cq = 0; cq < 2; cq++) {
#pragma HLS pipeline off
            ap_uint<128> pv = cq ? pw1[nblk - 1] : pw0[nblk - 1];
            ap_uint<128> sv = cq ? s1 : s0;
            ap_uint<128> cv = gf128_mul_shared(pv, sv);
            if (!cq) p0c = cv; else p1c = cv;
        }

        int b = b_lo, jj = 0, bi = 0;
        ap_uint<128> colr = 0;
        int word = (b_lo >> 2) - c_lo, off = 128 * (b_lo & 3);
        long total = (long)nblk * (2 * NC);
        for (long it = 0; it < total; it++) {
#pragma HLS pipeline II = 1
#pragma HLS dependence variable = V_oc inter false
#pragma HLS dependence variable = u_oc inter false
#pragma HLS dependence variable = acc0 inter distance = 128 true
#pragma HLS dependence variable = acc1 inter distance = 128 true
#pragma HLS allocation function instances = gf128_mul_shared limit = 1
#pragma HLS loop_tripcount min = 1 max = 60000
            int j = jj >> 1;
            if (!(jj & 1)) {
                int valid = x0_len - 128 * b;
                ap_uint<128> mask = ~ap_uint<128>(0);
                if (valid < 128) { mask = 0; if (valid > 0) mask = (ap_uint<128>(1) << valid) - ap_uint<128>(1); }
                ap_uint<512> w = (half == 0 && j == UC) ? u_oc[uR + word]
                                                        : V_oc[vR + ((word << 6) | j)];
                colr = w.range(off + 127, off) & mask;
            }
            ap_uint<128> pwv = (jj & 1) ? pw1[bi] : pw0[bi];
            ap_uint<128> m   = gf128_mul_shared(colr, pwv);
            if (jj & 1) acc1[j] ^= m; else acc0[j] ^= m;
            if (pf_more) {
                ap_uint<512> pw;
                pw.range(255, 0)   = pfsLo.read();
                pw.range(511, 256) = pfsHi.read();
                if (pf_fr < GGM_HALF_FRACS) {
                    V_oc[vW + ((pf_k << 6) | pf_fr)] = pw;
                } else {
                    u_oc[uW + pf_k] = pw;
                }
                pf_k++;
                if (pf_k == pf_tn) { pf_k = 0; pf_fr++; if (pf_fr > GGM_HALF_FRACS) pf_more = 0; }
            }
            jj++;
            if (jj == 2 * NC) { jj = 0; b++; bi++; word = (b >> 2) - c_lo; off = 128 * (b & 3); }
        }
    }
    for (int i = 0; i < (GGM_HALF_FRACS + 1) * VC_TILE_CHUNKS; i++) {
#pragma HLS pipeline II = 1
#pragma HLS loop_tripcount min = 1 max = 2
        if (!pf_more) break;
        ap_uint<512> pw;
        pw.range(255, 0)   = pfsLo.read();
        pw.range(511, 256) = pfsHi.read();
        if (pf_fr < GGM_HALF_FRACS) {
            V_oc[vW + ((pf_k << 6) | pf_fr)] = pw;
        } else {
            u_oc[uW + pf_k] = pw;
        }
        pf_k++;
        if (pf_k == pf_tn) { pf_k = 0; pf_fr++; if (pf_fr > GGM_HALF_FRACS) pf_more = 0; }
    }
    if (last) {
        for (int jj = 0; jj < 2 * NC; jj++) {
    #pragma HLS pipeline II = 1
            int j = jj >> 1;
            if (jj & 1) hA1[j] = gf128_mul_shared(s1, acc1[j]);
            else        hA0[j] = gf128_mul_shared(s0, acc0[j]);
        }
        for (int j = 0; j < NC; j++) { h2v[j] = 0; h3v[j] = 0; }
        for (int sel = 0; sel < 4; sel++) {
            for (int j = 0; j < NC; j++) {
    #pragma HLS pipeline II = 1
                ap_uint<128> rr = (sel == 0) ? r0 : (sel == 1) ? r1 : (sel == 2) ? r2 : r3;
                ap_uint<128> hh = (sel & 1) ? hA1[j] : hA0[j];
                ap_uint<128> m = gf128_mul_shared(rr, hh);
                if (sel < 2) h2v[j] ^= m; else h3v[j] ^= m;
            }
        }
        ap_uint<256> wreg = 0;
        for (int j = 0; j < F; j++) {
            for (int i = 0; i < 144; i++) {
    #pragma HLS pipeline II = 1
                ap_uint<1> hbit = (i < 128) ? h2v[j][i] : h3v[j][i - 128];
                int ri = x0_len + i;
                int w  = ri >> 9;
                ap_uint<1> x1b;
                if (w >= c_lo) {
                    x1b = V_oc[vR + (((w - c_lo) << 6) | j)][ri & 511];
                } else {
                    x1b = V_oc[(vR ^ VBANK)
                               + (((w - (c_lo - VC_TILE_CHUNKS)) << 6) | j)][ri & 511];
                }
                int gi = j * 144 + i;
                wreg[gi & 255] = hbit ^ x1b;
                if ((gi & 255) == 255) { v_tilda_half[gi >> 8] = wreg; wreg = 0; }
            }
        }

        if (half == 0) {
            for (int i = 0; i < 144; i++) {
                ap_uint<1> bit = (i < 128) ? h2v[UC][i] : h3v[UC][i - 128];
                int ui = x0_len + i;
                int uw = ui >> 9;
                ap_uint<1> x1b;
                if (uw >= c_lo) {
                    x1b = u_oc[uR + (uw - c_lo)][ui & 511];
                } else {
                    x1b = u_oc[(uR ^ VC_TILE_CHUNKS)
                               + (uw - (c_lo - VC_TILE_CHUNKS))][ui & 511];
                }
                u_tilda[i] = (ap_uint<8>)(bit ^ x1b);
            }
        } else {
            for (int i = 0; i < 144; i++) u_tilda[i] = 0;
        }
    }
}

void merge_hv(const ap_uint<256> v_tilda_h0[GGM_HALF_VTILDA],
              const ap_uint<256> v_tilda_h1[GGM_HALF_VTILDA], ap_uint<256>& h_v_out) {
    ap_uint<256> vt[2 * GGM_HALF_VTILDA];
    for (int w = 0; w < GGM_HALF_VTILDA; w++) {
        vt[w]                 = v_tilda_h0[w];
        vt[GGM_HALF_VTILDA+w] = v_tilda_h1[w];
    }
    shake128_coms(vt, 2 * GGM_HALF_VTILDA, h_v_out);
}


static void vh_pf(const ap_uint<256>* Vpf, const ap_uint<256>* upf,
                  int mode, int l_hat,
                  hls::stream<ap_uint<256> > &pfsLo,
                  hls::stream<ap_uint<256> > &pfsHi) {
#pragma HLS inline off
    const bool do_hash = (mode == 1) || (mode == 3);
    if (!do_hash) return;
    const int chunks = (l_hat + 511) >> 9;
    const int HTW = (chunks <= VC_CACHE_CHUNKS) ? chunks : VC_TILE_CHUNKS;
    for (int t0 = 2 * HTW; t0 < chunks; t0 += HTW) {
#pragma HLS loop_tripcount min = 0 max = 30
        int tn = chunks - t0; if (tn > HTW) tn = HTW;
        for (int fr = 0; fr < GGM_HALF_FRACS; fr++) {
            for (int k2 = 0; k2 < 2 * tn; k2++) {
#pragma HLS pipeline II = 1
#pragma HLS loop_tripcount min = 2 max = 48
                ap_uint<256> b = Vpf[2 * fr * chunks + 2 * t0 + k2];
                if (!(k2 & 1)) pfsLo.write(b);
                else           pfsHi.write(b);
            }
        }
        for (int k2 = 0; k2 < 2 * tn; k2++) {
#pragma HLS pipeline II = 1
#pragma HLS loop_tripcount min = 2 max = 48
            ap_uint<256> b = upf[2 * t0 + k2];
            if (!(k2 & 1)) pfsLo.write(b);
            else           pfsHi.write(b);
        }
    }
}

static void vh_walk(int half,
                    ap_uint<512> V_oc[2 * GGM_HALF_FRACS * VC_TILE_CHUNKS],
                    ap_uint<512> u_oc[2 * VC_TILE_CHUNKS],
                    int l, int l_hat, int chunks,
                    ap_uint<128> r0, ap_uint<128> r1, ap_uint<128> r2,
                    ap_uint<128> r3, ap_uint<128> s0, ap_uint<128> s1,
                    ap_uint<256>* v_tilda_half, ap_uint<8>* u_tilda,
                    hls::stream<ap_uint<256> > &pfsLo,
                    hls::stream<ap_uint<256> > &pfsHi) {
#pragma HLS inline
    static ap_uint<256> vt[GGM_HALF_VTILDA];
    ap_uint<8> ut[144];
    const int HTW = (chunks <= VC_CACHE_CHUNKS) ? chunks : VC_TILE_CHUNKS;
    int cur = 0;
    for (int t0 = 0; t0 < chunks; t0 += HTW) {
#pragma HLS loop_tripcount min = 1 max = 32
        int t1 = t0 + HTW; if (t1 > chunks) t1 = chunks;
        int nx = t0 + HTW;
        int pn = chunks - nx; if (pn > HTW) pn = HTW;
        int pf = (nx < chunks && t0 != 0) ? pn : 0;
        volehash_half(half, V_oc, u_oc, cur,
                      l, l_hat, r0, r1, r2, r3, s0, s1,
                      vt, ut, t0, t1, (t0 == 0), (t1 == chunks), true,
                      pfsLo, pfsHi, pf);
        cur ^= 1;
    }
    for (int w = 0; w < GGM_HALF_VTILDA; w++) v_tilda_half[w] = vt[w];
    if (half == 0) for (int i = 0; i < 144; i++) u_tilda[i] = ut[i];
}

static void ch_main(int mode, int half, ap_uint<128> root, ap_uint<128> iv, int l, int l_hat,
                    ap_uint<128> r0, ap_uint<128> r1, ap_uint<128> r2, ap_uint<128> r3,
                    ap_uint<128> s0, ap_uint<128> s1,
                    ap_uint<128>* seeds_io, ap_uint<512>* u0_io,
                    ap_uint<512>* u, ap_uint<512>* V, ap_uint<512>* c,
                    ap_uint<256>* com_i_half, ap_uint<256>* v_tilda_half,
                    ap_uint<8>* u_tilda,
                    ap_uint<128> mu_lo, ap_uint<128> mu_hi, ap_uint<32> epoch,
                    ap_uint<512>* scratch,
                    hls::stream<ap_uint<256> > &pfsLo,
                    hls::stream<ap_uint<256> > &pfsHi) {
#pragma HLS inline off
VC_DO_PRAGMA(HLS allocation function instances = mmo1 limit = NAES)
#pragma HLS allocation function instances = keccak_f1600     limit = 1
#pragma HLS allocation function instances = h0_leaf_sweep     limit = 1
#pragma HLS allocation function instances = gf128_mul_shared limit = 1

    int chunks = (l_hat + 511) >> 9;

    static ap_uint<512> u_oc[2 * VC_TILE_CHUNKS];
    static ap_uint<512> V_oc[2 * GGM_HALF_FRACS * VC_TILE_CHUNKS];
#pragma HLS bind_storage variable = V_oc type = RAM_2P impl = URAM
#ifdef VOC_PART
#pragma HLS array_partition variable = V_oc cyclic factor = VOC_PART dim = 1
#endif

    const bool do_recon   = (mode == 6);
#ifdef VOLE_ONCHIP_CH1
    const bool do_chall1  = (mode == 5);
#else
    const bool do_chall1  = false;
#endif
    const bool do_ggm     = (mode == 0) || (mode == 4) || do_chall1;
    const bool do_convert = (mode == 1) || (mode == 2) || (mode == 4) || do_recon || do_chall1;
    const bool do_hash    = (mode == 1) || (mode == 3);
    const bool onchip_sd  = (mode == 4) || do_recon || do_chall1;

    static ap_uint<128> sd_g[GGM_HALF_LEAVES];
#pragma HLS bind_storage variable = sd_g type = RAM_2P impl = URAM

    static ap_uint<256> ci_g[GGM_HALF_TAU];
    static ap_uint<512> u0_oc[VC_MAX_CHUNKS];
    static ap_uint<512> c_oc[GGM_HALF_NCORR * VC_MAX_CHUNKS];
#pragma HLS bind_storage variable = c_oc type = RAM_2P impl = URAM

    ap_uint<8> dlt[GGM_HALF_TAU];
    for (int t = 0; t < GGM_HALF_TAU; t++) {
#pragma HLS unroll
        dlt[t] = 0;
    }
    if (do_ggm || do_recon) {
        ap_uint<128> pdec[GGM_HALF_TAU * VC_DEPTH];
#pragma HLS bind_storage variable = pdec type = RAM_2P impl = URAM
        if (do_recon) {
            for (int i = 0; i < GGM_HALF_TAU * VC_DEPTH; i++) {
#pragma HLS pipeline II = 1
                pdec[i] = seeds_io[i];
            }
            ap_uint<128> dw = seeds_io[GGM_HALF_TAU * VC_DEPTH];
            for (int t = 0; t < GGM_HALF_TAU; t++) {
#pragma HLS unroll
                dlt[t] = ap_uint<8>(dw.range(8 * t + 7, 8 * t));
            }
        } else {
            for (int i = 0; i < GGM_HALF_TAU * VC_DEPTH; i++) {
#pragma HLS unroll
                pdec[i] = 0;
            }
            for (int t = 0; t < GGM_HALF_TAU; t++) {
#pragma HLS unroll
                dlt[t] = 0;
            }
        }
        ggm_half_core_gen(do_recon ? 1 : 0, half, root, iv, pdec, dlt, sd_g, ci_g);
        if (!do_recon) {
            for (int k = 0; k < GGM_HALF_LEAVES; k++) {
#pragma HLS pipeline II = 1
                seeds_io[k] = sd_g[k];
            }
            for (int t = 0; t < GGM_HALF_TAU; t++) com_i_half[t] = ci_g[t];
        }
    }
    if (do_convert) {
        static ap_uint<128> sd[GGM_HALF_LEAVES + VC_PE];
#pragma HLS bind_storage variable = sd   type = RAM_2P impl = URAM
#pragma HLS array_partition variable = sd cyclic factor = 4 dim = 1
        if (onchip_sd) {
            for (int k = 0; k < GGM_HALF_LEAVES; k++) {
#pragma HLS pipeline II = 1
                sd[k] = sd_g[k];
            }
        } else {
            for (int k = 0; k < GGM_HALF_LEAVES; k++) {
#pragma HLS pipeline II = 1
                sd[k] = seeds_io[k];
            }
        }
        const int CTW = (chunks <= VC_CACHE_CHUNKS) ? chunks : VC_TILE_CHUNKS;
        const int CNT = (chunks + CTW - 1) / CTW;
        for (int t0 = (CNT - 1) * CTW; t0 >= 0; t0 -= CTW) {
            const int ti = t0 / CTW;
            const int vB = (chunks <= VC_CACHE_CHUNKS) ? 0
                          : (ti & 1) * (GGM_HALF_FRACS * VC_TILE_CHUNKS);
            const int uB = (chunks <= VC_CACHE_CHUNKS) ? 0
                          : (ti & 1) * VC_TILE_CHUNKS;
#pragma HLS loop_tripcount min = 1 max = 32
            int t1 = t0 + CTW; if (t1 > chunks) t1 = chunks;
            int tn = t1 - t0;

            convert_half(half, sd, u0_oc, iv, l_hat, u_oc + uB, V_oc + vB, c_oc, t0, t1);

            if (do_recon) {
                for (int til = 0; til < GGM_HALF_TAU; til++) {
                    if (half == 0 && til == 0) continue;
                    int slab = (half == 0) ? (til - 1) : til;
                    for (int d = 0; d < 8; d++) {
                        if (!(((int)dlt[til] >> d) & 1)) continue;
                        for (int k = 0; k < tn; k++) {
#pragma HLS pipeline II = 1
#pragma HLS loop_tripcount min = 18 max = 48
                            V_oc[vB + ((k << 6) | (8 * til + d))] ^= c[slab * chunks + (t0 + k)];
                        }
                    }
                }
            }
            {
                const int NV = GGM_HALF_FRACS * tn;
                const int NT = NV + (do_recon ? 0 : GGM_HALF_NCORR * tn);
                ap_uint<6> k = 0; ap_uint<7> fr = 0;
                ap_uint<24> vi = t0; ap_uint<21> ci = t0; ap_uint<9> co = 0;
                for (ap_uint<12> i = 0; i < NT; i++) {
#pragma HLS pipeline II = 1
#pragma HLS loop_tripcount min = 1152 max = 3456
                    const bool vph = (i < NV);
                    if (vph) V[vi + k] = V_oc[vB + (((int)k << 6) | (int)fr)];
                    else     c[ci + k] = c_oc[co + k];
                    if (++k == tn) {
                        k = 0;
                        if (vph) { vi += chunks; fr++; }
                        else     { ci += chunks; co += tn; }
                    }
                }
            }
            if (half == 0 && !do_recon)
                for (int k = 0; k < tn; k++) {
#pragma HLS pipeline II = 1
                    u[t0 + k] = u_oc[uB + k];
                }
        }
    }
#ifdef VOLE_ONCHIP_CH1
    if (do_chall1) {
        struct ScrRd { static __attribute__((noinline)) ap_uint<512> rd(ap_uint<512>* s2, int i2) {
#pragma HLS INLINE off
            return s2[i2]; } };
        ap_uint<128> c1r0, c1r1, c1r2, c1r3, c1s0, c1s1;
        if (half == 1) {
            for (int w = 0; w < 4; w++) {
#pragma HLS pipeline II = 2
                ap_uint<512> pk = 0;
                pk.range(255, 0)   = ci_g[2 * w];
                pk.range(511, 256) = ci_g[2 * w + 1];
                scratch[1 + w] = pk;
            }
            for (int i = 0; i < GGM_HALF_NCORR * chunks; i++) {
#pragma HLS pipeline II = 1
#pragma HLS loop_tripcount min = 376 max = 1024
                scratch[16 + i] = c[i];
            }
            ap_uint<512> fence = ScrRd::rd(scratch, 16 + GGM_HALF_NCORR * chunks - 1);
            ap_uint<512> db = 0; db.range(31, 0) = epoch; db[500] = fence[0];
            scratch[0] = db;
            for (;;) {
                ap_uint<512> f2 = ScrRd::rd(scratch, 5);
                if (f2.range(31, 0) == epoch) break;
            }
            ap_uint<512> w6 = scratch[6], w7 = scratch[7];
            c1r0 = w6.range(127, 0);   c1r1 = w6.range(255, 128);
            c1r2 = w6.range(383, 256); c1r3 = w6.range(511, 384);
            c1s0 = w7.range(127, 0);   c1s1 = w7.range(255, 128);
        } else {
            for (;;) {
                ap_uint<512> f1 = ScrRd::rd(scratch, 0);
                if (f1.range(31, 0) == epoch) break;
            }
            ap_uint<256> coms16[16];
#pragma HLS bind_storage variable = coms16 type = ram_2p impl = lutram
            for (int t = 0; t < GGM_HALF_TAU; t++) coms16[t] = ci_g[t];
            for (int w = 0; w < 4; w++) {
                ap_uint<512> pk = scratch[1 + w];
                coms16[8 + 2 * w]     = pk.range(255, 0);
                coms16[8 + 2 * w + 1] = pk.range(511, 256);
            }
            static ap_uint<512> u0b[VC_MAX_CHUNKS];
#pragma HLS bind_storage variable = u0b type = ram_2p impl = bram
            for (int k = 0; k < chunks; k++) u0b[k] = u[k];

            for (int i2 = 0; i2 < 25; i2++) m5_S[i2] = 0;
            ap_uint<256> hcom = 0;
            ap_uint<8> ch1b[96];
            const int wps = (l_hat + 511) >> 9;
            ap_uint<3>   src = 0;
            ap_uint<7>   ci2 = 0;
            ap_uint<4>   mi  = 0;
            int          sw  = 0;
            ap_uint<4>   seg = 0;
            ap_uint<512> wreg = 0;
            ap_uint<128> acc = 0; ap_uint<8> cnt = 0;
            ap_uint<5>   lp  = 0;
            bool s1 = true, done5 = false;
            while (!done5) {
#pragma HLS loop_tripcount min = 90 max = 66000
                bool perm = false, sq = false;
                if (lp == 21) {
                    perm = true;
                } else if (src == 0) {
                    int ct = (int)(ci2 >> 2), ln4 = (int)(ci2 & 3);
                    m5_S[lp] ^= coms16[ct].range(64 * ln4 + 63, 64 * ln4);
                    lp++; ci2++;
                    if (ci2 == 64) src = 5;
                } else if (src == 1) {
                    int m = (int)mi;
                    ap_uint<64> ln =
                        (m == 0) ? ap_uint<64>(mu_lo.range(63, 0))   :
                        (m == 1) ? ap_uint<64>(mu_lo.range(127, 64)) :
                        (m == 2) ? ap_uint<64>(mu_hi.range(63, 0))   :
                        (m == 3) ? ap_uint<64>(mu_hi.range(127, 64)) :
                                   ap_uint<64>(hcom.range(64 * (m - 4) + 63, 64 * (m - 4)));
                    m5_S[lp] ^= ln; lp++; mi++;
                    if (mi == 8) { mi = 0; src = 2; }
                } else if (cnt >= 64) {
                    m5_S[lp] ^= acc.range(63, 0); lp++;
                    acc >>= 64; cnt -= 64;
                } else if (src == 2) {
                    int s2 = sw / wps, wi = sw - s2 * wps;
                    if (seg == 0)
                        wreg = ((s2 < 7) ? c[s2 * chunks + wi]
                                         : scratch[16 + (s2 - 7) * chunks + wi])
                               ^ u0b[wi];
                    int nb = ((wi + 1) * 512 <= l_hat) ? 512 : (l_hat - wi * 512);
                    int lo = (int)seg * 64;
                    int take = nb - lo; if (take > 64) take = 64;
                    if (take > 0) {
                        ap_uint<64> bits = wreg.range(lo + 63, lo);
                        if (take < 64) bits &= (((ap_uint<64>)1 << take) - 1);
                        acc |= ((ap_uint<128>)bits) << cnt;
                        cnt += take;
                    }
                    if (++seg == 8) {
                        seg = 0; sw++;
                        if (sw == 15 * wps) {
                            cnt = (ap_uint<8>)((cnt >> 3) << 3);
                            acc &= (((ap_uint<128>)1) << cnt) - 1;
                            src = 3; mi = 0;
                        }
                    }
                } else if (src == 3) {
                    int m = (int)mi;
                    acc |= ((ap_uint<128>)ap_uint<64>(iv.range(64 * m + 63, 64 * m))) << cnt;
                    cnt += 64; mi++;
                    if (mi == 2) src = 4;
                } else if (src == 4) {
                    acc |= ((ap_uint<128>)0x02) << cnt; cnt += 8;
                    src = 5;
                } else {
                    m5_S[lp] ^= (s1 ? ap_uint<64>(0x01) : ap_uint<64>(acc.range(63, 0)));
                    ap_uint<8> pb = ap_uint<8>(lp) * 8 +
                                    (s1 ? ap_uint<8>(1) : ap_uint<8>(cnt >> 3));
                    m5_S[pb >> 3] ^= (ap_uint<64>(0x1F) << (8 * (pb & 7)));
                    m5_S[20]      ^= (ap_uint<64>(0x80) << 56);
                    perm = true; sq = true;
                }
                if (perm) {
                    h0_leaf_sweep(sd_g, iv, seeds_io, com_i_half, 1);
                    lp = 0;
                    if (sq) {
                        if (s1) {
                            for (int b2 = 0; b2 < 32; b2++)
                                hcom.range(8 * b2 + 7, 8 * b2) =
                                    ap_uint<8>(m5_S[b2 >> 3].range(8 * (b2 & 7) + 7, 8 * (b2 & 7)));
                            for (int i2 = 0; i2 < 25; i2++) m5_S[i2] = 0;
                            acc = 0; cnt = 0; mi = 0; s1 = false; src = 1;
                        } else {
                            for (int i2 = 0; i2 < 96; i2++)
                                ch1b[i2] = ap_uint<8>(m5_S[i2 >> 3].range(8 * (i2 & 7) + 7, 8 * (i2 & 7)));
                            done5 = true;
                        }
                    }
                }
            }
            ap_uint<512> w6 = 0, w7 = 0;
            for (int b2 = 0; b2 < 64; b2++) w6.range(8 * b2 + 7, 8 * b2) = ch1b[b2];
            for (int b2 = 0; b2 < 32; b2++) w7.range(8 * b2 + 7, 8 * b2) = ch1b[64 + b2];
            scratch[6] = w6; scratch[7] = w7;
            ap_uint<512> fence = ScrRd::rd(scratch, 7);
            ap_uint<512> db = 0; db.range(31, 0) = epoch; db[500] = fence[0];
            scratch[5] = db;
            c1r0 = w6.range(127, 0);   c1r1 = w6.range(255, 128);
            c1r2 = w6.range(383, 256); c1r3 = w6.range(511, 384);
            c1s0 = w7.range(127, 0);   c1s1 = w7.range(255, 128);
        }
        vh_walk(half, V_oc, u_oc, l, l_hat, chunks,
                c1r0, c1r1, c1r2, c1r3, c1s0, c1s1, v_tilda_half, u_tilda, pfsLo, pfsHi);
    }
#endif
    if (do_hash) {
        vh_walk(half, V_oc, u_oc, l, l_hat, chunks,
                r0, r1, r2, r3, s0, s1, v_tilda_half, u_tilda, pfsLo, pfsHi);
    }
}

void commit_hash_half(int mode, int half, ap_uint<128> root, ap_uint<128> iv, int l, int l_hat,
                      ap_uint<128> r0, ap_uint<128> r1, ap_uint<128> r2, ap_uint<128> r3,
                      ap_uint<128> s0, ap_uint<128> s1,
                      ap_uint<128>* seeds_io, ap_uint<512>* u0_io,
                      ap_uint<512>* u, ap_uint<512>* V, ap_uint<512>* c,
                      ap_uint<256>* com_i_half, ap_uint<256>* v_tilda_half,
                      ap_uint<8>* u_tilda,
                      ap_uint<128> mu_lo, ap_uint<128> mu_hi, ap_uint<32> epoch,
                      ap_uint<512>* scratch,
                      const ap_uint<256>* Vpf, const ap_uint<256>* upf) {
#pragma HLS INTERFACE m_axi port = u0_io       offset = slave bundle = gmem512 depth = 256  max_read_burst_length=64 max_write_burst_length=64 num_read_outstanding=8 num_write_outstanding=32 latency=64
#pragma HLS INTERFACE m_axi port = u           offset = slave bundle = gmem512 depth = 256  max_read_burst_length=64 max_write_burst_length=64 num_read_outstanding=8 num_write_outstanding=32 latency=64
#pragma HLS INTERFACE m_axi port = V           offset = slave bundle = gmem512 depth = 16384 max_read_burst_length=64 max_write_burst_length=64 num_read_outstanding=8 num_write_outstanding=32 latency=64
#pragma HLS INTERFACE m_axi port = c           offset = slave bundle = gmem512 depth = 2048 max_read_burst_length=64 max_write_burst_length=64 num_read_outstanding=8 num_write_outstanding=32 latency=64
#pragma HLS INTERFACE m_axi port = com_i_half  offset = slave bundle = gmem256 depth = 8    max_read_burst_length=16 max_write_burst_length=16 num_read_outstanding=4 num_write_outstanding=4 latency=16
#pragma HLS INTERFACE m_axi port = v_tilda_half offset = slave bundle = gmem256 depth = 36  max_read_burst_length=16 max_write_burst_length=16 num_read_outstanding=4 num_write_outstanding=4 latency=16
#pragma HLS INTERFACE m_axi port = seeds_io    offset = slave bundle = gmem128 depth = 2048 max_read_burst_length=32 max_write_burst_length=32 num_read_outstanding=4 num_write_outstanding=4 latency=64
#pragma HLS INTERFACE m_axi port = u_tilda     offset = slave bundle = gmem8   depth = 144  max_read_burst_length=2 max_write_burst_length=16 num_read_outstanding=2 num_write_outstanding=4 latency=64
#pragma HLS INTERFACE m_axi port = scratch     offset = slave bundle = gmem512 depth = 400  max_read_burst_length=64 max_write_burst_length=64 num_read_outstanding=8 num_write_outstanding=32 latency=64
#pragma HLS INTERFACE m_axi port = Vpf         offset = slave bundle = gmem256 depth = 32768 max_read_burst_length=16 max_write_burst_length=16 num_read_outstanding=4 num_write_outstanding=4 latency=16
#pragma HLS INTERFACE m_axi port = upf         offset = slave bundle = gmem256 depth = 512  max_read_burst_length=16 max_write_burst_length=16 num_read_outstanding=4 num_write_outstanding=4 latency=16
#pragma HLS interface ap_ctrl_chain port = return
#pragma HLS dataflow
    hls::stream<ap_uint<256>, 8> pfsLo;
    hls::stream<ap_uint<256>, 8> pfsHi;
    vh_pf(Vpf, upf, mode, l_hat, pfsLo, pfsHi);
    ch_main(mode, half, root, iv, l, l_hat, r0, r1, r2, r3, s0, s1,
            seeds_io, u0_io, u, V, c, com_i_half, v_tilda_half, u_tilda,
            mu_lo, mu_hi, epoch, scratch, pfsLo, pfsHi);
}
