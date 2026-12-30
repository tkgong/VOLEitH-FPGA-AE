// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The VOLE-ocity Authors
#ifndef VOLEITH_COMMIT_STREAM_H
#define VOLEITH_COMMIT_STREAM_H

#include "ap_int.h"
#include "hls_stream.h"
#include "CommitHashHalf.h"
#include "GgmDual.h"
#include "VOLECommit.h"

typedef ap_uint<512> stoken;

void mem_mover(int mode, int half, int l_hat,
               ap_uint<128>* seeds_io, ap_uint<512>* u0_io, ap_uint<512>* u,
               ap_uint<512>* V, ap_uint<512>* c, ap_uint<256>* com_i_half,
               ap_uint<256>* v_tilda_half, ap_uint<8>* u_tilda,
               hls::stream<stoken>& m2c, hls::stream<stoken>& c2m);

void commit_compute(int mode, int half, ap_uint<128> root, ap_uint<128> iv,
                    int l, int l_hat,
                    ap_uint<128> r0, ap_uint<128> r1, ap_uint<128> r2, ap_uint<128> r3,
                    ap_uint<128> s0, ap_uint<128> s1,
                    hls::stream<stoken>& m2c, hls::stream<stoken>& c2m);

#endif
