// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The VOLE-ocity Authors
#ifndef VOLEITH_MERLIN_HLS_H
#define VOLEITH_MERLIN_HLS_H

#include "ap_int.h"

struct MerlinHls {
    ap_uint<64> A[25];
    ap_uint<8>  pos, pos_begin, cur_flags;
};

void merlin_load(const ap_uint<512> snap[4], MerlinHls& m);

void merlin_msg_begin(MerlinHls& m, const ap_uint<8>* label, int label_n, ap_uint<32> msg_len);
void merlin_ad_bytes(MerlinHls& m, const ap_uint<8>* data, int n);
void merlin_ad_words(MerlinHls& m, const ap_uint<64>* w, int nbytes);

void merlin_challenge16(MerlinHls& m, const ap_uint<8>* label, int label_n, ap_uint<128>& out);

#endif
