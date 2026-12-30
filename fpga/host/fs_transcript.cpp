// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The VOLE-ocity Authors
#include "fs_transcript.h"
#include <cstring>
#include <cassert>

static const uint64_t RC[24]={
 0x0000000000000001ULL,0x0000000000008082ULL,0x800000000000808aULL,0x8000000080008000ULL,
 0x000000000000808bULL,0x0000000080000001ULL,0x8000000080008081ULL,0x8000000000008009ULL,
 0x000000000000008aULL,0x0000000000000088ULL,0x0000000080008009ULL,0x000000008000000aULL,
 0x000000008000808bULL,0x800000000000008bULL,0x8000000000008089ULL,0x8000000000008003ULL,
 0x8000000000008002ULL,0x8000000000000080ULL,0x000000000000800aULL,0x800000008000000aULL,
 0x8000000080008081ULL,0x8000000000008080ULL,0x0000000080000001ULL,0x8000000080008008ULL};
static inline uint64_t rotl(uint64_t x,int n){ return (x<<n)|(x>>(64-n)); }
#define KF_ROUND(rc) do {                                                       \
    Cx0=A00^A05^A10^A15^A20; Cx1=A01^A06^A11^A16^A21; Cx2=A02^A07^A12^A17^A22;   \
    Cx3=A03^A08^A13^A18^A23; Cx4=A04^A09^A14^A19^A24;                            \
    Dx0=Cx4^rotl(Cx1,1); Dx1=Cx0^rotl(Cx2,1); Dx2=Cx1^rotl(Cx3,1);              \
    Dx3=Cx2^rotl(Cx4,1); Dx4=Cx3^rotl(Cx0,1);                                    \
    A00^=Dx0; A05^=Dx0; A10^=Dx0; A15^=Dx0; A20^=Dx0;                            \
    A01^=Dx1; A06^=Dx1; A11^=Dx1; A16^=Dx1; A21^=Dx1;                            \
    A02^=Dx2; A07^=Dx2; A12^=Dx2; A17^=Dx2; A22^=Dx2;                            \
    A03^=Dx3; A08^=Dx3; A13^=Dx3; A18^=Dx3; A23^=Dx3;                            \
    A04^=Dx4; A09^=Dx4; A14^=Dx4; A19^=Dx4; A24^=Dx4;                            \
                         \
    B00=A00;             B16=rotl(A05,36); B07=rotl(A10, 3); B23=rotl(A15,41);   \
    B14=rotl(A20,18);                                                            \
    B10=rotl(A01, 1);    B01=rotl(A06,44); B17=rotl(A11,10); B08=rotl(A16,45);   \
    B24=rotl(A21, 2);                                                            \
    B20=rotl(A02,62);    B11=rotl(A07, 6); B02=rotl(A12,43); B18=rotl(A17,15);   \
    B09=rotl(A22,61);                                                            \
    B05=rotl(A03,28);    B21=rotl(A08,55); B12=rotl(A13,25); B03=rotl(A18,21);   \
    B19=rotl(A23,56);                                                            \
    B15=rotl(A04,27);    B06=rotl(A09,20); B22=rotl(A14,39); B13=rotl(A19, 8);   \
    B04=rotl(A24,14);                                                            \
                                                                        \
    A00=B00^((~B01)&B02); A01=B01^((~B02)&B03); A02=B02^((~B03)&B04);            \
    A03=B03^((~B04)&B00); A04=B04^((~B00)&B01);                                  \
    A05=B05^((~B06)&B07); A06=B06^((~B07)&B08); A07=B07^((~B08)&B09);            \
    A08=B08^((~B09)&B05); A09=B09^((~B05)&B06);                                  \
    A10=B10^((~B11)&B12); A11=B11^((~B12)&B13); A12=B12^((~B13)&B14);            \
    A13=B13^((~B14)&B10); A14=B14^((~B10)&B11);                                  \
    A15=B15^((~B16)&B17); A16=B16^((~B17)&B18); A17=B17^((~B18)&B19);            \
    A18=B18^((~B19)&B15); A19=B19^((~B15)&B16);                                  \
    A20=B20^((~B21)&B22); A21=B21^((~B22)&B23); A22=B22^((~B23)&B24);            \
    A23=B23^((~B24)&B20); A24=B24^((~B20)&B21);                                  \
    A00^=(rc);                                                                   \
} while(0)
static void keccak_f1600(uint8_t state[200]){
    uint64_t* a=(uint64_t*)state;
    uint64_t A00=a[0],A01=a[1],A02=a[2],A03=a[3],A04=a[4],
             A05=a[5],A06=a[6],A07=a[7],A08=a[8],A09=a[9],
             A10=a[10],A11=a[11],A12=a[12],A13=a[13],A14=a[14],
             A15=a[15],A16=a[16],A17=a[17],A18=a[18],A19=a[19],
             A20=a[20],A21=a[21],A22=a[22],A23=a[23],A24=a[24];
    uint64_t Cx0,Cx1,Cx2,Cx3,Cx4,Dx0,Dx1,Dx2,Dx3,Dx4;
    uint64_t B00,B01,B02,B03,B04,B05,B06,B07,B08,B09,B10,B11,B12,
             B13,B14,B15,B16,B17,B18,B19,B20,B21,B22,B23,B24;
    for(int r=0;r<24;r++) KF_ROUND(RC[r]);
    a[0]=A00;a[1]=A01;a[2]=A02;a[3]=A03;a[4]=A04;a[5]=A05;a[6]=A06;a[7]=A07;
    a[8]=A08;a[9]=A09;a[10]=A10;a[11]=A11;a[12]=A12;a[13]=A13;a[14]=A14;a[15]=A15;
    a[16]=A16;a[17]=A17;a[18]=A18;a[19]=A19;a[20]=A20;a[21]=A21;a[22]=A22;a[23]=A23;a[24]=A24;
}

Shake128Xof::Shake128Xof(){ std::memset(st,0,200); pos=0; }
void Shake128Xof::update(const uint8_t* d, size_t n){
    while(n){
        size_t take=168-pos; if(take>n) take=n;
        size_t i=0;
        while((pos&7) && i<take){ st[pos]^=d[i]; pos++; i++; }
        for(; i+8<=take; i+=8, pos+=8){ uint64_t w,s;
            std::memcpy(&w,d+i,8); std::memcpy(&s,st+pos,8); s^=w; std::memcpy(st+pos,&s,8); }
        for(; i<take; i++, pos++) st[pos]^=d[i];
        d+=take; n-=take;
        if(pos==168){ keccak_f1600(st); pos=0; }
    }
}
void Shake128Xof::finalize(uint8_t domain, uint8_t* out, size_t outlen){
    update(&domain,1);
    st[pos]^=0x1F; st[167]^=0x80; keccak_f1600(st);
    size_t off=0;
    while(off<outlen){ size_t take=outlen-off<168?outlen-off:168;
        std::memcpy(out+off,st,take); off+=take;
        if(off<outlen) keccak_f1600(st); }
}
void shake128_dom(const uint8_t* in, size_t inlen, uint8_t domain, uint8_t* out, size_t outlen){
    Shake128Xof x; x.update(in,inlen); x.finalize(domain,out,outlen);
}

static const unsigned STROBE_R = 166;
static const uint8_t FLAG_I=1, FLAG_A=2, FLAG_C=4, FLAG_M=16, FLAG_K=32;
void MerlinTranscript::run_f(){
    st[pos]^=(uint8_t)pos_begin; st[pos+1]^=0x04; st[STROBE_R+1]^=0x80;
    keccak_f1600(st); pos=0; pos_begin=0;
}
void MerlinTranscript::absorb(const uint8_t* d, size_t n){
    while(n){
        size_t take=STROBE_R-pos; if(take>n) take=n;
        size_t i=0;
        while((pos&7) && i<take){ st[pos]^=d[i]; pos++; i++; }
        for(; i+8<=take; i+=8, pos+=8){ uint64_t w,s;
            std::memcpy(&w,d+i,8); std::memcpy(&s,st+pos,8); s^=w; std::memcpy(st+pos,&s,8); }
        for(; i<take; i++, pos++) st[pos]^=d[i];
        d+=take; n-=take;
        if(pos==STROBE_R) run_f();
    }
}
void MerlinTranscript::squeeze(uint8_t* o, size_t n){
    for(size_t i=0;i<n;i++){ o[i]=st[pos]; st[pos]=0; pos++; if(pos==STROBE_R) run_f(); }
}
void MerlinTranscript::begin_op(uint8_t flags, bool more){
    if(more){ assert(cur_flags==flags); return; }
    uint8_t old_begin=(uint8_t)pos_begin;
    pos_begin=pos+1; cur_flags=flags;
    uint8_t hdr[2]={old_begin,flags}; absorb(hdr,2);
    bool force_f = 0!=(flags&(FLAG_C|FLAG_K));
    if(force_f && pos!=0) run_f();
}
void MerlinTranscript::meta_ad(const uint8_t* d, size_t n, bool more){ begin_op(FLAG_M|FLAG_A,more); absorb(d,n); }
void MerlinTranscript::ad(const uint8_t* d, size_t n, bool more){ begin_op(FLAG_A,more); absorb(d,n); }
void MerlinTranscript::prf(uint8_t* o, size_t n){ begin_op(FLAG_I|FLAG_A|FLAG_C,false); squeeze(o,n); }

MerlinTranscript::MerlinTranscript(const char* label){
    std::memset(st,0,200);
    st[0]=1; st[1]=(uint8_t)(STROBE_R+2); st[2]=1; st[3]=0; st[4]=1; st[5]=96;
    std::memcpy(st+6,"STROBEv1.0.2",12);
    keccak_f1600(st); pos=0; pos_begin=0; cur_flags=0;
    const char* proto="Merlin v1.0";
    meta_ad((const uint8_t*)proto,std::strlen(proto),false);
    append_message("dom-sep",(const uint8_t*)label,std::strlen(label));
}
void MerlinTranscript::append_message(const char* label, const uint8_t* msg, size_t n){
    uint32_t len=(uint32_t)n; uint8_t le[4]={(uint8_t)len,(uint8_t)(len>>8),(uint8_t)(len>>16),(uint8_t)(len>>24)};
    meta_ad((const uint8_t*)label,std::strlen(label),false);
    meta_ad(le,4,true);
    ad(msg,n,false);
}
void MerlinTranscript::challenge_bytes(const char* label, uint8_t* out, size_t n){
    uint32_t len=(uint32_t)n; uint8_t le[4]={(uint8_t)len,(uint8_t)(len>>8),(uint8_t)(len>>16),(uint8_t)(len>>24)};
    meta_ad((const uint8_t*)label,std::strlen(label),false);
    meta_ad(le,4,true);
    prf(out,n);
}
