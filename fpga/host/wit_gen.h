// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The VOLE-ocity Authors
#pragma once
#include "proof_tail.h"
#include <vector>

struct PTCirc { uint32_t pc=0, ng=0, na=0; std::vector<uint32_t> g; std::vector<uint8_t> val; bool have=false; };
static inline bool pt_load_circ(FILE* f, PTCirc& C){
    if(!f) return false; uint32_t h[4];
    if(std::fread(h,4,4,f)!=4 || h[0]!=0x32414756u) return false;
    C.pc=h[1]; C.ng=h[2]; C.na=h[3]; C.g.resize((size_t)2*C.ng); C.val.assign((size_t)C.ng+2,0);
    if(std::fread(C.g.data(),8,C.ng,f)!=C.ng) return false;
    C.val[(size_t)C.ng]=0; C.val[(size_t)C.ng+1]=1; C.have=true; return true; }
static inline int pt_extend(PTCirc& C, const uint8_t* priv, uint8_t* w){
    uint8_t* v=C.val.data(); const uint32_t* g=C.g.data(); int k=0, pi=0; const uint32_t n=C.ng;
    for(uint32_t i=0;i<n;i++){ uint32_t a=g[2*i], b=g[2*i+1]; uint32_t kind=a>>30; a&=0x3fffffffu; uint8_t r;
        if(kind==0) r=(uint8_t)(v[a]^v[b]);
        else if(kind==2){ r=(uint8_t)(v[a]&v[b]); w[k++]=r; }
        else { r=priv[pi++]; w[k++]=r; }
        v[i]=r; }
    return k; }
struct PTShake { uint64_t s[25]; uint8_t buf[168]; int n;
    PTShake(){ std::memset(s,0,sizeof(s)); n=0; }
    inline void block(const uint8_t* p){ for(int i=0;i<21;i++){ uint64_t x; std::memcpy(&x,p+8*i,8); s[i]^=x; } pt_keccakf(s); }
    void update(const uint8_t* d, size_t len){
        if(n){ size_t t=168-n; if(t>len) t=len; std::memcpy(buf+n,d,t); n+=(int)t; d+=t; len-=t; if(n==168){ block(buf); n=0; } }
        while(len>=168){ block(d); d+=168; len-=168; }
        if(len){ std::memcpy(buf,d,len); n=(int)len; } }
    void finalize(uint8_t domain, uint8_t* out, size_t outlen){
        update(&domain,1); std::memset(buf+n,0,168-n); buf[n]^=0x1F; buf[167]^=0x80; block(buf);
        size_t o=0; while(o<outlen){ size_t t=outlen-o; if(t>168) t=168; std::memcpy(out+o,s,t); o+=t; if(o<outlen) pt_keccakf(s); } } };
static inline void pt_seed(const uint8_t* w, int l, const uint8_t mu[32], uint8_t riv[32]){
    PTShake x; x.update(w,(size_t)l); x.update(mu,32); x.finalize(0x03,riv,32); }
