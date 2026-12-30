// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The VOLE-ocity Authors
#include "shake.h"

static inline ap_uint<64> rotl64(ap_uint<64> x, unsigned n) {
#pragma HLS inline
    return (n == 0) ? x : ap_uint<64>((x << n) | (x >> (64 - n)));
}

static const ap_uint<64> KECCAK_RC[24] = {
    0x0000000000000001ULL, 0x0000000000008082ULL, 0x800000000000808aULL, 0x8000000080008000ULL,
    0x000000000000808bULL, 0x0000000080000001ULL, 0x8000000080008081ULL, 0x8000000000008009ULL,
    0x000000000000008aULL, 0x0000000000000088ULL, 0x0000000080008009ULL, 0x000000008000000aULL,
    0x000000008000808bULL, 0x800000000000008bULL, 0x8000000000008089ULL, 0x8000000000008003ULL,
    0x8000000000008002ULL, 0x8000000000000080ULL, 0x000000000000800aULL, 0x800000008000000aULL,
    0x8000000080008081ULL, 0x8000000000008080ULL, 0x0000000080000001ULL, 0x8000000080008008ULL};

static void kround_theta(ap_uint<64> A[25]) {
#pragma HLS inline off
#pragma HLS pipeline II = 1
#pragma HLS latency min = 1 max = 1
#pragma HLS array_partition variable = A complete dim = 1
    ap_uint<64> C[5];
#pragma HLS array_partition variable = C complete
    for (int i = 0; i < 5; i++) {
#pragma HLS unroll
        C[i] = A[i] ^ A[i + 5] ^ A[i + 10] ^ A[i + 15] ^ A[i + 20];
    }
    for (int i = 0; i < 5; i++) {
#pragma HLS unroll
        ap_uint<64> D = C[(i + 4) % 5] ^ rotl64(C[(i + 1) % 5], 1);
        for (int j = 0; j < 25; j += 5) {
#pragma HLS unroll
            A[i + j] ^= D;
        }
    }
}
static void kround_rpci(ap_uint<64> A[25], ap_uint<64> rc) {
#pragma HLS inline off
#pragma HLS pipeline II = 1
#pragma HLS latency min = 1 max = 1
#pragma HLS array_partition variable = A complete dim = 1
    ap_uint<64> t[24];
#pragma HLS array_partition variable = t complete
    t[0] = rotl64(A[1], 1);   t[1] = rotl64(A[10], 3);  t[2] = rotl64(A[7], 6);   t[3] = rotl64(A[11], 10);
    t[4] = rotl64(A[17], 15); t[5] = rotl64(A[18], 21);  t[6] = rotl64(A[3], 28);  t[7] = rotl64(A[5], 36);
    t[8] = rotl64(A[16], 45); t[9] = rotl64(A[8], 55);   t[10] = rotl64(A[21], 2); t[11] = rotl64(A[24], 14);
    t[12] = rotl64(A[4], 27); t[13] = rotl64(A[15], 41); t[14] = rotl64(A[23], 56);t[15] = rotl64(A[19], 8);
    t[16] = rotl64(A[13], 25);t[17] = rotl64(A[12], 43); t[18] = rotl64(A[2], 62); t[19] = rotl64(A[20], 18);
    t[20] = rotl64(A[14], 39);t[21] = rotl64(A[22], 61); t[22] = rotl64(A[9], 20); t[23] = rotl64(A[6], 44);
    A[10] = t[0];  A[7] = t[1];   A[11] = t[2];  A[17] = t[3];  A[18] = t[4];  A[3] = t[5];
    A[5] = t[6];   A[16] = t[7];  A[8] = t[8];   A[21] = t[9];  A[24] = t[10]; A[4] = t[11];
    A[15] = t[12]; A[23] = t[13]; A[19] = t[14]; A[13] = t[15]; A[12] = t[16]; A[2] = t[17];
    A[20] = t[18]; A[14] = t[19]; A[22] = t[20]; A[9] = t[21];  A[6] = t[22];  A[1] = t[23];
    for (int j = 0; j < 25; j += 5) {
#pragma HLS unroll
        ap_uint<64> r[5];
#pragma HLS array_partition variable = r complete
        for (int i = 0; i < 5; i++) {
#pragma HLS unroll
            r[i] = A[j + i];
        }
        for (int i = 0; i < 5; i++) {
#pragma HLS unroll
            A[j + i] ^= (~r[(i + 1) % 5]) & r[(i + 2) % 5];
        }
    }
    A[0] ^= rc;
}

static void keccak_rblk(ap_uint<64> A[25], int base) {
#pragma HLS inline off
#pragma HLS array_partition variable = A complete dim = 1
    for (int ri = 0; ri < UHASH; ri++) {
#pragma HLS unroll
        int rnd = base + ri;
#if (24 % UHASH) != 0
        if (rnd >= 24) continue;
#endif
        kround_theta(A);
        kround_rpci(A, KECCAK_RC[rnd]);
    }
}

void keccak_f1600(ap_uint<64> A[25]) {
#pragma HLS inline off
#pragma HLS array_partition variable = A complete dim = 1
#pragma HLS allocation function instances = keccak_rblk limit = 1
    for (int g = 0; g < KECCAK_II; g++) {
        keccak_rblk(A, g * UHASH);
    }
}

void h0_shake128(ap_uint<128> key, ap_uint<128> iv, ap_uint<128>& seed, ap_uint<256>& com) {
#pragma HLS inline
    ap_uint<64> st[25];
#pragma HLS array_partition variable = st complete dim = 1
    for (int i = 0; i < 25; i++) {
#pragma HLS unroll
        st[i] = 0;
    }
    st[0] = key.range(63, 0);
    st[1] = key.range(127, 64);
    st[2] = iv.range(63, 0);
    st[3] = iv.range(127, 64);
    st[4] = ap_uint<64>(0x0000000000001F00ULL);
    st[20] = ap_uint<64>(0x8000000000000000ULL);

    keccak_f1600(st);

    seed.range(63, 0) = st[0];
    seed.range(127, 64) = st[1];
    com.range(63, 0) = st[2];
    com.range(127, 64) = st[3];
    com.range(191, 128) = st[4];
    com.range(255, 192) = st[5];
}

void shake128_coms(const ap_uint<256>* coms, int n_coms, ap_uint<256>& out) {
#pragma HLS inline off
#pragma HLS allocation function instances = keccak_f1600 limit = 1
    ap_uint<64> st[25];
#pragma HLS array_partition variable = st complete dim = 1
    for (int i = 0; i < 25; i++) {
#pragma HLS unroll
        st[i] = 0;
    }
    const int total = 4 * n_coms;
    const int full = total / 21;
    int li = 0;
    for (int b = 0; b < full; b++) {
#pragma HLS loop_tripcount min = 3 max = 48
        for (int r = 0; r < 21; r++) {
#pragma HLS pipeline II = 1
            int idx = li + r;
            st[r] ^= coms[idx >> 2].range(64 * (idx & 3) + 63, 64 * (idx & 3));
        }
        li += 21;
        keccak_f1600(st);
    }
    const int pos = total - li;
    for (int r = 0; r < pos; r++) {
#pragma HLS loop_tripcount min = 0 max = 20
#pragma HLS pipeline II = 1
        int idx = li + r;
        st[r] ^= coms[idx >> 2].range(64 * (idx & 3) + 63, 64 * (idx & 3));
    }
    st[pos] ^= ap_uint<64>(0x0000000000001F01ULL);
    st[20] ^= ap_uint<64>(0x8000000000000000ULL);
    keccak_f1600(st);
    out.range(63, 0) = st[0];
    out.range(127, 64) = st[1];
    out.range(191, 128) = st[2];
    out.range(255, 192) = st[3];
}

void shake128_coms_x8(const ap_uint<256>* coms, ap_uint<256> out[8]) {
#pragma HLS inline off
#pragma HLS allocation function instances = keccak_f1600 limit = 1
    const int NS = 8, NC = 256;
    ap_uint<64> st[NS][25];
#pragma HLS array_partition variable = st complete dim = 0
    for (int t = 0; t < NS; t++)
        for (int i = 0; i < 25; i++) {
#pragma HLS unroll
            st[t][i] = 0;
        }
    const int total = 4 * NC;
    const int full = total / 21;
    int li = 0;
    for (int b = 0; b < full; b++) {
        for (int i = 0; i < NS * 21; i++) {
#pragma HLS pipeline II = 1
            int t = i / 21, r = i - t * 21;
            int idx = li + r;
            st[t][r] ^= coms[t * NC + (idx >> 2)].range(64 * (idx & 3) + 63, 64 * (idx & 3));
        }
        li += 21;
        for (int t = 0; t < NS; t += 2) {
DO_PRAGMA(HLS pipeline II = KECCAK_II)
            ap_uint<64> a[25], b[25];
#pragma HLS array_partition variable = a complete
#pragma HLS array_partition variable = b complete
            for (int r = 0; r < 25; r++) {
#pragma HLS unroll
                a[r] = st[t][r]; b[r] = st[t + 1][r];
            }
            keccak_f1600(a);
            keccak_f1600(b);
            for (int r = 0; r < 25; r++) {
#pragma HLS unroll
                st[t][r] = a[r]; st[t + 1][r] = b[r];
            }
        }
    }
    const int pos = total - li;
    for (int t = 0; t < NS; t++) {
        for (int r = 0; r < pos; r++) {
#pragma HLS pipeline II = 1
            int idx = li + r;
            st[t][r] ^= coms[t * NC + (idx >> 2)].range(64 * (idx & 3) + 63, 64 * (idx & 3));
        }
    }
    for (int t = 0; t < NS; t++) {
#pragma HLS unroll
        st[t][pos] ^= ap_uint<64>(0x0000000000001F01ULL);
        st[t][20]  ^= ap_uint<64>(0x8000000000000000ULL);
    }
    for (int t = 0; t < NS; t += 2) {
DO_PRAGMA(HLS pipeline II = KECCAK_II)
        ap_uint<64> a[25], b[25];
#pragma HLS array_partition variable = a complete
#pragma HLS array_partition variable = b complete
        for (int r = 0; r < 25; r++) {
#pragma HLS unroll
            a[r] = st[t][r]; b[r] = st[t + 1][r];
        }
        keccak_f1600(a);
        keccak_f1600(b);
        for (int r = 0; r < 25; r++) {
#pragma HLS unroll
            st[t][r] = a[r]; st[t + 1][r] = b[r];
        }
    }
    for (int t = 0; t < NS; t++) {
#pragma HLS unroll
        out[t].range(63, 0)    = st[t][0];
        out[t].range(127, 64)  = st[t][1];
        out[t].range(191, 128) = st[t][2];
        out[t].range(255, 192) = st[t][3];
    }
}

void compute_hcom(const ap_uint<256>* coms, ap_uint<256>& h_com) {
    ap_uint<256> com_i[16];
    for (int ti = 0; ti < 16; ti++) {
        shake128_coms(&coms[ti * 256], 256, com_i[ti]);
    }
    shake128_coms(com_i, 16, h_com);
}

void shake_inc_init(Shake128Inc& s) {
#pragma HLS inline
    for (int i = 0; i < 25; i++) {
#pragma HLS unroll
        s.A[i] = 0;
    }
    s.lpos = 0;
}

void shake_inc_lane(Shake128Inc& s, ap_uint<64> lane) {
#pragma HLS inline
    s.A[s.lpos] ^= lane;
    if (s.lpos == 20) {
        keccak_f1600(s.A);
        s.lpos = 0;
    } else {
        s.lpos = s.lpos + ap_uint<5>(1);
    }
}

void shake_inc_fin(Shake128Inc& s, ap_uint<64> tail, int ntail,
                   ap_uint<8> domain, ap_uint<8> out[96]) {
#pragma HLS inline
    ap_uint<8> pos8 = ap_uint<8>(s.lpos) * 8;
    for (int k = 0; k < 8; k++) {
        if (k > ntail) continue;
        ap_uint<8> b = (k < ntail) ? ap_uint<8>(tail.range(8 * k + 7, 8 * k)) : domain;
        s.A[pos8 >> 3] ^= (ap_uint<64>(b) << (8 * (pos8 & 7)));
        pos8++;
        if (pos8 == 168) { keccak_f1600(s.A); pos8 = 0; }
    }
    s.A[pos8 >> 3] ^= (ap_uint<64>(0x1F) << (8 * (pos8 & 7)));
    s.A[20] ^= (ap_uint<64>(0x80) << 56);
    keccak_f1600(s.A);
    for (int i = 0; i < 96; i++) {
#pragma HLS pipeline II = 1
        out[i] = ap_uint<8>(s.A[i >> 3].range(8 * (i & 7) + 7, 8 * (i & 7)));
    }
    s.lpos = 0;
}
