// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The VOLE-ocity Authors
#include "PRG.h"
#include "aes.hpp"

static ap_uint<32> load_le32(ap_uint<128> block, int byte_idx) {
#pragma HLS inline
    ap_uint<32> word = 0;
    word.range(7, 0) = block.range(byte_idx * 8 + 7, byte_idx * 8);
    word.range(15, 8) = block.range((byte_idx + 1) * 8 + 7, (byte_idx + 1) * 8);
    word.range(23, 16) = block.range((byte_idx + 2) * 8 + 7, (byte_idx + 2) * 8);
    word.range(31, 24) = block.range((byte_idx + 3) * 8 + 7, (byte_idx + 3) * 8);
    return word;
}

static void store_le32(ap_uint<128>& block, int byte_idx, ap_uint<32> word) {
#pragma HLS inline
    block.range(byte_idx * 8 + 7, byte_idx * 8) = word.range(7, 0);
    block.range((byte_idx + 1) * 8 + 7, (byte_idx + 1) * 8) = word.range(15, 8);
    block.range((byte_idx + 2) * 8 + 7, (byte_idx + 2) * 8) = word.range(23, 16);
    block.range((byte_idx + 3) * 8 + 7, (byte_idx + 3) * 8) = word.range(31, 24);
}

ap_uint<128> faest_prg_plaintext(ap_uint<128> iv, ap_uint<32> tweak, ap_uint<32> counter) {
#pragma HLS inline
    ap_uint<128> block = iv;
    ap_uint<32> low_word = load_le32(block, 0);
    ap_uint<32> high_word = load_le32(block, 12);

    store_le32(block, 0, low_word + counter);
    store_le32(block, 12, high_word + tweak);
    return block;
}

static const ap_uint<8> prgu_ssbox[256] = {
    0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,
    0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
    0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,
    0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
    0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,
    0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
    0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,
    0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
    0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,
    0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
    0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,
    0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
    0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,
    0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
    0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,
    0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16};

static ap_uint<8> prgu_sbox(ap_uint<8> x) {
#pragma HLS inline
    return prgu_ssbox[x];
}

struct prg_unified_pipe_word {
    ap_uint<128> state[4];
    ap_uint<128> round_key[4];
    ap_uint<16> tag;
};

static ap_uint<8> prgu_xtime(ap_uint<8> a) {
#pragma HLS inline
    return (a << 1) ^ (a[7] ? ap_uint<8>(0x1b) : ap_uint<8>(0x00));
}

static ap_uint<128> prgu_shift_rows(ap_uint<128> s) {
#pragma HLS inline
    ap_uint<128> o = s;

    o(15, 8) = s(47, 40);
    o(47, 40) = s(79, 72);
    o(79, 72) = s(111, 104);
    o(111, 104) = s(15, 8);

    o(23, 16) = s(87, 80);
    o(87, 80) = s(23, 16);
    o(55, 48) = s(119, 112);
    o(119, 112) = s(55, 48);

    o(31, 24) = s(127, 120);
    o(63, 56) = s(31, 24);
    o(95, 88) = s(63, 56);
    o(127, 120) = s(95, 88);
    return o;
}

static ap_uint<128> prgu_mix_columns(ap_uint<128> s) {
#pragma HLS inline
    ap_uint<128> o;

    for (int i = 0; i < 4; i++) {
#pragma HLS unroll
        ap_uint<8> s0 = s(i * 32 + 7, i * 32);
        ap_uint<8> s1 = s(i * 32 + 15, i * 32 + 8);
        ap_uint<8> s2 = s(i * 32 + 23, i * 32 + 16);
        ap_uint<8> s3 = s(i * 32 + 31, i * 32 + 24);

        ap_uint<8> x0 = prgu_xtime(s0);
        ap_uint<8> x1 = prgu_xtime(s1);
        ap_uint<8> x2 = prgu_xtime(s2);
        ap_uint<8> x3 = prgu_xtime(s3);

        o(i * 32 + 7, i * 32) = x0 ^ x1 ^ s1 ^ s2 ^ s3;
        o(i * 32 + 15, i * 32 + 8) = s0 ^ x1 ^ x2 ^ s2 ^ s3;
        o(i * 32 + 23, i * 32 + 16) = s0 ^ s1 ^ x2 ^ x3 ^ s3;
        o(i * 32 + 31, i * 32 + 24) = x0 ^ s0 ^ s1 ^ s2 ^ x3;
    }
    return o;
}

static ap_uint<8> prgu_rcon(int round) {
#pragma HLS inline
    const ap_uint<8> Rcon[10] = {0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80, 0x1b, 0x36};
    return Rcon[round - 1];
}

static ap_uint<128> prgu_next_round_key(ap_uint<128> prev_key, int round) {
#pragma HLS inline
    ap_uint<32> round_tmp = prev_key.range(127, 96);
    round_tmp = (round_tmp >> 8) | (round_tmp << 24);

    round_tmp.range(7, 0) = prgu_sbox(round_tmp.range(7, 0)) ^ prgu_rcon(round);
    round_tmp.range(15, 8) = prgu_sbox(round_tmp.range(15, 8));
    round_tmp.range(23, 16) = prgu_sbox(round_tmp.range(23, 16));
    round_tmp.range(31, 24) = prgu_sbox(round_tmp.range(31, 24));

    ap_uint<128> next_key;
    next_key.range(31, 0) = prev_key.range(31, 0) ^ round_tmp;
    next_key.range(63, 32) = prev_key.range(63, 32) ^ next_key.range(31, 0);
    next_key.range(95, 64) = prev_key.range(95, 64) ^ next_key.range(63, 32);
    next_key.range(127, 96) = prev_key.range(127, 96) ^ next_key.range(95, 64);
    return next_key;
}

static ap_uint<128> prgu_round_body(ap_uint<128> state, bool final_round) {
    #pragma HLS inline
    for (int j = 0; j < 16; j++) {
        #pragma HLS unroll
        state(j * 8 + 7, j * 8) = prgu_sbox(state(j * 8 + 7, j * 8));
    }

    state = prgu_shift_rows(state);
    if (!final_round) {
        state = prgu_mix_columns(state);
    }
    return state;
}

static void prgu_add_round_key(
    hls::stream<prg_unified_task>& in,
    hls::stream<prg_unified_pipe_word>& out,
    int ntasks
) {
    for (int i = 0; i < ntasks; i++) {
        #pragma HLS pipeline II=1
        #pragma HLS loop_tripcount min=1024 max=6144 avg=3072
        prg_unified_task task = in.read();
        #pragma HLS ARRAY_PARTITION variable=task.key complete dim=1
        #pragma HLS ARRAY_PARTITION variable=task.tweak complete dim=1
        #pragma HLS ARRAY_PARTITION variable=task.ctr complete dim=1
        prg_unified_pipe_word w;
        #pragma HLS ARRAY_PARTITION variable=w.state complete dim=1
        #pragma HLS ARRAY_PARTITION variable=w.round_key complete dim=1

        for (int lane = 0; lane < 4; lane++) {
            #pragma HLS unroll
            w.state[lane] = faest_prg_plaintext(task.iv, task.tweak[lane], task.ctr[lane]) ^ task.key[lane];
            w.round_key[lane] = task.key[lane];
        }

        w.tag = task.tag;
        out.write(w);
    }
}

template <int ROUND>
static void prgu_round_loop(
    hls::stream<prg_unified_pipe_word>& in,
    hls::stream<prg_unified_pipe_word>& out,
    int ntasks
) {
    for (int i = 0; i < ntasks; i++) {
        #pragma HLS pipeline II=1
        #pragma HLS loop_tripcount min=1024 max=6144 avg=3072
        prg_unified_pipe_word w = in.read();
        #pragma HLS ARRAY_PARTITION variable=w.state complete dim=1
        #pragma HLS ARRAY_PARTITION variable=w.round_key complete dim=1

        for (int lane = 0; lane < 4; lane++) {
            #pragma HLS unroll
            ap_uint<128> next_key = prgu_next_round_key(w.round_key[lane], ROUND);
            w.state[lane] = prgu_round_body(w.state[lane], false) ^ next_key;
            w.round_key[lane] = next_key;
        }
        out.write(w);
    }
}

static void prgu_final_loop(
    hls::stream<prg_unified_pipe_word>& in,
    hls::stream<prg_unified_result>& out,
    int ntasks
) {
    for (int i = 0; i < ntasks; i++) {
        #pragma HLS pipeline II=1
        #pragma HLS loop_tripcount min=1024 max=6144 avg=3072
        prg_unified_pipe_word w = in.read();
        #pragma HLS ARRAY_PARTITION variable=w.state complete dim=1
        #pragma HLS ARRAY_PARTITION variable=w.round_key complete dim=1

        prg_unified_result result;
        #pragma HLS ARRAY_PARTITION variable=result.out complete dim=1
        for (int lane = 0; lane < 4; lane++) {
            #pragma HLS unroll
            ap_uint<128> next_key = prgu_next_round_key(w.round_key[lane], 10);
            result.out[lane] = prgu_round_body(w.state[lane], true) ^ next_key;
        }
        result.tag = w.tag;
        out.write(result);
    }
}

ap_uint<128> aes128_block(ap_uint<128> key, ap_uint<128> pt) {
#pragma HLS inline off
    ap_uint<128> state = pt ^ key;
    ap_uint<128> rk = key;
    for (int r = 1; r <= 9; r++) {
#pragma HLS unroll
        ap_uint<128> next_key = prgu_next_round_key(rk, r);
        state = prgu_round_body(state, false) ^ next_key;
        rk = next_key;
    }
    ap_uint<128> last_key = prgu_next_round_key(rk, 10);
    return prgu_round_body(state, true) ^ last_key;
}

static const ap_uint<128> MMO_RK[11] = {
    ap_uint<128>("0x79656b20657479622036312027736541"),
    ap_uint<128>("0xace20b5dd587607db0f3191f90c5283f"),
    ap_uint<128>("0x15c2c229b920c9746ca7a909dc54b016"),
    ap_uint<128>("0xb9483763ac8af54a15aa3c3e790d9537"),
    ap_uint<128>("0x823339b23b7b0ed197f1fb9b825bc7a5"),
    ap_uint<128>("0x9bf1c85f19c2f1ed22b9ff3cb54804a7"),
    ap_uint<128>("0xdad663e14127abbe58e55a537a5ca56f"),
    ap_uint<128>("0x411fc1d89bc9a239daee0987820b53d4"),
    ap_uint<128>("0xe3b0f94aa2af389239669aabe388932c"),
    ap_uint<128>("0x4de02fddae50d6970cffee05359974ae"),
    ap_uint<128>("0x1b3582c256d5ad1ff8857b88f47a958d"),
};

ap_uint<128> mmo1(ap_uint<128> key, ap_uint<128> pt) {
#pragma HLS inline off
    ap_uint<128> x = key ^ pt;
    ap_uint<128> state = x ^ MMO_RK[0];
    for (int r = 1; r <= 9; r++) {
#pragma HLS unroll
        state = prgu_round_body(state, false) ^ MMO_RK[r];
    }
    return prgu_round_body(state, true) ^ MMO_RK[10] ^ x;
}

void aes4_pt(const ap_uint<128> key[4], const ap_uint<128> pt[4], ap_uint<128> out[4]) {
#pragma HLS inline
#pragma HLS ARRAY_PARTITION variable = key complete dim = 1
#pragma HLS ARRAY_PARTITION variable = pt complete dim = 1
#pragma HLS ARRAY_PARTITION variable = out complete dim = 1
    for (int lane = 0; lane < 4; lane++) {
#pragma HLS unroll
        out[lane] = mmo1(key[lane], pt[lane]);
    }
}

prg_unified_result aes_lane(prg_unified_task task) {
#pragma HLS inline off
#pragma HLS ARRAY_PARTITION variable = task.key complete dim = 1
#pragma HLS ARRAY_PARTITION variable = task.tweak complete dim = 1
#pragma HLS ARRAY_PARTITION variable = task.ctr complete dim = 1
    ap_uint<128> pt[4];
#pragma HLS ARRAY_PARTITION variable = pt complete dim = 1
    for (int lane = 0; lane < 4; lane++) {
#pragma HLS unroll
        pt[lane] = faest_prg_plaintext(task.iv, task.tweak[lane], task.ctr[lane]);
    }
    prg_unified_result result;
#pragma HLS ARRAY_PARTITION variable = result.out complete dim = 1
    aes4_pt(task.key, pt, result.out);
    result.tag = task.tag;
    return result;
}

void PRG_Unified(
    hls::stream<prg_unified_task>& tasks,
    hls::stream<prg_unified_result>& results,
    int ntasks
) {
    #pragma HLS DATAFLOW
    hls::stream<prg_unified_pipe_word> s0;
    hls::stream<prg_unified_pipe_word> s1;
    hls::stream<prg_unified_pipe_word> s2;
    hls::stream<prg_unified_pipe_word> s3;
    hls::stream<prg_unified_pipe_word> s4;
    hls::stream<prg_unified_pipe_word> s5;
    hls::stream<prg_unified_pipe_word> s6;
    hls::stream<prg_unified_pipe_word> s7;
    hls::stream<prg_unified_pipe_word> s8;
    hls::stream<prg_unified_pipe_word> s9;
    #pragma HLS STREAM variable=s0 depth=4
    #pragma HLS STREAM variable=s1 depth=4
    #pragma HLS STREAM variable=s2 depth=4
    #pragma HLS STREAM variable=s3 depth=4
    #pragma HLS STREAM variable=s4 depth=4
    #pragma HLS STREAM variable=s5 depth=4
    #pragma HLS STREAM variable=s6 depth=4
    #pragma HLS STREAM variable=s7 depth=4
    #pragma HLS STREAM variable=s8 depth=4
    #pragma HLS STREAM variable=s9 depth=4

    prgu_add_round_key(tasks, s0, ntasks);
    prgu_round_loop<1>(s0, s1, ntasks);
    prgu_round_loop<2>(s1, s2, ntasks);
    prgu_round_loop<3>(s2, s3, ntasks);
    prgu_round_loop<4>(s3, s4, ntasks);
    prgu_round_loop<5>(s4, s5, ntasks);
    prgu_round_loop<6>(s5, s6, ntasks);
    prgu_round_loop<7>(s6, s7, ntasks);
    prgu_round_loop<8>(s7, s8, ntasks);
    prgu_round_loop<9>(s8, s9, ntasks);
    prgu_final_loop(s9, results, ntasks);
}
