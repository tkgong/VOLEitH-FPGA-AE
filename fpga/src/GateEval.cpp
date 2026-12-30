// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The VOLE-ocity Authors
#include "GateEval.h"
#include "merlin_hls.h"
#include "shake.h"
#include "superfield.h"
#include "gf128.h"

#ifndef __SYNTHESIS__
#include <iostream>
#endif

struct ge_acc_task_t {
    ap_uint<128> mx;
    ap_uint<128> my;
    ap_uint<128> a1;
    ap_uint<128> chi;
    ap_uint<1> last;
    ap_uint<32> private_pos;
    ap_uint<32> vole_pos;
    ap_uint<32> challenge_pos;
};

struct bge_exec_task_t {
    ge_bank_cmd_t cmd;
    ap_uint<1> u_bit;
    ap_uint<128> v_mask;
    ap_uint<128> chi;
    ap_uint<1> last;
    ap_uint<32> private_pos;
    ap_uint<32> vole_pos;
    ap_uint<32> challenge_pos;
};

static ap_uint<128> ge_xtime(ap_uint<128> a) {
#pragma HLS inline
    ap_uint<1> carry = a[127];
    ap_uint<128> shifted = a << 1;
    return carry ? (shifted ^ ap_uint<128>(0x87)) : shifted;
}

static ap_uint<1> ge_gf128_mul_step4(
    ap_uint<128> b,
    ap_uint<128>& res,
    ap_uint<128>& x,
    ap_uint<7>& idx
) {
#pragma HLS inline
    ap_uint<128> local_res = res;
    ap_uint<128> local_x = x;
    ap_uint<7> base = idx;
    for (int k = 0; k < 4; ++k) {
#pragma HLS unroll
        ap_uint<7> bit_idx = base + k;
        if (b[bit_idx]) {
            local_res ^= local_x;
        }
        local_x = ge_xtime(local_x);
    }
    res = local_res;
    x = local_x;
    if (idx == 124) {
        idx = 0;
        return 1;
    }
    idx += 4;
    return 0;
}

static ap_uint<128> ge_gf128_mul_step4_full(ap_uint<128> a, ap_uint<128> b) {
#pragma HLS inline off
    ap_uint<128> res = 0;
    ap_uint<128> x = a;
    ap_uint<7> idx = 0;
    for (int s = 0; s < 32; ++s) {
#pragma HLS pipeline
        ge_gf128_mul_step4(b, res, x, idx);
    }
    return res;
}

static ap_uint<1> ge_get_packed_bit(const ap_uint<512>* words, ap_uint<32> idx) {
#pragma HLS inline
    ap_uint<32> word_idx = idx >> 9;
    ap_uint<9> bit_idx = idx.range(8, 0);
    ap_uint<512> word = words[word_idx];
    return word[bit_idx];
}

static void ge_set_packed_bit(ap_uint<512>* words, ap_uint<32> idx, ap_uint<1> bit) {
#pragma HLS inline
    ap_uint<32> word_idx = idx >> 9;
    ap_uint<9> bit_idx = idx.range(8, 0);
    ap_uint<512> word = words[word_idx];
    word[bit_idx] = bit;
    words[word_idx] = word;
}

static void ge_store_seq_bit(
    ap_uint<512>* words,
    ap_uint<32> idx,
    ap_uint<1> bit,
    ap_uint<32>& cached_word_idx,
    ap_uint<512>& cached_word,
    ap_uint<1>& cached_valid
) {
#pragma HLS inline
    ap_uint<32> word_idx = idx >> 9;
    ap_uint<9> bit_idx = idx.range(8, 0);
    if (!cached_valid) {
        cached_word_idx = word_idx;
        cached_word = 0;
        cached_valid = 1;
    } else if (cached_word_idx != word_idx) {
        words[cached_word_idx] = cached_word;
        cached_word_idx = word_idx;
        cached_word = 0;
    }
    cached_word[bit_idx] = bit;
}

static void ge_flush_seq_word(
    ap_uint<512>* words,
    ap_uint<32> cached_word_idx,
    ap_uint<512> cached_word,
    ap_uint<1> cached_valid
) {
#pragma HLS inline
    if (cached_valid) {
        words[cached_word_idx] = cached_word;
    }
}

static ap_uint<128> ge_select(ap_uint<1> bit, ap_uint<128> x) {
#pragma HLS inline
    return bit ? x : ap_uint<128>(0);
}

static void ge_load_vole_tile(
    const ap_uint<512>* u,
    const ap_uint<512>* V,
    int ellhat_chunks,
    ap_uint<32> chunk,
    ap_uint<512>& u_word,
    ap_uint<512> v_tile[GE_GF128_BITS]
) {
    u_word = u[chunk];
    for (int load_pair = 0; load_pair < 64; ++load_pair) {
#pragma HLS pipeline II = 1
#pragma HLS loop_tripcount min = 64 max = 64 avg = 64
        ap_uint<7> f0 = ap_uint<7>(load_pair) << 1;
        v_tile[f0] = V[f0 * ellhat_chunks + chunk];
        v_tile[f0 + 1] = V[(f0 + 1) * ellhat_chunks + chunk];
    }
}

static ap_uint<128> ge_gather_v_mask(ap_uint<512> v_tile[GE_GF128_BITS], ap_uint<9> bit_idx) {
#pragma HLS inline
    ap_uint<128> mask = 0;
    for (int f = 0; f < GE_GF128_BITS; ++f) {
#pragma HLS unroll
        mask[f] = v_tile[f][bit_idx];
    }
    return mask;
}

static void ge_get_vole_pair_from_tile(
    ap_uint<512> u_word,
    ap_uint<512> v_tile[GE_GF128_BITS],
    ap_uint<9> bit_idx,
    ap_uint<1>& u_bit,
    ap_uint<128>& v_mask
) {
#pragma HLS inline
    u_bit = u_word[bit_idx];
    v_mask = ge_gather_v_mask(v_tile, bit_idx);
}

static void ge_issue_stage(
    const ge_step_t* schedule,
    int num_steps,
    const ge_xor_gate_t* xor_gates,
    const ge_and_gate_t* and_gates,
    const ap_uint<512>* private_bits,
    int private_start,
    int private_count,
    const ap_uint<512>* u,
    const ap_uint<512>* V,
    const ap_uint<128>* challenges,
    int ellhat_chunks,
    ap_uint<512>* wire_value,
    ap_uint<128>* wire_mask,
    ap_uint<512>* d,
    hls::stream<ge_acc_task_t>& issue_tasks
) {
    ap_uint<512> u_word = 0;
    ap_uint<512> v_tile[GE_GF128_BITS];
#pragma HLS ARRAY_PARTITION variable = v_tile complete dim = 1

    ap_uint<32> d_cached_word_idx = 0;
    ap_uint<512> d_cached_word = 0;
    ap_uint<1> d_cached_valid = 0;

    ap_uint<32> private_pos = 0;
    ap_uint<32> vole_pos = 0;
    ap_uint<32> challenge_pos = 0;
    ap_uint<32> acc_count = 0;

#ifndef __SYNTHESIS__
    unsigned long long dbg_private_bits = 0;
    unsigned long long dbg_tile_loads = 0;
    unsigned long long dbg_xor_gates = 0;
    unsigned long long dbg_and_gates = 0;
#endif

    ge_set_packed_bit(wire_value, GE_CONST_ZERO_WIRE, 0);
    ge_set_packed_bit(wire_value, GE_CONST_ONE_WIRE, 1);
    wire_mask[GE_CONST_ZERO_WIRE] = 0;
    wire_mask[GE_CONST_ONE_WIRE] = 0;

    for (int base = 0; base < private_count; base += 512) {
        #pragma HLS loop_tripcount min = 1 max = 2 avg = 2
        ap_uint<32> chunk = vole_pos >> 9;
        ge_load_vole_tile(u, V, ellhat_chunks, chunk, u_word, v_tile);
#ifndef __SYNTHESIS__
        dbg_tile_loads++;
#endif
        int remain = private_count - base;
        int count = remain > 512 ? 512 : remain;
        for (int i = 0; i < 512; ++i) {
        #pragma HLS pipeline II = 1
        #pragma HLS loop_tripcount min = 256 max = 512 avg = 384
            if (i < count) {
                ap_uint<1> bit = ge_get_packed_bit(private_bits, private_pos);
                ap_uint<1> u_bit;
                ap_uint<128> v_mask;
                ge_get_vole_pair_from_tile(u_word, v_tile, vole_pos.range(8, 0), u_bit, v_mask);

                ap_uint<32> w = ap_uint<32>(private_start + base + i);
                ge_set_packed_bit(wire_value, w, bit);
                wire_mask[w] = v_mask;
                ge_store_seq_bit(d, vole_pos, bit ^ u_bit, d_cached_word_idx, d_cached_word, d_cached_valid);
                private_pos++;
                vole_pos++;
#ifndef __SYNTHESIS__
                dbg_private_bits++;
#endif
            }
        }
    }

    ap_uint<32> loaded_chunk = 0xffffffff;
    for (int step_i = 0; step_i < GE_SHA256_STEPS; ++step_i) {
#pragma HLS loop_tripcount min = 133217 max = 133217 avg = 133217
        if (step_i < num_steps) {
            ap_uint<32> target_chunk = vole_pos >> 9;
            if (target_chunk != loaded_chunk) {
                ge_load_vole_tile(u, V, ellhat_chunks, target_chunk, u_word, v_tile);
                loaded_chunk = target_chunk;
#ifndef __SYNTHESIS__
                dbg_tile_loads++;
#endif
            }

            ge_step_t step = schedule[step_i];
            if (step.op == GE_OP_XOR) {
                ge_xor_gate_t g = xor_gates[step.idx];
                ap_uint<1> x = ge_get_packed_bit(wire_value, g.in1);
                ap_uint<1> y = ge_get_packed_bit(wire_value, g.in2);
                ap_uint<128> mx = wire_mask[g.in1];
                ap_uint<128> my = wire_mask[g.in2];
                ge_set_packed_bit(wire_value, g.out, x ^ y);
                wire_mask[g.out] = mx ^ my;
#ifndef __SYNTHESIS__
                dbg_xor_gates++;
#endif
            } else {
                ge_and_gate_t g = and_gates[step.idx];
                ap_uint<1> x = ge_get_packed_bit(wire_value, g.in1);
                ap_uint<1> y = ge_get_packed_bit(wire_value, g.in2);
                ap_uint<128> mx = wire_mask[g.in1];
                ap_uint<128> my = wire_mask[g.in2];
                ap_uint<1> z = x & y;
                ap_uint<1> u_bit;
                ap_uint<128> v_mask;
                ge_get_vole_pair_from_tile(u_word, v_tile, vole_pos.range(8, 0), u_bit, v_mask);

                ge_set_packed_bit(wire_value, g.out, z);
                wire_mask[g.out] = v_mask;
                ge_store_seq_bit(d, vole_pos, z ^ u_bit, d_cached_word_idx, d_cached_word, d_cached_valid);

                ge_acc_task_t task;
                task.mx = mx;
                task.my = my;
                task.a1 = ge_select(y, mx) ^ ge_select(x, my) ^ v_mask;
                task.chi = challenges[challenge_pos];
                task.last = 0;
                task.private_pos = 0;
                task.vole_pos = 0;
                task.challenge_pos = 0;
                issue_tasks.write(task);

                acc_count++;
                vole_pos++;
                challenge_pos++;
#ifndef __SYNTHESIS__
                dbg_and_gates++;
#endif
            }
        }
    }

    ge_flush_seq_word(d, d_cached_word_idx, d_cached_word, d_cached_valid);

    ge_acc_task_t last_task;
    last_task.mx = 0;
    last_task.my = 0;
    last_task.a1 = 0;
    last_task.chi = 0;
    last_task.last = 1;
    last_task.private_pos = private_pos;
    last_task.vole_pos = vole_pos;
    last_task.challenge_pos = challenge_pos;
    issue_tasks.write(last_task);

#ifndef __SYNTHESIS__
    const unsigned long long gate_count = dbg_xor_gates + dbg_and_gates;
    const unsigned long long tile_cycles = dbg_tile_loads * 64ULL;
    const unsigned long long private_cycles = dbg_private_bits + 2ULL * 64ULL;
    const unsigned long long issue_min_cycles = private_cycles + tile_cycles + gate_count * 24ULL;
    const unsigned long long issue_max_cycles = private_cycles + tile_cycles + gate_count * 42ULL;
    const unsigned long long dispatch_cycles = dbg_and_gates + 1ULL;
    const unsigned long long acc_per_lane = (dbg_and_gates + GE_ACC_LANES - 1ULL) / GE_ACC_LANES;
    const unsigned long long acc_cycles = acc_per_lane * 103ULL;
    const unsigned long long total_min = issue_min_cycles > acc_cycles ? issue_min_cycles : acc_cycles;
    const unsigned long long total_max = issue_max_cycles > acc_cycles ? issue_max_cycles : acc_cycles;

    std::cout << "[GateEval estimate] private_bits=" << dbg_private_bits
              << " xor_gates=" << dbg_xor_gates
              << " and_gates=" << dbg_and_gates
              << " tile_loads=" << dbg_tile_loads
              << " dispatch_cycles=" << dispatch_cycles
              << " acc_cycles_16lane=" << acc_cycles
              << std::endl;
    std::cout << "[GateEval estimate] issue_cycles_min=" << issue_min_cycles
              << " issue_cycles_max=" << issue_max_cycles
              << " total_cycles_min=" << total_min
              << " total_cycles_max=" << total_max
              << " time_at_10ns_ms=" << (double)total_min * 0.00001
              << ".." << (double)total_max * 0.00001
              << std::endl;
#endif
}

static void ge_dispatch_acc_tasks(
    hls::stream<ge_acc_task_t>& issue_tasks,
    hls::stream<ge_acc_task_t> acc_tasks[GE_ACC_LANES]
) {
    ap_uint<4> lane = 0;
    for (;;) {
#pragma HLS pipeline II = 1
#pragma HLS loop_tripcount min = 1 max = 65537 avg = 22574
        ge_acc_task_t task = issue_tasks.read();
        if (task.last) {
            for (int l = 0; l < GE_ACC_LANES; ++l) {
#pragma HLS unroll
                acc_tasks[l].write(task);
            }
            break;
        }

        switch (lane) {
            case 0: acc_tasks[0].write(task); break;
            case 1: acc_tasks[1].write(task); break;
            case 2: acc_tasks[2].write(task); break;
            case 3: acc_tasks[3].write(task); break;
            case 4: acc_tasks[4].write(task); break;
            case 5: acc_tasks[5].write(task); break;
            case 6: acc_tasks[6].write(task); break;
            case 7: acc_tasks[7].write(task); break;
            case 8: acc_tasks[8].write(task); break;
            case 9: acc_tasks[9].write(task); break;
            case 10: acc_tasks[10].write(task); break;
            case 11: acc_tasks[11].write(task); break;
            case 12: acc_tasks[12].write(task); break;
            case 13: acc_tasks[13].write(task); break;
            case 14: acc_tasks[14].write(task); break;
            default: acc_tasks[15].write(task); break;
        }
        lane++;
    }
}

static void ge_accumulate_lane(
    hls::stream<ge_acc_task_t>& tasks,
    hls::stream<ge_accum_t>& lane_out
) {
    ge_accum_t out;
    out.a0_tilde = 0;
    out.a1_tilde = 0;
    out.private_pos = 0;
    out.vole_pos = 0;
    out.challenge_pos = 0;

    for (int i = 0; i < GE_SHA256_AND_COUNT + 1; ++i) {
#pragma HLS loop_tripcount min = 1412 max = 1413 avg = 1412
        ge_acc_task_t task = tasks.read();
        if (task.last) {
            out.private_pos = task.private_pos;
            out.vole_pos = task.vole_pos;
            out.challenge_pos = task.challenge_pos;
            break;
        }
        ap_uint<128> a0 = ge_gf128_mul_step4_full(task.mx, task.my);
        out.a0_tilde ^= ge_gf128_mul_step4_full(task.chi, a0);
        out.a1_tilde ^= ge_gf128_mul_step4_full(task.chi, task.a1);
    }

    lane_out.write(out);
}

static void ge_reduce_lanes(
    hls::stream<ge_accum_t> lane_out[GE_ACC_LANES],
    ge_accum_t* out
) {
    ge_accum_t result;
    result.a0_tilde = 0;
    result.a1_tilde = 0;
    result.private_pos = 0;
    result.vole_pos = 0;
    result.challenge_pos = 0;

    for (int lane = 0; lane < GE_ACC_LANES; ++lane) {
#pragma HLS pipeline II = 1
        ge_accum_t partial = lane_out[lane].read();
        result.a0_tilde ^= partial.a0_tilde;
        result.a1_tilde ^= partial.a1_tilde;
        if (partial.vole_pos > result.vole_pos) {
            result.private_pos = partial.private_pos;
            result.vole_pos = partial.vole_pos;
            result.challenge_pos = partial.challenge_pos;
        }
    }
    out[0] = result;
}

void gate_eval(
    const ge_step_t* schedule,
    int num_steps,
    const ge_xor_gate_t* xor_gates,
    const ge_and_gate_t* and_gates,
    const ap_uint<512>* private_bits,
    int private_start,
    int private_count,
    const ap_uint<512>* u,
    const ap_uint<512>* V,
    const ap_uint<128>* challenges,
    int ellhat_chunks,
    ap_uint<512>* wire_value,
    ap_uint<128>* wire_mask,
    ap_uint<512>* d,
    ge_accum_t* out
) {
#pragma HLS DATAFLOW
    hls::stream<ge_acc_task_t> acc_tasks[GE_ACC_LANES];
    hls::stream<ge_accum_t> lane_out[GE_ACC_LANES];
    hls::stream<ge_acc_task_t> issue_tasks;
#pragma HLS ARRAY_PARTITION variable = acc_tasks complete dim = 1
#pragma HLS ARRAY_PARTITION variable = lane_out complete dim = 1
#pragma HLS STREAM variable = acc_tasks depth = 64
#pragma HLS STREAM variable = lane_out depth = 2
#pragma HLS STREAM variable = issue_tasks depth = 64

    ge_issue_stage(
        schedule,
        num_steps,
        xor_gates,
        and_gates,
        private_bits,
        private_start,
        private_count,
        u,
        V,
        challenges,
        ellhat_chunks,
        wire_value,
        wire_mask,
        d,
        issue_tasks
    );

    ge_dispatch_acc_tasks(issue_tasks, acc_tasks);

    for (int lane = 0; lane < GE_ACC_LANES; ++lane) {
#pragma HLS unroll
        ge_accumulate_lane(acc_tasks[lane], lane_out[lane]);
    }

    ge_reduce_lanes(lane_out, out);
}

void gate_eval_top(
    const ge_step_t* schedule,
    int num_steps,
    const ge_xor_gate_t* xor_gates,
    const ge_and_gate_t* and_gates,
    const ap_uint<512>* private_bits,
    int private_start,
    int private_count,
    const ap_uint<512>* u,
    const ap_uint<512>* V,
    const ap_uint<128>* challenges,
    int ellhat_chunks,
    ap_uint<512>* wire_value,
    ap_uint<128>* wire_mask,
    ap_uint<512>* d,
    ge_accum_t* out
) {
#pragma HLS INTERFACE m_axi port = schedule offset = slave bundle = gmem0 depth = 160000
#pragma HLS INTERFACE m_axi port = xor_gates offset = slave bundle = gmem1 depth = 120000
#pragma HLS INTERFACE m_axi port = and_gates offset = slave bundle = gmem2 depth = 25000
#pragma HLS INTERFACE m_axi port = private_bits offset = slave bundle = gmem3 depth = 2
#pragma HLS INTERFACE m_axi port = u offset = slave bundle = gmem4 depth = 47
#pragma HLS INTERFACE m_axi port = V offset = slave bundle = gmem5 depth = 6016
#pragma HLS INTERFACE m_axi port = challenges offset = slave bundle = gmem6 depth = 25000
#pragma HLS INTERFACE m_axi port = wire_value offset = slave bundle = gmem7 depth = 313
#pragma HLS INTERFACE m_axi port = wire_mask offset = slave bundle = gmem8 depth = 160000
#pragma HLS INTERFACE m_axi port = d offset = slave bundle = gmem9 depth = 47
#pragma HLS INTERFACE m_axi port = out offset = slave bundle = gmem10 depth = 1
#pragma HLS INTERFACE s_axilite port = schedule bundle = control
#pragma HLS INTERFACE s_axilite port = num_steps bundle = control
#pragma HLS INTERFACE s_axilite port = xor_gates bundle = control
#pragma HLS INTERFACE s_axilite port = and_gates bundle = control
#pragma HLS INTERFACE s_axilite port = private_bits bundle = control
#pragma HLS INTERFACE s_axilite port = u bundle = control
#pragma HLS INTERFACE s_axilite port = V bundle = control
#pragma HLS INTERFACE s_axilite port = challenges bundle = control
#pragma HLS INTERFACE s_axilite port = ellhat_chunks bundle = control
#pragma HLS INTERFACE s_axilite port = private_start bundle = control
#pragma HLS INTERFACE s_axilite port = private_count bundle = control
#pragma HLS INTERFACE s_axilite port = wire_value bundle = control
#pragma HLS INTERFACE s_axilite port = wire_mask bundle = control
#pragma HLS INTERFACE s_axilite port = d bundle = control
#pragma HLS INTERFACE s_axilite port = out bundle = control
#pragma HLS INTERFACE s_axilite port = return bundle = control

    gate_eval(
        schedule,
        num_steps,
        xor_gates,
        and_gates,
        private_bits,
        private_start,
        private_count,
        u,
        V,
        challenges,
        ellhat_chunks,
        wire_value,
        wire_mask,
        d,
        out
    );
}

void gate_eval_naive_latency_top(
    const ge_step_t* schedule,
    int num_steps,
    const ge_xor_gate_t* xor_gates,
    const ge_and_gate_t* and_gates,
    const ap_uint<512>* private_bits,
    int private_start,
    int private_count,
    const ap_uint<512>* u,
    const ap_uint<512>* V,
    const ap_uint<128>* challenges,
    int ellhat_chunks,
    ap_uint<512>* d,
    ge_accum_t* out
) {
#pragma HLS INTERFACE m_axi port = schedule offset = slave bundle = gmem0 depth = 160000
#pragma HLS INTERFACE m_axi port = xor_gates offset = slave bundle = gmem1 depth = 120000
#pragma HLS INTERFACE m_axi port = and_gates offset = slave bundle = gmem2 depth = 25000
#pragma HLS INTERFACE m_axi port = private_bits offset = slave bundle = gmem3 depth = 2
#pragma HLS INTERFACE m_axi port = u offset = slave bundle = gmem4 depth = 47
#pragma HLS INTERFACE m_axi port = V offset = slave bundle = gmem5 depth = 6016
#pragma HLS INTERFACE m_axi port = challenges offset = slave bundle = gmem6 depth = 25000
#pragma HLS INTERFACE m_axi port = d offset = slave bundle = gmem7 depth = 47
#pragma HLS INTERFACE m_axi port = out offset = slave bundle = gmem8 depth = 1
#pragma HLS INTERFACE s_axilite port = schedule bundle = control
#pragma HLS INTERFACE s_axilite port = num_steps bundle = control
#pragma HLS INTERFACE s_axilite port = xor_gates bundle = control
#pragma HLS INTERFACE s_axilite port = and_gates bundle = control
#pragma HLS INTERFACE s_axilite port = private_bits bundle = control
#pragma HLS INTERFACE s_axilite port = u bundle = control
#pragma HLS INTERFACE s_axilite port = V bundle = control
#pragma HLS INTERFACE s_axilite port = challenges bundle = control
#pragma HLS INTERFACE s_axilite port = ellhat_chunks bundle = control
#pragma HLS INTERFACE s_axilite port = private_start bundle = control
#pragma HLS INTERFACE s_axilite port = private_count bundle = control
#pragma HLS INTERFACE s_axilite port = d bundle = control
#pragma HLS INTERFACE s_axilite port = out bundle = control
#pragma HLS INTERFACE s_axilite port = return bundle = control

    static ap_uint<512> wire_value[(GE_MAX_WIRES + 511) / 512];
    static ap_uint<128> wire_mask[GE_MAX_WIRES];
#pragma HLS BIND_STORAGE variable = wire_value type = RAM_2P impl = BRAM
#pragma HLS BIND_STORAGE variable = wire_mask type = RAM_2P impl = URAM

    gate_eval(
        schedule,
        num_steps,
        xor_gates,
        and_gates,
        private_bits,
        private_start,
        private_count,
        u,
        V,
        challenges,
        ellhat_chunks,
        wire_value,
        wire_mask,
        d,
        out
    );
}

static ap_uint<128> bge_gf128_mul(ap_uint<128> a, ap_uint<128> b) {
#pragma HLS inline off
    ap_uint<128> res = 0;
    ap_uint<128> x = a;
    for (int i = 0; i < 128; ++i) {
#pragma HLS loop_tripcount min = 128 max = 128 avg = 128
        if (b[i]) {
            res ^= x;
        }
        x = ge_xtime(x);
    }
    return res;
}

static void bge_get_vole_pair(
    const ap_uint<512>* u,
    const ap_uint<512>* V,
    int ellhat_chunks,
    ap_uint<32> vole_idx,
    ap_uint<1>& u_bit,
    ap_uint<128>& v_mask
) {
#pragma HLS inline
    ap_uint<32> chunk = vole_idx >> 9;
    ap_uint<9> bit = vole_idx.range(8, 0);
    ap_uint<512> u_word = u[chunk];
    u_bit = u_word[bit];

    ap_uint<128> mask = 0;
    for (int frac = 0; frac < GE_GF128_BITS; ++frac) {
#pragma HLS unroll
        ap_uint<512> v_word = V[frac * ellhat_chunks + chunk];
        mask[frac] = v_word[bit];
    }
    v_mask = mask;
}

static void bge_set_d_bit(ap_uint<512>* d, ap_uint<32> idx, ap_uint<1> bit) {
#pragma HLS inline
    ap_uint<32> chunk = idx >> 9;
    ap_uint<9> off = idx.range(8, 0);
    ap_uint<512> word = d[chunk];
    word[off] = bit;
    d[chunk] = word;
}

static ap_uint<1> bge_read_value(
    ap_uint<1> value[BGE_BANKS][BGE_BANK_DEPTH],
    ap_uint<4> bank,
    ap_uint<8> off
) {
#pragma HLS inline
    return value[bank][off];
}

static ap_uint<1> bge_read_value_fwd(
    ap_uint<1> value[BGE_BANKS][BGE_BANK_DEPTH],
    ap_uint<4> bank,
    ap_uint<8> off,
    ap_uint<1> fwd_valid,
    ap_uint<4> fwd_bank,
    ap_uint<8> fwd_off,
    ap_uint<1> fwd_value
) {
#pragma HLS inline
    return (fwd_valid && bank == fwd_bank && off == fwd_off) ? fwd_value : value[bank][off];
}

static ap_uint<128> bge_read_mask(
    ap_uint<128> mask[BGE_BANKS][BGE_BANK_DEPTH],
    ap_uint<4> bank,
    ap_uint<8> off
) {
#pragma HLS inline
    return mask[bank][off];
}

static ap_uint<128> bge_read_mask_fwd(
    ap_uint<128> mask[BGE_BANKS][BGE_BANK_DEPTH],
    ap_uint<4> bank,
    ap_uint<8> off,
    ap_uint<1> fwd_valid,
    ap_uint<4> fwd_bank,
    ap_uint<8> fwd_off,
    ap_uint<128> fwd_mask
) {
#pragma HLS inline
    return (fwd_valid && bank == fwd_bank && off == fwd_off) ? fwd_mask : mask[bank][off];
}

static void bge_write_slot(
    ap_uint<1> value0[BGE_BANKS][BGE_BANK_DEPTH],
    ap_uint<1> value1[BGE_BANKS][BGE_BANK_DEPTH],
    ap_uint<128> mask0[BGE_BANKS][BGE_BANK_DEPTH],
    ap_uint<128> mask1[BGE_BANKS][BGE_BANK_DEPTH],
    ap_uint<4> bank,
    ap_uint<8> off,
    ap_uint<1> value,
    ap_uint<128> mask
) {
#pragma HLS inline
    value0[bank][off] = value;
    value1[bank][off] = value;
    mask0[bank][off] = mask;
    mask1[bank][off] = mask;
}

static void bge_prepare_exec_tasks(
    const ge_bank_cmd_t* commands,
    int num_commands,
    const ap_uint<512>* u,
    const ap_uint<512>* V,
    const ap_uint<128>* challenges,
    int ellhat_chunks,
    ap_uint<32> private_pos,
    ap_uint<32> start_vole_pos,
    hls::stream<bge_exec_task_t>& exec_tasks
) {
    ap_uint<512> u_word = 0;
    ap_uint<512> v_tile[GE_GF128_BITS];
#pragma HLS ARRAY_PARTITION variable = v_tile complete dim = 1

    int step_i = 0;
    ap_uint<32> vole_pos = start_vole_pos;
    ap_uint<32> and_pos = 0;

    for (int chunk_iter = 0; chunk_iter < GE_SHA256_ELLHAT_CHUNKS; ++chunk_iter) {
#pragma HLS loop_tripcount min = 46 max = 47 avg = 46
        if (step_i >= num_commands) {
            break;
        }

        ap_uint<32> active_chunk = vole_pos >> 9;
        ge_load_vole_tile(u, V, ellhat_chunks, active_chunk, u_word, v_tile);

        for (int scan_i = 0; scan_i < GE_SHA256_STEPS; ++scan_i) {
#pragma HLS pipeline II = 1
#pragma HLS loop_tripcount min = 1 max = 135073 avg = 2937
            if (step_i >= num_commands) {
                break;
            }

            ge_bank_cmd_t cmd = commands[step_i];
            if (cmd.op == BGE_OP_AND && ((vole_pos >> 9) != active_chunk)) {
                break;
            }

            bge_exec_task_t task;
            task.cmd = cmd;
            task.u_bit = 0;
            task.v_mask = 0;
            task.chi = 0;
            task.last = 0;
            task.private_pos = 0;
            task.vole_pos = 0;
            task.challenge_pos = 0;

            if (cmd.op == BGE_OP_AND) {
                ge_get_vole_pair_from_tile(u_word, v_tile, vole_pos.range(8, 0), task.u_bit, task.v_mask);
                task.chi = challenges[and_pos];
                task.vole_pos = vole_pos;
                vole_pos++;
                and_pos++;
            }

            exec_tasks.write(task);
            step_i++;
        }
    }

    bge_exec_task_t last_task;
    last_task.cmd.op = 0;
    last_task.cmd.src0_bank = 0;
    last_task.cmd.src0_off = 0;
    last_task.cmd.src1_bank = 0;
    last_task.cmd.src1_off = 0;
    last_task.cmd.dst_bank = 0;
    last_task.cmd.dst_off = 0;
    last_task.cmd.constant = 0;
    last_task.cmd.vole_idx = 0;
    last_task.u_bit = 0;
    last_task.v_mask = 0;
    last_task.chi = 0;
    last_task.last = 1;
    last_task.private_pos = private_pos;
    last_task.vole_pos = vole_pos;
    last_task.challenge_pos = and_pos;
    exec_tasks.write(last_task);
}

static void bge_execute_tasks(
    hls::stream<bge_exec_task_t>& exec_tasks,
    ap_uint<1> value0[BGE_BANKS][BGE_BANK_DEPTH],
    ap_uint<1> value1[BGE_BANKS][BGE_BANK_DEPTH],
    ap_uint<128> mask0[BGE_BANKS][BGE_BANK_DEPTH],
    ap_uint<128> mask1[BGE_BANKS][BGE_BANK_DEPTH],
    ap_uint<512>* d,
    ap_uint<32> d_cached_word_idx,
    ap_uint<512> d_cached_word,
    ap_uint<1> d_cached_valid,
    hls::stream<ge_acc_task_t>& issue_tasks
) {
    ap_uint<1> fwd_valid = 0;
    ap_uint<4> fwd_bank = 0;
    ap_uint<8> fwd_off = 0;
    ap_uint<1> fwd_value = 0;
    ap_uint<128> fwd_mask = 0;

    for (int step_i = 0; step_i < GE_SHA256_STEPS + 1; ++step_i) {
#pragma HLS pipeline II = 1
#pragma HLS loop_tripcount min = 135074 max = 135074 avg = 135074
        bge_exec_task_t task = exec_tasks.read();
        if (task.last) {
            ge_flush_seq_word(d, d_cached_word_idx, d_cached_word, d_cached_valid);

            ge_acc_task_t last_task;
            last_task.mx = 0;
            last_task.my = 0;
            last_task.a1 = 0;
            last_task.chi = 0;
            last_task.last = 1;
            last_task.private_pos = task.private_pos;
            last_task.vole_pos = task.vole_pos;
            last_task.challenge_pos = task.challenge_pos;
            issue_tasks.write(last_task);
            break;
        }

        ge_bank_cmd_t cmd = task.cmd;
        if (cmd.op == BGE_OP_XOR) {
            ap_uint<1> x = bge_read_value_fwd(value0, cmd.src0_bank, cmd.src0_off, fwd_valid, fwd_bank, fwd_off, fwd_value);
            ap_uint<1> y = bge_read_value_fwd(value1, cmd.src1_bank, cmd.src1_off, fwd_valid, fwd_bank, fwd_off, fwd_value);
            ap_uint<128> mx = bge_read_mask_fwd(mask0, cmd.src0_bank, cmd.src0_off, fwd_valid, fwd_bank, fwd_off, fwd_mask);
            ap_uint<128> my = bge_read_mask_fwd(mask1, cmd.src1_bank, cmd.src1_off, fwd_valid, fwd_bank, fwd_off, fwd_mask);
            ap_uint<1> out_value = x ^ y;
            ap_uint<128> out_mask = mx ^ my;
            bge_write_slot(value0, value1, mask0, mask1, cmd.dst_bank, cmd.dst_off, out_value, out_mask);
            fwd_valid = 1;
            fwd_bank = cmd.dst_bank;
            fwd_off = cmd.dst_off;
            fwd_value = out_value;
            fwd_mask = out_mask;
        } else if (cmd.op == BGE_OP_XORC) {
            ap_uint<1> x = bge_read_value_fwd(value0, cmd.src0_bank, cmd.src0_off, fwd_valid, fwd_bank, fwd_off, fwd_value);
            ap_uint<128> mx = bge_read_mask_fwd(mask0, cmd.src0_bank, cmd.src0_off, fwd_valid, fwd_bank, fwd_off, fwd_mask);
            ap_uint<1> out_value = x ^ cmd.constant;
            ap_uint<128> out_mask = mx;
            bge_write_slot(value0, value1, mask0, mask1, cmd.dst_bank, cmd.dst_off, out_value, out_mask);
            fwd_valid = 1;
            fwd_bank = cmd.dst_bank;
            fwd_off = cmd.dst_off;
            fwd_value = out_value;
            fwd_mask = out_mask;
        } else {
            ap_uint<1> x = bge_read_value_fwd(value0, cmd.src0_bank, cmd.src0_off, fwd_valid, fwd_bank, fwd_off, fwd_value);
            ap_uint<1> y = bge_read_value_fwd(value1, cmd.src1_bank, cmd.src1_off, fwd_valid, fwd_bank, fwd_off, fwd_value);
            ap_uint<128> mx = bge_read_mask_fwd(mask0, cmd.src0_bank, cmd.src0_off, fwd_valid, fwd_bank, fwd_off, fwd_mask);
            ap_uint<128> my = bge_read_mask_fwd(mask1, cmd.src1_bank, cmd.src1_off, fwd_valid, fwd_bank, fwd_off, fwd_mask);
            ap_uint<1> z = x & y;

            bge_write_slot(value0, value1, mask0, mask1, cmd.dst_bank, cmd.dst_off, z, task.v_mask);
            fwd_valid = 1;
            fwd_bank = cmd.dst_bank;
            fwd_off = cmd.dst_off;
            fwd_value = z;
            fwd_mask = task.v_mask;
            ge_store_seq_bit(d, task.vole_pos, z ^ task.u_bit, d_cached_word_idx, d_cached_word, d_cached_valid);

            ge_acc_task_t acc_task;
            acc_task.mx = mx;
            acc_task.my = my;
            acc_task.a1 = ge_select(y, mx) ^ ge_select(x, my) ^ task.v_mask;
            acc_task.chi = task.chi;
            acc_task.last = 0;
            acc_task.private_pos = 0;
            acc_task.vole_pos = 0;
            acc_task.challenge_pos = 0;
            issue_tasks.write(acc_task);
        }
    }
}

static void bge_issue_stage(
    const ge_bank_cmd_t* commands,
    int num_commands,
    int bank_depth,
    const ap_uint<512>* private_bits,
    int private_count,
    const ap_uint<512>* u,
    const ap_uint<512>* V,
    const ap_uint<128>* challenges,
    int ellhat_chunks,
    ap_uint<512>* d,
    hls::stream<ge_acc_task_t>& issue_tasks
) {
    ap_uint<512> u_word = 0;
    ap_uint<512> v_tile[GE_GF128_BITS];
#pragma HLS ARRAY_PARTITION variable = v_tile complete dim = 1

    ap_uint<32> d_cached_word_idx = 0;
    ap_uint<512> d_cached_word = 0;
    ap_uint<1> d_cached_valid = 0;

    static ap_uint<1> value0[BGE_BANKS][BGE_BANK_DEPTH];
    static ap_uint<1> value1[BGE_BANKS][BGE_BANK_DEPTH];
    static ap_uint<128> mask0[BGE_BANKS][BGE_BANK_DEPTH];
    static ap_uint<128> mask1[BGE_BANKS][BGE_BANK_DEPTH];
#pragma HLS ARRAY_PARTITION variable = value0 complete dim = 1
#pragma HLS ARRAY_PARTITION variable = value1 complete dim = 1
#pragma HLS ARRAY_PARTITION variable = mask0 complete dim = 1
#pragma HLS ARRAY_PARTITION variable = mask1 complete dim = 1

    (void)bank_depth;

    for (int b = 0; b < BGE_BANKS; ++b) {
        for (int o = 0; o < BGE_BANK_DEPTH; ++o) {
#pragma HLS pipeline II = 1
#pragma HLS loop_tripcount min = 128 max = 128 avg = 128
            value0[b][o] = 0;
            value1[b][o] = 0;
            mask0[b][o] = 0;
            mask1[b][o] = 0;
        }
    }

    ap_uint<32> private_pos = 0;
    ap_uint<32> vole_pos = 0;
    for (int base = 0; base < private_count; base += 512) {
#pragma HLS loop_tripcount min = 1 max = 2 avg = 2
        ap_uint<32> chunk = vole_pos >> 9;
        ge_load_vole_tile(u, V, ellhat_chunks, chunk, u_word, v_tile);
        int remain = private_count - base;
        int count = remain > 512 ? 512 : remain;
        for (int i = 0; i < 512; ++i) {
#pragma HLS pipeline II = 1
#pragma HLS loop_tripcount min = 256 max = 512 avg = 384
            if (i < count) {
                ap_uint<1> bit = private_bits[private_pos >> 9][private_pos & 511];
                ap_uint<1> u_bit;
                ap_uint<128> v_mask;
                ge_get_vole_pair_from_tile(u_word, v_tile, vole_pos.range(8, 0), u_bit, v_mask);

                ap_uint<32> logical_idx = base + i;
                ap_uint<4> bank = ap_uint<32>(logical_idx % BGE_BANKS);
                ap_uint<8> off = ap_uint<32>(logical_idx / BGE_BANKS);
                bge_write_slot(value0, value1, mask0, mask1, bank, off, bit, v_mask);
                ge_store_seq_bit(d, vole_pos, bit ^ u_bit, d_cached_word_idx, d_cached_word, d_cached_valid);
                private_pos++;
                vole_pos++;
            }
        }
    }

    hls::stream<bge_exec_task_t> exec_tasks;
#pragma HLS STREAM variable = exec_tasks depth = 64

    {
#pragma HLS DATAFLOW
        bge_prepare_exec_tasks(
            commands,
            num_commands,
            u,
            V,
            challenges,
            ellhat_chunks,
            private_pos,
            vole_pos,
            exec_tasks
        );
        bge_execute_tasks(
            exec_tasks,
            value0,
            value1,
            mask0,
            mask1,
            d,
            d_cached_word_idx,
            d_cached_word,
            d_cached_valid,
            issue_tasks
        );
    }
}

void banked_gate_eval(
    const ge_bank_cmd_t* commands,
    int num_commands,
    int bank_depth,
    const ap_uint<512>* private_bits,
    int private_count,
    const ap_uint<512>* u,
    const ap_uint<512>* V,
    const ap_uint<128>* challenges,
    int ellhat_chunks,
    ap_uint<512>* d,
    ge_accum_t* out
) {
#pragma HLS DATAFLOW
    hls::stream<ge_acc_task_t> acc_tasks[GE_ACC_LANES];
    hls::stream<ge_accum_t> lane_out[GE_ACC_LANES];
    hls::stream<ge_acc_task_t> issue_tasks;
#pragma HLS ARRAY_PARTITION variable = acc_tasks complete dim = 1
#pragma HLS ARRAY_PARTITION variable = lane_out complete dim = 1
#pragma HLS STREAM variable = acc_tasks depth = 64
#pragma HLS STREAM variable = lane_out depth = 2
#pragma HLS STREAM variable = issue_tasks depth = 64

    bge_issue_stage(
        commands,
        num_commands,
        bank_depth,
        private_bits,
        private_count,
        u,
        V,
        challenges,
        ellhat_chunks,
        d,
        issue_tasks
    );

    ge_dispatch_acc_tasks(issue_tasks, acc_tasks);

    for (int lane = 0; lane < GE_ACC_LANES; ++lane) {
#pragma HLS unroll
        ge_accumulate_lane(acc_tasks[lane], lane_out[lane]);
    }

    ge_reduce_lanes(lane_out, out);
}

void banked_gate_eval_latency_top(
    const ge_bank_cmd_t* commands,
    int num_commands,
    int bank_depth,
    const ap_uint<512>* private_bits,
    int private_count,
    const ap_uint<512>* u,
    const ap_uint<512>* V,
    const ap_uint<128>* challenges,
    int ellhat_chunks,
    ap_uint<512>* d,
    ge_accum_t* out
) {
#pragma HLS INTERFACE m_axi port = commands offset = slave bundle = gmem0 depth = 140000
#pragma HLS INTERFACE m_axi port = private_bits offset = slave bundle = gmem1 depth = 2
#pragma HLS INTERFACE m_axi port = u offset = slave bundle = gmem2 depth = 47
#pragma HLS INTERFACE m_axi port = V offset = slave bundle = gmem3 depth = 6016
#pragma HLS INTERFACE m_axi port = challenges offset = slave bundle = gmem4 depth = 25000
#pragma HLS INTERFACE m_axi port = d offset = slave bundle = gmem5 depth = 256
#pragma HLS INTERFACE m_axi port = out offset = slave bundle = gmem6 depth = 1
#pragma HLS INTERFACE s_axilite port = commands bundle = control
#pragma HLS INTERFACE s_axilite port = num_commands bundle = control
#pragma HLS INTERFACE s_axilite port = bank_depth bundle = control
#pragma HLS INTERFACE s_axilite port = private_bits bundle = control
#pragma HLS INTERFACE s_axilite port = private_count bundle = control
#pragma HLS INTERFACE s_axilite port = u bundle = control
#pragma HLS INTERFACE s_axilite port = V bundle = control
#pragma HLS INTERFACE s_axilite port = challenges bundle = control
#pragma HLS INTERFACE s_axilite port = ellhat_chunks bundle = control
#pragma HLS INTERFACE s_axilite port = d bundle = control
#pragma HLS INTERFACE s_axilite port = out bundle = control
#pragma HLS INTERFACE s_axilite port = return bundle = control

    banked_gate_eval(
        commands,
        num_commands,
        bank_depth,
        private_bits,
        private_count,
        u,
        V,
        challenges,
        ellhat_chunks,
        d,
        out
    );
}

static const int VGE_RF_PORTS = 2 * VGE_LANES;

struct vge_spill_t {
    ap_uint<22> slot;
    ap_uint<1> bit;
    ap_uint<128> mask;
    ap_uint<1> last;
};

struct vge_exec_task_t {
    vge_bundle_t bundle;
    ap_uint<1> u_bit;
    ap_uint<128> v_mask;
    ap_uint<128> chi;
    ap_uint<1> preload;
    ap_uint<1> no_d;
    ap_uint<1> pre_bit;
    ap_uint<2> pre_bank;
    ap_uint<VGE_ADDR_BITS> pre_addr;
    ap_uint<1> last;
    ap_uint<32> private_pos;
    ap_uint<32> vole_pos;
    ap_uint<32> challenge_pos;
};

struct vge_acc_mid_t {
    ap_uint<128> p;
    ap_uint<128> a1;
    ap_uint<128> chi;
    ap_uint<1> last;
    ap_uint<32> private_pos;
    ap_uint<32> vole_pos;
    ap_uint<32> challenge_pos;
};

static ap_uint<128> vge_gf128_mul_fast(ap_uint<128> a, ap_uint<128> b) {
#pragma HLS inline
    ap_uint<255> acc = 0;
    for (int i = 0; i < 128; ++i) {
#pragma HLS unroll
        if (b[i]) {
            acc ^= (ap_uint<255>(a) << i);
        }
    }
    ap_uint<128> lo = acc.range(127, 0);
    ap_uint<127> hi = acc.range(254, 128);
    ap_uint<134> t = 0;
    for (int j = 0; j < 127; ++j) {
#pragma HLS unroll
        if (hi[j]) {
            t ^= (ap_uint<134>(0x87) << j);
        }
    }
    ap_uint<128> r = lo ^ ap_uint<128>(t.range(127, 0));
    ap_uint<6> hi2 = t.range(133, 128);
    ap_uint<13> t2 = 0;
    for (int j = 0; j < 6; ++j) {
#pragma HLS unroll
        if (hi2[j]) {
            t2 ^= (ap_uint<13>(0x87) << j);
        }
    }
    return r ^ ap_uint<128>(t2);
}

static void vge_fetch_bundles(
    const vge_bundle_t* bundles,
    int num_bundles,
    hls::stream<vge_bundle_t>& bundle_stream
) {
    for (int bi = 0; bi < num_bundles; ++bi) {
#pragma HLS pipeline II = 1
#pragma HLS loop_tripcount min = 52239 max = 60000 avg = 52239
        bundle_stream.write(bundles[bi]);
    }
}

static const int VGE_CHI_RING = 16;
static void vge_gen_challenges(
    ap_uint<128> chi,
    int num_ands,
    int pass,
    hls::stream<ap_uint<128> >& chal_stream,
    hls::stream<ap_uint<128> >& chal_terms
) {
#pragma HLS allocation function instances = gf128_mul_shared limit = 1
    ap_uint<128> ring[VGE_CHI_RING];
#pragma HLS bind_storage variable = ring type = RAM_2P impl = LUTRAM
    ap_uint<128> cur = chi;
    for (int j = 0; j < VGE_CHI_RING; ++j) {
        ring[j] = cur;
        cur = gf128_mul_shared(cur, chi);
    }
    ap_uint<128> stride = ring[VGE_CHI_RING - 1];

    for (int i = 0; i < num_ands; ++i) {
#pragma HLS pipeline II = 1
#pragma HLS dependence variable = ring type = inter false
#pragma HLS loop_tripcount min = 22573 max = 25000 avg = 22573
        int slot = i & (VGE_CHI_RING - 1);
        ap_uint<128> v = ring[slot];
        if (pass >= 2) chal_terms.write(v);
        else           chal_stream.write(v);
        ring[slot] = gf128_mul_shared(v, stride);
    }
}

static void vge_terms(
    int pass,
    int num_ands,
    hls::stream<vge_acc_mid_t>& mid_in,
    hls::stream<ap_uint<128> >& chal_terms,
    ap_uint<512>* terms_io,
    hls::stream<vge_spill_t>& spill_in,
    hls::stream<vge_acc_mid_t>& mid_out
) {
    const int spill_base = num_ands + 2;
    static ap_uint<256> tbuf[VGE_TERM_CACHE];
#pragma HLS bind_storage variable = tbuf type = RAM_2P impl = URAM
    if (pass >= 2) {
        vge_acc_mid_t last_m = mid_in.read();
        for (int i = 0; i < num_ands; ++i) {
#pragma HLS pipeline II = 1
#pragma HLS loop_tripcount min = 1 max = 65536 avg = 22573
            ap_uint<256> w = (i < VGE_TERM_CACHE) ? tbuf[i]
                                                  : ap_uint<256>(terms_io[i].range(255, 0));
            vge_acc_mid_t m;
            m.p = w.range(127, 0); m.a1 = w.range(255, 128);
            m.chi = chal_terms.read(); m.last = 0;
            m.private_pos = 0; m.vole_pos = 0; m.challenge_pos = 0;
            mid_out.write(m);
        }
        mid_out.write(last_m);
    } else if (pass == 1) {
        int cnt = 0;
        ap_uint<1> mids_done = 0, spills_done = 0;
        for (;;) {
#pragma HLS pipeline II = 1
#pragma HLS loop_tripcount min = 1 max = 131072 avg = 22600
            if (mids_done && spills_done) break;
            ap_uint<1> wr = 0; ap_uint<32> waddr = 0; ap_uint<512> wdata = 0;
            vge_spill_t sp; vge_acc_mid_t m;
            if (!spills_done && spill_in.read_nb(sp)) {
                if (sp.last) spills_done = 1;
                else { wr = 1; waddr = ap_uint<32>(spill_base) + sp.slot;
                       wdata[128] = sp.bit; wdata.range(127, 0) = sp.mask; }
            } else if (!mids_done && mid_in.read_nb(m)) {
                if (m.last) { mid_out.write(m); mids_done = 1; }
                else {
                    ap_uint<256> w; w.range(127, 0) = m.p; w.range(255, 128) = m.a1;
                    if (cnt < VGE_TERM_CACHE) tbuf[cnt] = w;
                    else { wr = 1; waddr = ap_uint<32>(cnt); wdata.range(255, 0) = w; }
                    cnt++;
                }
            }
            if (wr) terms_io[waddr] = wdata;
        }
    } else {
        for (;;) {
#pragma HLS pipeline II = 1
#pragma HLS loop_tripcount min = 1 max = 65537 avg = 22574
            vge_acc_mid_t m = mid_in.read();
            mid_out.write(m);
            if (m.last) break;
        }
    }
    if (pass != 1) {
        for (;;) {
#pragma HLS pipeline II = 1
#pragma HLS loop_tripcount min = 1 max = 2 avg = 1
            vge_spill_t sp = spill_in.read();
            if (sp.last) break;
        }
    }
}

static void vge_get_vole_lifted(ap_uint<512> u_word,
                                ap_uint<512> v_tile[GE_GF128_BITS],
                                ap_uint<9> bit_idx,
                                ap_uint<1>& u_bit, ap_uint<128>& v_mask,
                                ap_uint<1> verify, ap_uint<128> delta) {
#pragma HLS inline
    ap_uint<128> raw;
    ge_get_vole_pair_from_tile(u_word, v_tile, bit_idx, u_bit, raw);
    v_mask = lift_f128b(raw) ^ ((verify & u_bit) ? delta : ap_uint<128>(0));
}

static void vge_attach(

    hls::stream<vge_bundle_t>& bundle_stream,
    hls::stream<ap_uint<128> >& chal_stream,
    int num_bundles,
    const ap_uint<512>* private_bits,
    int private_count,
    const ap_uint<512>* u,
    const ap_uint<512>* V,
    int ellhat_chunks,
    const ap_uint<512>* spill,
    int num_ands_spill_base,
    hls::stream<vge_exec_task_t>& exec_tasks,
    hls::stream<ap_uint<129> >& fill_payload
,
    ap_uint<1> verify, ap_uint<128> delta) {
    ap_uint<512> u_word = 0;
    ap_uint<512> v_tile[GE_GF128_BITS];
#pragma HLS ARRAY_PARTITION variable = v_tile complete dim = 1

    ap_uint<32> vole_pos = 0;
    ap_uint<32> and_pos = 0;
    ap_uint<33> vg_loaded = ~ap_uint<33>(0);

#ifndef __SYNTHESIS__
    unsigned long long dbg_preload_bits = 0;
    unsigned long long dbg_tile_loads = 0;
    unsigned long long dbg_bundles = 0;
    unsigned long long dbg_and_bundles = 0;
#endif

    for (int base = 0; base < private_count; base += 512) {
#pragma HLS loop_tripcount min = 1 max = 2 avg = 2
        ap_uint<32> chunk = vole_pos >> 9;
        if (vg_loaded != ap_uint<33>(chunk)) {
            ge_load_vole_tile(u, V, ellhat_chunks, chunk, u_word, v_tile);
            vg_loaded = chunk;
        }
#ifndef __SYNTHESIS__
        dbg_tile_loads++;
#endif
        int remain = private_count - base;
        int count = remain > 512 ? 512 : remain;
        for (int i = 0; i < 512; ++i) {
#pragma HLS pipeline II = 1
#pragma HLS loop_tripcount min = 256 max = 512 avg = 384
            if (i < count) {
                ap_uint<32> idx = ap_uint<32>(base + i);
                vge_exec_task_t t;
                t.bundle = 0;
                t.chi = 0;
                t.preload = 1;
                t.no_d = 0;
                t.pre_bit = private_bits[idx >> 9][idx & 511];
                t.pre_bank = ap_uint<2>(idx % VGE_LANES);
                t.pre_addr = ap_uint<VGE_ADDR_BITS>(idx / VGE_LANES);
                vge_get_vole_lifted(u_word, v_tile, vole_pos.range(8, 0),
                                    t.u_bit, t.v_mask, verify, delta);
                t.last = 0;
                t.private_pos = 0;
                t.vole_pos = 0;
                t.challenge_pos = 0;
                exec_tasks.write(t);
                vole_pos++;
#ifndef __SYNTHESIS__
                dbg_preload_bits++;
#endif
            }
        }
    }

    int bi = 0;
    vge_bundle_t held = 0;
    ap_uint<1> held_valid = 0;
    ap_uint<1> held_filled = 0;
    ap_uint<1> held_ploaded = 0;
    ap_uint<32> ppos = 0;
    ap_uint<512> pl_word = 0;
    ap_uint<33> pl_word_idx = ~ap_uint<33>(0);
    ap_uint<129> fill_w = 0;
    ap_uint<2>   fill_bank = 0;
    ap_uint<VGE_ADDR_BITS> fill_addr = 0;
    ap_uint<1>   fill_pend = 0;
    for (;;) {
#pragma HLS loop_tripcount min = 1 max = 128 avg = 47
        if (bi >= num_bundles) {
            break;
        }
        ap_uint<32> active_chunk = vole_pos >> 9;
        if (vg_loaded != ap_uint<33>(active_chunk)) {
            ge_load_vole_tile(u, V, ellhat_chunks, active_chunk, u_word, v_tile);
            vg_loaded = active_chunk;
#ifndef __SYNTHESIS__
            dbg_tile_loads++;
#endif
        }

        for (;;) {
#pragma HLS pipeline II = 1
#pragma HLS loop_tripcount min = 1 max = 65536 avg = 1200
            if (bi >= num_bundles) {
                break;
            }
            if (!held_valid) {
                held = bundle_stream.read();
                held_valid = 1;
                held_filled = 0;
                held_ploaded = 0;
            }
            vge_bundle_t bu = held;
            if (!held_filled) {
                ap_uint<1> hf = 0; ap_uint<2> f_bank = 0;
                vge_lane_dec_t f_dec = vge_decode_lane(bu, 0);
                for (int lane = 0; lane < VGE_LANES; ++lane) {
#pragma HLS unroll
                    vge_lane_dec_t dl = vge_decode_lane(bu, lane);
                    if (dl.ext && dl.op == VGE_XOP_FILL) { hf = 1; f_bank = ap_uint<2>(lane); f_dec = dl; }
                }
                held_filled = 1;
                if (hf) {
                    ap_uint<22> slot = (ap_uint<22>(f_dec.s0_addr) << 11) | f_dec.s1_addr;
                    fill_w    = spill[num_ands_spill_base + (int)slot].range(128, 0);
                    fill_bank = f_bank;
                    fill_addr = f_dec.dst_addr;
                    fill_pend = 1;
                    continue;
                }
            }
            if (fill_pend) {
                fill_payload.write(fill_w);
                vge_exec_task_t tf;
                tf.bundle = 0; tf.u_bit = 0; tf.v_mask = 0; tf.chi = 0;
                tf.preload = 1; tf.no_d = 1;
                tf.pre_bit = 0; tf.pre_bank = fill_bank; tf.pre_addr = fill_addr;
                tf.last = 0; tf.private_pos = 0; tf.vole_pos = 0; tf.challenge_pos = 0;
                exec_tasks.write(tf);
                fill_pend = 0;
                continue;
            }
            if (!held_ploaded) {
                ap_uint<1> hp = 0; ap_uint<2> p_bank = 0; ap_uint<VGE_ADDR_BITS> p_addr = 0;
                for (int lane = 0; lane < VGE_LANES; ++lane) {
#pragma HLS unroll
                    vge_lane_dec_t dl = vge_decode_lane(bu, lane);
                    if (dl.ext && dl.op == VGE_XOP_PLOAD) { hp = 1; p_bank = ap_uint<2>(lane); p_addr = dl.dst_addr; }
                }
                if (hp) {
                    if ((vole_pos >> 9) != active_chunk) {
                        break;
                    }
                    if (pl_word_idx != ap_uint<33>(ppos >> 9)) {
                        pl_word = private_bits[ppos >> 9];
                        pl_word_idx = ap_uint<33>(ppos >> 9);
                        continue;
                    }
                    vge_exec_task_t tp;
                    tp.bundle = 0; tp.chi = 0;
                    tp.preload = 1; tp.no_d = 0;
                    tp.pre_bit = pl_word[ppos.range(8, 0)];
                    tp.pre_bank = p_bank; tp.pre_addr = p_addr;
                    vge_get_vole_lifted(u_word, v_tile, vole_pos.range(8, 0),
                                        tp.u_bit, tp.v_mask, verify, delta);
                    tp.last = 0; tp.private_pos = 0; tp.vole_pos = 0; tp.challenge_pos = 0;
                    exec_tasks.write(tp);
                    vole_pos++;
                    ppos++;
                    held_ploaded = 1;
                    continue;
                }
                held_ploaded = 1;
            }
            vge_lane_dec_t and_lane = vge_decode_lane(bu, VGE_AND_LANE);

            vge_exec_task_t t;
            t.bundle = bu;
            t.u_bit = 0;
            t.v_mask = 0;
            t.chi = 0;
            t.preload = 0;
            t.no_d = 0;
            t.pre_bit = 0;
            t.pre_bank = 0;
            t.pre_addr = 0;
            t.last = 0;
            t.private_pos = 0;
            t.vole_pos = 0;
            t.challenge_pos = 0;

            if (!and_lane.ext && and_lane.op == VGE_OP_AND) {
                if ((vole_pos >> 9) != active_chunk) {
                    break;
                }
                vge_get_vole_lifted(u_word, v_tile, vole_pos.range(8, 0),
                                    t.u_bit, t.v_mask, verify, delta);
                t.chi = chal_stream.read();
                vole_pos++;
                and_pos++;
#ifndef __SYNTHESIS__
                dbg_and_bundles++;
#endif
            }

            exec_tasks.write(t);
            held_valid = 0;
            bi++;
#ifndef __SYNTHESIS__
            dbg_bundles++;
#endif
        }
    }

#ifndef __SYNTHESIS__
    {
        const unsigned long long TILE_LAT = 139;
        const unsigned long long ATTACH_II = 1;
        const unsigned long long EXEC_FILL = 8;
        const unsigned long long ACC_FILL = 8;

        const unsigned long long attach_cycles =
            dbg_preload_bits + dbg_tile_loads * TILE_LAT + dbg_bundles * ATTACH_II;
        const unsigned long long execute_cycles =
            dbg_preload_bits + dbg_bundles + 1 + EXEC_FILL;
        const unsigned long long acc_cycles = dbg_and_bundles + 1 + ACC_FILL;

        unsigned long long total = attach_cycles;
        if (execute_cycles > total) total = execute_cycles;
        if (acc_cycles > total) total = acc_cycles;

        std::cout << "[VLIW estimate] preload_bits=" << dbg_preload_bits
                  << " bundles=" << dbg_bundles
                  << " and_bundles=" << dbg_and_bundles
                  << " tile_loads=" << dbg_tile_loads << std::endl;
        std::cout << "[VLIW estimate] attach_cycles=" << attach_cycles
                  << " execute_cycles=" << execute_cycles
                  << " acc_cycles=" << acc_cycles << std::endl;
        std::cout << "[VLIW estimate] total=" << total
                  << " (" << (double)total * 0.00001 << " ms @10ns)"
                  << std::endl;
    }
#endif

    vge_exec_task_t last_task;
    last_task.bundle = 0;
    last_task.u_bit = 0;
    last_task.v_mask = 0;
    last_task.chi = 0;
    last_task.preload = 0;
    last_task.no_d = 0;
    last_task.pre_bit = 0;
    last_task.pre_bank = 0;
    last_task.pre_addr = 0;
    last_task.last = 1;
    last_task.private_pos = ap_uint<32>(private_count) + ppos;
    last_task.vole_pos = vole_pos;
    last_task.challenge_pos = and_pos;
    exec_tasks.write(last_task);
}

static void vge_rf_read(
    ap_uint<1> rf_value[VGE_LANES][VGE_RF_PORTS][VGE_BANK_DEPTH],
    ap_uint<128> rf_mask[VGE_LANES][VGE_RF_PORTS][VGE_BANK_DEPTH],
    ap_uint<1> fwd_valid[VGE_FWD_DEPTH][VGE_LANES],
    ap_uint<VGE_ADDR_BITS> fwd_addr[VGE_FWD_DEPTH][VGE_LANES],
    ap_uint<1> fwd_value[VGE_FWD_DEPTH][VGE_LANES],
    ap_uint<128> fwd_mask[VGE_FWD_DEPTH][VGE_LANES],
    int port,
    ap_uint<2> bank,
    ap_uint<VGE_ADDR_BITS> addr,
    ap_uint<1>& value,
    ap_uint<128>& mask
) {
#pragma HLS inline
    ap_uint<1> v = rf_value[bank][port][addr];
    ap_uint<128> m = rf_mask[bank][port][addr];
    for (int dpt = VGE_FWD_DEPTH - 1; dpt >= 0; --dpt) {
#pragma HLS unroll
        if (fwd_valid[dpt][bank] && fwd_addr[dpt][bank] == addr) {
            v = fwd_value[dpt][bank];
            m = fwd_mask[dpt][bank];
        }
    }
    value = v;
    mask = m;
}

static void vge_execute(
    hls::stream<vge_exec_task_t>& exec_tasks,
    hls::stream<ap_uint<129> >& fill_payload,
    ap_uint<512>* d,
    hls::stream<ge_acc_task_t>& acc_tasks,
    hls::stream<vge_spill_t>& spill_out,
    ap_uint<1> verify,
    ap_uint<128> delta
) {
    static ap_uint<1> rf_value[VGE_LANES][VGE_RF_PORTS][VGE_BANK_DEPTH];
    static ap_uint<128> rf_mask[VGE_LANES][VGE_RF_PORTS][VGE_BANK_DEPTH];
#pragma HLS ARRAY_PARTITION variable = rf_value complete dim = 1
#pragma HLS ARRAY_PARTITION variable = rf_value complete dim = 2
#pragma HLS ARRAY_PARTITION variable = rf_mask complete dim = 1
#pragma HLS ARRAY_PARTITION variable = rf_mask complete dim = 2
#pragma HLS BIND_STORAGE variable = rf_value type = RAM_S2P impl = LUTRAM
#pragma HLS BIND_STORAGE variable = rf_mask type = RAM_S2P impl = URAM

    ap_uint<1> fwd_valid[VGE_FWD_DEPTH][VGE_LANES];
    ap_uint<VGE_ADDR_BITS> fwd_addr[VGE_FWD_DEPTH][VGE_LANES];
    ap_uint<1> fwd_value[VGE_FWD_DEPTH][VGE_LANES];
    ap_uint<128> fwd_mask[VGE_FWD_DEPTH][VGE_LANES];
#pragma HLS ARRAY_PARTITION variable = fwd_valid complete dim = 0
#pragma HLS ARRAY_PARTITION variable = fwd_addr complete dim = 0
#pragma HLS ARRAY_PARTITION variable = fwd_value complete dim = 0
#pragma HLS ARRAY_PARTITION variable = fwd_mask complete dim = 0

    for (int dpt = 0; dpt < VGE_FWD_DEPTH; ++dpt) {
#pragma HLS unroll
        for (int b = 0; b < VGE_LANES; ++b) {
#pragma HLS unroll
            fwd_valid[dpt][b] = 0;
            fwd_addr[dpt][b] = 0;
            fwd_value[dpt][b] = 0;
            fwd_mask[dpt][b] = 0;
        }
    }

    ap_uint<32> d_cached_word_idx = 0;
    ap_uint<512> d_cached_word = 0;
    ap_uint<1> d_cached_valid = 0;
    ap_uint<32> d_pos = 0;

    for (;;) {
#pragma HLS pipeline II = 1
#pragma HLS dependence variable = rf_value inter false
#pragma HLS dependence variable = rf_mask inter false
#pragma HLS loop_tripcount min = 53000 max = 73729 avg = 53500
        vge_exec_task_t t = exec_tasks.read();
        if (t.last) {
            vge_spill_t sl; sl.slot = 0; sl.bit = 0; sl.mask = 0; sl.last = 1;
            spill_out.write(sl);
            ge_flush_seq_word(d, d_cached_word_idx, d_cached_word, d_cached_valid);
            ge_acc_task_t last_acc;
            last_acc.mx = 0;
            last_acc.my = 0;
            last_acc.a1 = 0;
            last_acc.chi = 0;
            last_acc.last = 1;
            last_acc.private_pos = t.private_pos;
            last_acc.vole_pos = t.vole_pos;
            last_acc.challenge_pos = t.challenge_pos;
            acc_tasks.write(last_acc);
            break;
        }

        ap_uint<1> sp_valid = 0;
        vge_spill_t sp_mux; sp_mux.slot = 0; sp_mux.bit = 0; sp_mux.mask = 0; sp_mux.last = 0;
        ap_uint<1> wr_en[VGE_LANES];
        ap_uint<VGE_ADDR_BITS> wr_addr[VGE_LANES];
        ap_uint<1> wr_value[VGE_LANES];
        ap_uint<128> wr_mask[VGE_LANES];
#pragma HLS ARRAY_PARTITION variable = wr_en complete
#pragma HLS ARRAY_PARTITION variable = wr_addr complete
#pragma HLS ARRAY_PARTITION variable = wr_value complete
#pragma HLS ARRAY_PARTITION variable = wr_mask complete
        for (int b = 0; b < VGE_LANES; ++b) {
#pragma HLS unroll
            wr_en[b] = 0;
            wr_addr[b] = 0;
            wr_value[b] = 0;
            wr_mask[b] = 0;
        }

        if (t.preload) {
            ap_uint<129> fw = t.no_d ? fill_payload.read() : ap_uint<129>(0);
            wr_en[t.pre_bank] = 1;
            wr_addr[t.pre_bank] = t.pre_addr;
            wr_value[t.pre_bank] = t.no_d ? ap_uint<1>(fw[128]) : t.pre_bit;
            wr_mask[t.pre_bank] = t.no_d ? fw.range(127, 0) : t.v_mask;
            if (!t.no_d) {
                ge_store_seq_bit(d, d_pos, t.pre_bit ^ t.u_bit,
                                 d_cached_word_idx, d_cached_word, d_cached_valid);
                d_pos++;
            }
        } else {
            for (int lane = 0; lane < VGE_LANES - 1; ++lane) {
#pragma HLS unroll
                vge_lane_dec_t dec = vge_decode_lane(t.bundle, lane);
                if (dec.ext && (dec.op == VGE_XOP_FILL || dec.op == VGE_XOP_PLOAD)) {
                    continue;
                }
                if (!dec.ext && dec.op == VGE_OP_NOP) {
                    continue;
                }
                ap_uint<1> x, y;
                ap_uint<128> mx, my;
                vge_rf_read(rf_value, rf_mask, fwd_valid, fwd_addr, fwd_value, fwd_mask,
                            2 * lane, dec.s0_bank, dec.s0_addr, x, mx);
                if (dec.ext) {
                    sp_valid = 1;
                    sp_mux.slot = (ap_uint<22>(dec.s1_addr) << 11) | dec.dst_addr;
                    sp_mux.bit = x; sp_mux.mask = mx;
                    continue;
                }
                vge_rf_read(rf_value, rf_mask, fwd_valid, fwd_addr, fwd_value, fwd_mask,
                            2 * lane + 1, dec.s1_bank, dec.s1_addr, y, my);
                ap_uint<1> z = (dec.op == VGE_OP_XORC)
                                 ? (verify ? x : ap_uint<1>(x ^ dec.constant))
                                 : ap_uint<1>(x ^ y);
                ap_uint<128> mz = (dec.op == VGE_OP_XORC)
                                 ? (verify ? ap_uint<128>(mx ^ (dec.constant ? delta : ap_uint<128>(0))) : mx)
                                 : (mx ^ my);
                wr_en[lane] = 1;
                wr_addr[lane] = dec.dst_addr;
                wr_value[lane] = z;
                wr_mask[lane] = mz;
            }

            {
                vge_lane_dec_t dec = vge_decode_lane(t.bundle, VGE_AND_LANE);
                if ((dec.ext && dec.op == VGE_XOP_SPILL) ||
                    (!dec.ext && dec.op != VGE_OP_NOP)) {
                    ap_uint<1> x, y;
                    ap_uint<128> mx, my;
                    vge_rf_read(rf_value, rf_mask, fwd_valid, fwd_addr, fwd_value, fwd_mask,
                                2 * VGE_AND_LANE, dec.s0_bank, dec.s0_addr, x, mx);
                    if (dec.ext) {
                        sp_valid = 1;
                        sp_mux.slot = (ap_uint<22>(dec.s1_addr) << 11) | dec.dst_addr;
                        sp_mux.bit = x; sp_mux.mask = mx;
                    } else {
                    vge_rf_read(rf_value, rf_mask, fwd_valid, fwd_addr, fwd_value, fwd_mask,
                                2 * VGE_AND_LANE + 1, dec.s1_bank, dec.s1_addr, y, my);

                    ap_uint<1> z;
                    ap_uint<128> mz;
                    if (dec.op == VGE_OP_AND) {
                        z = x & y;
                        mz = t.v_mask;
                        ge_store_seq_bit(d, d_pos, z ^ t.u_bit,
                                         d_cached_word_idx, d_cached_word, d_cached_valid);
                        d_pos++;

                        ge_acc_task_t acc;
                        acc.mx = mx;
                        acc.my = my;
                        acc.a1 = ge_select(y, mx) ^ ge_select(x, my) ^ t.v_mask;
                        acc.chi = t.chi;
                        acc.last = 0;
                        acc.private_pos = 0;
                        acc.vole_pos = 0;
                        acc.challenge_pos = 0;
                        acc_tasks.write(acc);
                    } else if (dec.op == VGE_OP_XORC) {
                        z  = verify ? x : ap_uint<1>(x ^ dec.constant);
                        mz = verify ? ap_uint<128>(mx ^ (dec.constant ? delta : ap_uint<128>(0))) : mx;
                    } else {
                        z = x ^ y;
                        mz = mx ^ my;
                    }
                    wr_en[VGE_AND_LANE] = 1;
                    wr_addr[VGE_AND_LANE] = dec.dst_addr;
                    wr_value[VGE_AND_LANE] = z;
                    wr_mask[VGE_AND_LANE] = mz;
                    }
                }
            }
        }

        if (sp_valid) spill_out.write(sp_mux);

        for (int dpt = VGE_FWD_DEPTH - 1; dpt > 0; --dpt) {
#pragma HLS unroll
            for (int b = 0; b < VGE_LANES; ++b) {
#pragma HLS unroll
                fwd_valid[dpt][b] = fwd_valid[dpt - 1][b];
                fwd_addr[dpt][b] = fwd_addr[dpt - 1][b];
                fwd_value[dpt][b] = fwd_value[dpt - 1][b];
                fwd_mask[dpt][b] = fwd_mask[dpt - 1][b];
            }
        }
        for (int b = 0; b < VGE_LANES; ++b) {
#pragma HLS unroll
            fwd_valid[0][b] = wr_en[b];
            fwd_addr[0][b] = wr_addr[b];
            fwd_value[0][b] = wr_value[b];
            fwd_mask[0][b] = wr_mask[b];
        }

        for (int b = 0; b < VGE_LANES; ++b) {
#pragma HLS unroll
            if (wr_en[b]) {
                for (int c = 0; c < VGE_RF_PORTS; ++c) {
#pragma HLS unroll
                    rf_value[b][c][wr_addr[b]] = wr_value[b];
                    rf_mask[b][c][wr_addr[b]] = wr_mask[b];
                }
            }
        }
    }
}

static void vge_acc_stage1(
    hls::stream<ge_acc_task_t>& acc_tasks,
    hls::stream<vge_acc_mid_t>& acc_mid
) {
#pragma HLS allocation function instances = gf128_mul_shared limit = 1
    for (;;) {
#pragma HLS pipeline II = 1
#pragma HLS loop_tripcount min = 1 max = 65537 avg = 22574
        ge_acc_task_t t = acc_tasks.read();
        vge_acc_mid_t m;
        m.chi = t.chi;
        m.last = t.last;
        m.private_pos = t.private_pos;
        m.vole_pos = t.vole_pos;
        m.challenge_pos = t.challenge_pos;
        if (t.last) {
            m.p = 0; m.a1 = 0;
            acc_mid.write(m);
            break;
        }
        m.p  = gf128_mul_shared(t.mx, t.my);
        m.a1 = t.a1;
        acc_mid.write(m);
    }
}

static void vge_acc_stage2(
    hls::stream<vge_acc_mid_t>& acc_mid,
    ge_accum_t* out
) {
#pragma HLS allocation function instances = gf128_mul_shared limit = 2
    ge_accum_t result;
    result.a0_tilde = 0;
    result.a1_tilde = 0;
    result.private_pos = 0;
    result.vole_pos = 0;
    result.challenge_pos = 0;

    for (;;) {
#pragma HLS pipeline II = 1
#pragma HLS loop_tripcount min = 1 max = 65537 avg = 22574
        vge_acc_mid_t m = acc_mid.read();
        if (m.last) {
            result.private_pos = m.private_pos;
            result.vole_pos = m.vole_pos;
            result.challenge_pos = m.challenge_pos;
            break;
        }
        result.a0_tilde ^= gf128_mul_shared(m.chi, m.p);
        result.a1_tilde ^= gf128_mul_shared(m.chi, m.a1);
    }
    out[0] = result;
}

static void vge_body(
    const vge_bundle_t* bundles, int num_bundles, int num_ands,
    const ap_uint<512>* private_bits, int private_count,
    const ap_uint<512>* u, const ap_uint<512>* V, ap_uint<128> chi,
    int ellhat_chunks, ap_uint<512>* d, ap_uint<512>* terms,
    const ap_uint<512>* spill,
    ge_accum_t* out, int pass, ap_uint<1> verify, ap_uint<128> delta);

void vliw_gate_eval(
    const vge_bundle_t* bundles,
    int num_bundles,
    int num_ands,
    const ap_uint<512>* private_bits,
    int private_count,
    const ap_uint<512>* u,
    const ap_uint<512>* V,
    ap_uint<128> chi,
    int ellhat_chunks,
    ap_uint<512>* d,
    ap_uint<512>* terms,
    ge_accum_t* out,
    int pass,
    volatile ap_uint<512>* fsdb,
    ap_uint<512>* mst,
    ap_uint<512>* vt0p,
    ap_uint<512>* vt1p,
    ap_uint<512>* utp,
    ap_uint<512>* d2,
    ap_uint<32> epoch,
    const ap_uint<512>* spill
) {
#pragma HLS INTERFACE m_axi port = bundles offset = slave bundle = gmem0 depth = 131072
#pragma HLS INTERFACE m_axi port = private_bits offset = slave bundle = gmem1 depth = 2
#pragma HLS INTERFACE m_axi port = u offset = slave bundle = gmem2 depth = 256
#pragma HLS INTERFACE m_axi port = V offset = slave bundle = gmem3 depth = 32768
#pragma HLS INTERFACE m_axi port = d offset = slave bundle = gmem4 depth = 256
#pragma HLS INTERFACE m_axi port = terms offset = slave bundle = gmem6 depth = 65538
#pragma HLS INTERFACE m_axi port = out offset = slave bundle = gmem5 depth = 1
#pragma HLS INTERFACE s_axilite port = bundles bundle = control
#pragma HLS INTERFACE s_axilite port = num_bundles bundle = control
#pragma HLS INTERFACE s_axilite port = num_ands bundle = control
#pragma HLS INTERFACE s_axilite port = private_bits bundle = control
#pragma HLS INTERFACE s_axilite port = private_count bundle = control
#pragma HLS INTERFACE s_axilite port = u bundle = control
#pragma HLS INTERFACE s_axilite port = V bundle = control
#pragma HLS INTERFACE s_axilite port = chi bundle = control
#pragma HLS INTERFACE s_axilite port = ellhat_chunks bundle = control
#pragma HLS INTERFACE s_axilite port = d bundle = control
#pragma HLS INTERFACE s_axilite port = terms bundle = control
#pragma HLS INTERFACE s_axilite port = out bundle = control
#pragma HLS INTERFACE m_axi port = fsdb offset = slave bundle = gmem7 depth = 2   max_read_burst_length=64 max_write_burst_length=64 num_read_outstanding=8 num_write_outstanding=8 latency=64
#pragma HLS INTERFACE m_axi port = mst  offset = slave bundle = gmem7 depth = 4   max_read_burst_length=64 max_write_burst_length=64 num_read_outstanding=8 num_write_outstanding=8 latency=64
#pragma HLS INTERFACE m_axi port = vt0p offset = slave bundle = gmem7 depth = 18  max_read_burst_length=64 max_write_burst_length=64 num_read_outstanding=8 num_write_outstanding=8 latency=64
#pragma HLS INTERFACE m_axi port = vt1p offset = slave bundle = gmem7 depth = 18  max_read_burst_length=64 max_write_burst_length=64 num_read_outstanding=8 num_write_outstanding=8 latency=64
#pragma HLS INTERFACE m_axi port = utp  offset = slave bundle = gmem7 depth = 3   max_read_burst_length=64 max_write_burst_length=64 num_read_outstanding=8 num_write_outstanding=8 latency=64
#pragma HLS INTERFACE m_axi port = d2   offset = slave bundle = gmem7 depth = 256  max_read_burst_length=64 max_write_burst_length=64 num_read_outstanding=8 num_write_outstanding=8 latency=64
#pragma HLS INTERFACE s_axilite port = fsdb bundle = control
#pragma HLS INTERFACE s_axilite port = mst bundle = control
#pragma HLS INTERFACE s_axilite port = vt0p bundle = control
#pragma HLS INTERFACE s_axilite port = vt1p bundle = control
#pragma HLS INTERFACE s_axilite port = utp bundle = control
#pragma HLS INTERFACE s_axilite port = d2 bundle = control
#pragma HLS INTERFACE s_axilite port = epoch bundle = control
#pragma HLS INTERFACE m_axi port = spill offset = slave bundle = gmem1 depth = 65538
#pragma HLS INTERFACE s_axilite port = spill bundle = control
#pragma HLS INTERFACE s_axilite port = pass bundle = control
#pragma HLS INTERFACE s_axilite port = return bundle = control
    ap_uint<128> chi_eff = chi;
    int pass_eff = pass;
    if (pass == 3) pass_eff = 2;
    (void)fsdb; (void)mst; (void)vt0p; (void)vt1p; (void)utp; (void)d2; (void)epoch;

    ap_uint<1>   verify = (pass == 4) || (pass == 5);
    ap_uint<128> delta  = chi;
    if (pass == 4) pass_eff = 1;
    if (pass == 5) pass_eff = 2;
    vge_body(bundles, num_bundles, num_ands, private_bits, private_count,
             u, V, chi_eff, ellhat_chunks, d, terms, spill, out, pass_eff, verify, delta);
}

static void vge_body(
    const vge_bundle_t* bundles, int num_bundles, int num_ands,
    const ap_uint<512>* private_bits, int private_count,
    const ap_uint<512>* u, const ap_uint<512>* V, ap_uint<128> chi,
    int ellhat_chunks, ap_uint<512>* d, ap_uint<512>* terms,
    const ap_uint<512>* spill,
    ge_accum_t* out, int pass, ap_uint<1> verify, ap_uint<128> delta) {
#pragma HLS inline off
#pragma HLS DATAFLOW
    hls::stream<vge_bundle_t, 256>   bundle_stream;
    hls::stream<ap_uint<128>, 64>    chal_stream;
    hls::stream<ap_uint<128>, 64>    chal_terms;
    hls::stream<ap_uint<129>, 8>     fill_payload;
    hls::stream<vge_exec_task_t, 64> exec_tasks;
    hls::stream<ge_acc_task_t, 64>   acc_tasks;
    hls::stream<vge_spill_t, 16>     spill_str;
    hls::stream<vge_acc_mid_t, 16>   acc_mid;
    hls::stream<vge_acc_mid_t, 16>   acc_mid2;

    vge_fetch_bundles(bundles, num_bundles, bundle_stream);
    vge_gen_challenges(chi, num_ands, pass, chal_stream, chal_terms);
    vge_attach(bundle_stream, chal_stream, num_bundles, private_bits, private_count,
               u, V, ellhat_chunks, spill, num_ands + 2, exec_tasks, fill_payload, verify, delta);
    vge_execute(exec_tasks, fill_payload, d, acc_tasks, spill_str, verify, delta);
    vge_acc_stage1(acc_tasks, acc_mid);
    vge_terms(pass, num_ands, acc_mid, chal_terms, terms, spill_str, acc_mid2);
    vge_acc_stage2(acc_mid2, out);
}

void vliw_gate_eval_latency_top(
    const vge_bundle_t* bundles,
    int num_bundles,
    int num_ands,
    const ap_uint<512>* private_bits,
    int private_count,
    const ap_uint<512>* u,
    const ap_uint<512>* V,
    ap_uint<128> chi,
    int ellhat_chunks,
    ap_uint<512>* d,
    ge_accum_t* out
) {
#pragma HLS INTERFACE m_axi port = bundles offset = slave bundle = gmem0 depth = 131072
#pragma HLS INTERFACE m_axi port = private_bits offset = slave bundle = gmem1 depth = 2
#pragma HLS INTERFACE m_axi port = u offset = slave bundle = gmem2 depth = 256
#pragma HLS INTERFACE m_axi port = V offset = slave bundle = gmem3 depth = 32768
#pragma HLS INTERFACE m_axi port = d offset = slave bundle = gmem5 depth = 256
#pragma HLS INTERFACE m_axi port = out offset = slave bundle = gmem6 depth = 1
#pragma HLS INTERFACE s_axilite port = bundles bundle = control
#pragma HLS INTERFACE s_axilite port = num_bundles bundle = control
#pragma HLS INTERFACE s_axilite port = num_ands bundle = control
#pragma HLS INTERFACE s_axilite port = private_bits bundle = control
#pragma HLS INTERFACE s_axilite port = private_count bundle = control
#pragma HLS INTERFACE s_axilite port = u bundle = control
#pragma HLS INTERFACE s_axilite port = V bundle = control
#pragma HLS INTERFACE s_axilite port = chi bundle = control
#pragma HLS INTERFACE s_axilite port = ellhat_chunks bundle = control
#pragma HLS INTERFACE s_axilite port = d bundle = control
#pragma HLS INTERFACE s_axilite port = out bundle = control
#pragma HLS INTERFACE s_axilite port = return bundle = control

    vliw_gate_eval(bundles, num_bundles, num_ands, private_bits, private_count,
                   u, V, chi, ellhat_chunks, d, d, out, 0,
                   d, d, d, d, d, d, ap_uint<32>(0), d);
}
