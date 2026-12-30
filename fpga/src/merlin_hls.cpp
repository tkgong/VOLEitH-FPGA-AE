// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The VOLE-ocity Authors
#include "merlin_hls.h"
#include "shake.h"

static const int STROBE_R = 166;
#define MFLAG_I 1
#define MFLAG_A 2
#define MFLAG_C 4
#define MFLAG_M 16
#define MFLAG_K 32

static inline ap_uint<8> st_get(const MerlinHls& m, ap_uint<8> i) {
#pragma HLS inline
    return ap_uint<8>(m.A[i >> 3].range(8 * (i & 7) + 7, 8 * (i & 7)));
}
static inline void st_xor(MerlinHls& m, ap_uint<8> i, ap_uint<8> b) {
#pragma HLS inline
    m.A[i >> 3] ^= (ap_uint<64>(b) << (8 * (i & 7)));
}
static inline void st_set(MerlinHls& m, ap_uint<8> i, ap_uint<8> b) {
#pragma HLS inline
    ap_uint<64> lane = m.A[i >> 3];
    lane.range(8 * (i & 7) + 7, 8 * (i & 7)) = b;
    m.A[i >> 3] = lane;
}

static void m_run_f(MerlinHls& m) {
#pragma HLS inline off
    st_xor(m, m.pos, m.pos_begin);
    st_xor(m, m.pos + ap_uint<8>(1), 0x04);
    st_xor(m, STROBE_R + 1, 0x80);
    keccak_f1600(m.A);
    m.pos = 0; m.pos_begin = 0;
}

void merlin_ad_bytes(MerlinHls& m, const ap_uint<8>* data, int n) {
#pragma HLS inline off
    for (int i = 0; i < n; i++) {
#pragma HLS loop_tripcount min = 1 max = 24576
        st_xor(m, m.pos, data[i]);
        m.pos = m.pos + ap_uint<8>(1);
        if (m.pos == STROBE_R) m_run_f(m);
    }
}

static void m_begin_op(MerlinHls& m, ap_uint<8> flags, bool more) {
#pragma HLS inline off
    if (!more) {
        ap_uint<8> old_begin = m.pos_begin;
        m.pos_begin = m.pos + ap_uint<8>(1);
        m.cur_flags = flags;
        ap_uint<8> hdr[2];
        hdr[0] = old_begin; hdr[1] = flags;
        merlin_ad_bytes(m, hdr, 2);
        bool force_f = (flags & (MFLAG_C | MFLAG_K)) != 0;
        if (force_f && m.pos != 0) m_run_f(m);
    }
}

void merlin_load(const ap_uint<512> snap[4], MerlinHls& m) {
#pragma HLS inline off
    for (int i = 0; i < 25; i++) {
#pragma HLS pipeline II = 1
        int w = i >> 3, o = i & 7;
        m.A[i] = snap[w].range(64 * o + 63, 64 * o);
    }
    ap_uint<64> meta = snap[3].range(64 * 1 + 63, 64 * 1);
    m.pos       = ap_uint<8>(meta.range(7, 0));
    m.pos_begin = ap_uint<8>(meta.range(15, 8));
    m.cur_flags = ap_uint<8>(meta.range(23, 16));
}

void merlin_msg_begin(MerlinHls& m, const ap_uint<8>* label, int label_n, ap_uint<32> msg_len) {
#pragma HLS inline off
    m_begin_op(m, MFLAG_M | MFLAG_A, false);
    merlin_ad_bytes(m, label, label_n);
    ap_uint<8> le[4];
    for (int i = 0; i < 4; i++) le[i] = ap_uint<8>(msg_len.range(8 * i + 7, 8 * i));
    merlin_ad_bytes(m, le, 4);
    m_begin_op(m, MFLAG_A, false);
}

void merlin_challenge16(MerlinHls& m, const ap_uint<8>* label, int label_n, ap_uint<128>& out) {
#pragma HLS inline off
    m_begin_op(m, MFLAG_M | MFLAG_A, false);
    merlin_ad_bytes(m, label, label_n);
    ap_uint<8> le[4] ;
    ap_uint<32> len = 16;
    for (int i = 0; i < 4; i++) le[i] = ap_uint<8>(len.range(8 * i + 7, 8 * i));
    merlin_ad_bytes(m, le, 4);
    m_begin_op(m, MFLAG_I | MFLAG_A | MFLAG_C, false);
    ap_uint<128> v = 0;
    for (int i = 0; i < 16; i++) {
        v.range(8 * i + 7, 8 * i) = st_get(m, m.pos);
        st_set(m, m.pos, 0);
        m.pos = m.pos + ap_uint<8>(1);
        if (m.pos == STROBE_R) m_run_f(m);
    }
    out = v;
}

void merlin_ad_words(MerlinHls& m, const ap_uint<64>* w, int nbytes) {
#pragma HLS inline off
    int i = 0;
    while (i < nbytes) {
#pragma HLS pipeline off
#pragma HLS loop_tripcount min = 1 max = 160
        int room = STROBE_R - (int)m.pos;
        int take = nbytes - i; if (take > room) take = room;
        int t8 = take >> 3;
        ap_uint<8> p0 = m.pos;
        for (int k = 0; k < t8; k++) {
#pragma HLS pipeline II = 1
#pragma HLS loop_flatten off
#pragma HLS loop_tripcount min = 0 max = 20
            int bi = i + 8 * k;
            int wi = bi >> 3, wo = bi & 7;
            ap_uint<128> two = (ap_uint<128>(w[wi + 1]) << 64) | ap_uint<128>(w[wi]);
            ap_uint<64> chunk = two.range(8 * wo + 63, 8 * wo);
            ap_uint<8> p = p0 + ap_uint<8>(8 * k);
            int L = p >> 3, o = p & 7;
            if (o == 0) m.A[L] ^= chunk;
            else {
                m.A[L]     ^= (ap_uint<64>(chunk) << (8 * o));
                m.A[L + 1] ^= (ap_uint<64>(chunk) >> (64 - 8 * o));
            }
        }
        m.pos = p0 + ap_uint<8>(8 * t8);
        i += 8 * t8;
        int tail = take & 7;
        for (int k = 0; k < tail; k++) {
#pragma HLS pipeline off
#pragma HLS loop_tripcount min = 0 max = 7
            int bi = i + k;
            st_xor(m, m.pos, ap_uint<8>(w[bi >> 3].range(8 * (bi & 7) + 7, 8 * (bi & 7))));
            m.pos = m.pos + ap_uint<8>(1);
        }
        i += tail;
        if (m.pos == STROBE_R) m_run_f(m);
    }
}
