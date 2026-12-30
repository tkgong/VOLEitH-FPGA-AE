// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The VOLE-ocity Authors
#include "CommitStream.h"
#include "PRG.h"
#include "shake.h"
#include "gf128.h"

static inline stoken pack4_128(const ap_uint<128> a[], int base) {
    stoken w;
    for (int j = 0; j < 4; j++) {
#pragma HLS unroll
        w.range(128 * j + 127, 128 * j) = a[base + j];
    }
    return w;
}
static inline void unpack4_128(stoken w, ap_uint<128> a[], int base) {
    for (int j = 0; j < 4; j++) {
#pragma HLS unroll
        a[base + j] = w.range(128 * j + 127, 128 * j);
    }
}
static inline stoken pack2_256(const ap_uint<256> a[], int base) {
    stoken w;
    w.range(255, 0)   = a[base + 0];
    w.range(511, 256) = a[base + 1];
    return w;
}

void commit_compute(int mode, int half, ap_uint<128> root, ap_uint<128> iv,
                    int l, int l_hat,
                    ap_uint<128> r0, ap_uint<128> r1, ap_uint<128> r2, ap_uint<128> r3,
                    ap_uint<128> s0, ap_uint<128> s1,
                    hls::stream<stoken>& m2c, hls::stream<stoken>& c2m) {
#pragma HLS INTERFACE axis port = m2c
#pragma HLS INTERFACE axis port = c2m
#pragma HLS INTERFACE s_axilite port = return
VC_DO_PRAGMA(HLS allocation function instances = mmo1 limit = NAES)
#pragma HLS allocation function instances = keccak_f1600     limit = 2
#pragma HLS allocation function instances = gf128_mul_shared limit = 1
    const int chunks = (l_hat + 511) >> 9;

    if (mode == 0) {
        static ap_uint<128> sd[GGM_HALF_LEAVES];
        static ap_uint<256> ci[GGM_HALF_TAU];
#pragma HLS bind_storage variable = sd type = RAM_2P impl = URAM
        ggm_half_core(half, root, iv, sd, ci);
        for (int i = 0; i < GGM_HALF_LEAVES / 4; i++) {
#pragma HLS pipeline II = 1
            c2m.write(pack4_128(sd, 4 * i));
        }
        for (int i = 0; i < GGM_HALF_TAU / 2; i++) {
#pragma HLS pipeline II = 1
            c2m.write(pack2_256(ci, 2 * i));
        }
    } else {
        static ap_uint<128> sd[GGM_HALF_LEAVES];
        static ap_uint<512> u_oc[VC_MAX_CHUNKS];
        static ap_uint<512> u0_oc[VC_MAX_CHUNKS];
        static ap_uint<512> V_oc[GGM_HALF_FRACS * VC_MAX_CHUNKS];
        static ap_uint<512> c_oc[GGM_HALF_NCORR * VC_MAX_CHUNKS];
#pragma HLS bind_storage variable = sd   type = RAM_2P impl = URAM
#pragma HLS bind_storage variable = V_oc type = RAM_2P impl = URAM
#ifdef VOC_PART
#pragma HLS array_partition variable = V_oc cyclic factor = VOC_PART
#endif
#pragma HLS bind_storage variable = c_oc type = RAM_2P impl = URAM
        for (int i = 0; i < GGM_HALF_LEAVES / 4; i++) {
#pragma HLS pipeline II = 1
            unpack4_128(m2c.read(), sd, 4 * i);
        }
        convert_half(half, sd, u0_oc, iv, l_hat, u_oc, V_oc, c_oc);
        static ap_uint<256> vt[GGM_HALF_VTILDA];
        ap_uint<8> ut[144];
        volehash_half(half, V_oc, u_oc, l, l_hat, r0, r1, r2, r3, s0, s1, vt, ut);

        for (int i = 0; i < GGM_HALF_FRACS * chunks; i++) {
#pragma HLS pipeline II = 1
            c2m.write(V_oc[i]);
        }
        for (int i = 0; i < GGM_HALF_NCORR * chunks; i++) {
#pragma HLS pipeline II = 1
            c2m.write(c_oc[i]);
        }
        for (int i = 0; i < GGM_HALF_VTILDA / 2; i++) {
#pragma HLS pipeline II = 1
            c2m.write(pack2_256(vt, 2 * i));
        }
        if (half == 0) {
            for (int k = 0; k < chunks; k++) { c2m.write(u_oc[k]);  }
            for (int k = 0; k < chunks; k++) { c2m.write(u0_oc[k]); }
            for (int i = 0; i < 3; i++) {
                stoken w = 0;
                for (int j = 0; j < 64; j++) {
                    int idx = 64 * i + j;
                    if (idx < 144) w.range(8 * j + 7, 8 * j) = ut[idx];
                }
                c2m.write(w);
            }
        }
    }
}

void mem_mover(int mode, int half, int l_hat,
               ap_uint<128>* seeds_io, ap_uint<512>* u0_io, ap_uint<512>* u,
               ap_uint<512>* V, ap_uint<512>* c, ap_uint<256>* com_i_half,
               ap_uint<256>* v_tilda_half, ap_uint<8>* u_tilda,
               hls::stream<stoken>& m2c, hls::stream<stoken>& c2m) {
#pragma HLS INTERFACE m_axi port=u0_io        offset=slave bundle=gmem512 depth=48   max_read_burst_length=64 max_write_burst_length=64 num_read_outstanding=8 num_write_outstanding=8 latency=64
#pragma HLS INTERFACE m_axi port=u            offset=slave bundle=gmem512 depth=48   max_read_burst_length=64 max_write_burst_length=64 num_read_outstanding=8 num_write_outstanding=8 latency=64
#pragma HLS INTERFACE m_axi port=V            offset=slave bundle=gmem512 depth=3072 max_read_burst_length=64 max_write_burst_length=64 num_read_outstanding=8 num_write_outstanding=8 latency=64
#pragma HLS INTERFACE m_axi port=c            offset=slave bundle=gmem512 depth=384  max_read_burst_length=64 max_write_burst_length=64 num_read_outstanding=8 num_write_outstanding=8 latency=64
#pragma HLS INTERFACE m_axi port=com_i_half   offset=slave bundle=gmem256 depth=8    max_read_burst_length=64 max_write_burst_length=64 num_read_outstanding=8 num_write_outstanding=8 latency=64
#pragma HLS INTERFACE m_axi port=v_tilda_half offset=slave bundle=gmem256 depth=36   max_read_burst_length=64 max_write_burst_length=64 num_read_outstanding=8 num_write_outstanding=8 latency=64
#pragma HLS INTERFACE m_axi port=seeds_io     offset=slave bundle=gmem128 depth=2048 max_read_burst_length=64 max_write_burst_length=64 num_read_outstanding=8 num_write_outstanding=8 latency=64
#pragma HLS INTERFACE m_axi port=u_tilda      offset=slave bundle=gmem8   depth=144  max_read_burst_length=64 max_write_burst_length=64 num_read_outstanding=8 num_write_outstanding=8 latency=64
#pragma HLS INTERFACE axis port = m2c
#pragma HLS INTERFACE axis port = c2m
#pragma HLS INTERFACE s_axilite port = return
    const int chunks = (l_hat + 511) >> 9;

    if (mode == 0) {
        for (int i = 0; i < GGM_HALF_LEAVES / 4; i++) {
#pragma HLS pipeline II = 1
            stoken w = c2m.read();
            for (int j = 0; j < 4; j++) seeds_io[4 * i + j] = w.range(128 * j + 127, 128 * j);
        }
        for (int i = 0; i < GGM_HALF_TAU / 2; i++) {
#pragma HLS pipeline II = 1
            stoken w = c2m.read();
            com_i_half[2 * i + 0] = w.range(255, 0);
            com_i_half[2 * i + 1] = w.range(511, 256);
        }
    } else {
        for (int i = 0; i < GGM_HALF_LEAVES / 4; i++) {
#pragma HLS pipeline II = 1
            stoken w;
            for (int j = 0; j < 4; j++) w.range(128 * j + 127, 128 * j) = seeds_io[4 * i + j];
            m2c.write(w);
        }
        for (int i = 0; i < GGM_HALF_FRACS * chunks; i++) {
#pragma HLS pipeline II = 1
            V[i] = c2m.read();
        }
        for (int i = 0; i < GGM_HALF_NCORR * chunks; i++) {
#pragma HLS pipeline II = 1
            c[i] = c2m.read();
        }
        for (int i = 0; i < GGM_HALF_VTILDA / 2; i++) {
#pragma HLS pipeline II = 1
            stoken w = c2m.read();
            v_tilda_half[2 * i + 0] = w.range(255, 0);
            v_tilda_half[2 * i + 1] = w.range(511, 256);
        }
        if (half == 0) {
            for (int k = 0; k < chunks; k++) u[k]     = c2m.read();
            for (int k = 0; k < chunks; k++) u0_io[k] = c2m.read();
            for (int i = 0; i < 3; i++) {
                stoken w = c2m.read();
                for (int j = 0; j < 64; j++) {
                    int idx = 64 * i + j;
                    if (idx < 144) u_tilda[idx] = w.range(8 * j + 7, 8 * j);
                }
            }
        }
    }
}
