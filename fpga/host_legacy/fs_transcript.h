// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The VOLE-ocity Authors
#ifndef FS_TRANSCRIPT_H
#define FS_TRANSCRIPT_H
#include <cstdint>
#include <cstddef>

void shake128_dom(const uint8_t* in, size_t inlen, uint8_t domain,
                  uint8_t* out, size_t outlen);
struct Shake128Xof {
    uint8_t st[200]; unsigned pos;
    Shake128Xof();
    void update(const uint8_t* d, size_t n);
    void finalize(uint8_t domain, uint8_t* out, size_t outlen);
};

struct MerlinTranscript {
    uint8_t st[200]; unsigned pos, pos_begin; uint8_t cur_flags;
    explicit MerlinTranscript(const char* label);
    void append_message(const char* label, const uint8_t* msg, size_t n);
    void challenge_bytes(const char* label, uint8_t* out, size_t n);
private:
    void run_f(); void absorb(const uint8_t* d, size_t n); void squeeze(uint8_t* o, size_t n);
    void begin_op(uint8_t flags, bool more);
    void meta_ad(const uint8_t* d, size_t n, bool more);
    void ad(const uint8_t* d, size_t n, bool more);
    void prf(uint8_t* o, size_t n);
};
#endif
