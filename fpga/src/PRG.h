// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The VOLE-ocity Authors
#ifndef VOLEITH_PRG_H
#define VOLEITH_PRG_H

#include "ap_int.h"
#include <hls_stream.h>

struct prg_unified_task {
    ap_uint<128> key[4];
    ap_uint<128> iv;
    ap_uint<32> tweak[4];
    ap_uint<32> ctr[4];
    ap_uint<16> tag;
};

struct prg_unified_result {
    ap_uint<128> out[4];
    ap_uint<16> tag;
};

ap_uint<128> faest_prg_plaintext(ap_uint<128> iv, ap_uint<32> tweak, ap_uint<32> counter);

ap_uint<128> aes128_block(ap_uint<128> key, ap_uint<128> pt);

ap_uint<128> mmo1(ap_uint<128> key, ap_uint<128> pt);
void aes4_pt(const ap_uint<128> key[4], const ap_uint<128> pt[4], ap_uint<128> out[4]);

#define PRG_TAG_ROOT    (ap_uint<128>(1) << 120)
#define PRG_TAG_TREE    (ap_uint<128>(2) << 120)
#define PRG_TAG_STRETCH (ap_uint<128>(3) << 120)

prg_unified_result aes_lane(prg_unified_task task);

void PRG_Unified(
    hls::stream<prg_unified_task>& tasks,
    hls::stream<prg_unified_result>& results,
    int ntasks
);

#endif
