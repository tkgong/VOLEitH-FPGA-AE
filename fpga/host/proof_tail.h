// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The VOLE-ocity Authors
#pragma once
#include <immintrin.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <atomic>
#include <mutex>
#include <condition_variable>
#include <string>
#include "ap_int.h"
#include "../src/superfield.h"
#include "../src/gf128.h"
#include "../src/PRG.h"
#include "../src/shake.h"

static const int PT_TAU = 16, PT_DEPTH = 8, PT_LEAVES = 256, PT_MASK = 128;
struct PT128 { uint64_t lo, hi; };
static inline PT128 pt_from(const ap_uint<128>& a){ PT128 r; r.lo=a.range(63,0).to_uint64(); r.hi=a.range(127,64).to_uint64(); return r; }
static inline ap_uint<128> pt_to(PT128 a){ ap_uint<128> r=0; r.range(63,0)=a.lo; r.range(127,64)=a.hi; return r; }
static inline __m128i pt_m(PT128 a){ return _mm_set_epi64x((long long)a.hi,(long long)a.lo); }
static inline PT128 pt_u(__m128i a){ PT128 r; r.lo=(uint64_t)_mm_cvtsi128_si64(a); r.hi=(uint64_t)_mm_extract_epi64(a,1); return r; }
static inline void pt_bytes(PT128 a, uint8_t* b){ std::memcpy(b,&a.lo,8); std::memcpy(b+8,&a.hi,8); }

static __m128i PT_RK[11];
static inline __m128i pt_mmo(__m128i key, __m128i pt){
    __m128i x=_mm_xor_si128(key,pt), s=_mm_xor_si128(x,PT_RK[0]);
    for(int r=1;r<=9;r++) s=_mm_aesenc_si128(s,PT_RK[r]);
    s=_mm_aesenclast_si128(s,PT_RK[10]);
    return _mm_xor_si128(s,x); }

struct PTL1 { typedef uint64_t T; static inline T x(T a,T b){return a^b;} static inline T an(T a,T b){return (~a)&b;}
              static inline T rol(T a,int n){return (a<<n)|(a>>(64-n));} static inline T rc(uint64_t c){return c;} };
struct PTL4 { typedef __m256i T; static inline T x(T a,T b){return _mm256_xor_si256(a,b);} static inline T an(T a,T b){return _mm256_andnot_si256(a,b);}
              static inline T rol(T a,int n){return _mm256_or_si256(_mm256_slli_epi64(a,n),_mm256_srli_epi64(a,64-n));} static inline T rc(uint64_t c){return _mm256_set1_epi64x((long long)c);} };
template<class L> static inline void pt_keccak_t(typename L::T* s){
    typedef typename L::T T;
    static const uint64_t RC[24]={0x0000000000000001ULL,0x0000000000008082ULL,0x800000000000808aULL,0x8000000080008000ULL,
        0x000000000000808bULL,0x0000000080000001ULL,0x8000000080008081ULL,0x8000000000008009ULL,0x000000000000008aULL,
        0x0000000000000088ULL,0x0000000080008009ULL,0x000000008000000aULL,0x000000008000808bULL,0x800000000000008bULL,
        0x8000000000008089ULL,0x8000000000008003ULL,0x8000000000008002ULL,0x8000000000000080ULL,0x000000000000800aULL,
        0x800000008000000aULL,0x8000000080008081ULL,0x8000000000008080ULL,0x0000000080000001ULL,0x8000000080008008ULL};
    T a0=s[0],a1=s[1],a2=s[2],a3=s[3],a4=s[4],a5=s[5],a6=s[6],a7=s[7],a8=s[8],a9=s[9],a10=s[10],a11=s[11],a12=s[12],
      a13=s[13],a14=s[14],a15=s[15],a16=s[16],a17=s[17],a18=s[18],a19=s[19],a20=s[20],a21=s[21],a22=s[22],a23=s[23],a24=s[24];
#define PX(a,b) L::x(a,b)
#define PR(a,d,n) L::rol(L::x(a,d),n)
#define PC(b0,b1,b2) L::x(b0,L::an(b1,b2))
    for(int r=0;r<24;r++){
        T c0=PX(PX(PX(a0,a5),PX(a10,a15)),a20), c1=PX(PX(PX(a1,a6),PX(a11,a16)),a21), c2=PX(PX(PX(a2,a7),PX(a12,a17)),a22),
          c3=PX(PX(PX(a3,a8),PX(a13,a18)),a23), c4=PX(PX(PX(a4,a9),PX(a14,a19)),a24);
        T d0=PX(c4,L::rol(c1,1)), d1=PX(c0,L::rol(c2,1)), d2=PX(c1,L::rol(c3,1)), d3=PX(c2,L::rol(c4,1)), d4=PX(c3,L::rol(c0,1));
        T b0=PX(a0,d0),    b1=PR(a6,d1,44),  b2=PR(a12,d2,43), b3=PR(a18,d3,21), b4=PR(a24,d4,14);
        T b5=PR(a3,d3,28), b6=PR(a9,d4,20),  b7=PR(a10,d0,3),  b8=PR(a16,d1,45), b9=PR(a22,d2,61);
        T b10=PR(a1,d1,1), b11=PR(a7,d2,6),  b12=PR(a13,d3,25),b13=PR(a19,d4,8), b14=PR(a20,d0,18);
        T b15=PR(a4,d4,27),b16=PR(a5,d0,36), b17=PR(a11,d1,10),b18=PR(a17,d2,15),b19=PR(a23,d3,56);
        T b20=PR(a2,d2,62),b21=PR(a8,d3,55), b22=PR(a14,d4,39),b23=PR(a15,d0,41),b24=PR(a21,d1,2);
        a0=PX(PC(b0,b1,b2),L::rc(RC[r])); a1=PC(b1,b2,b3); a2=PC(b2,b3,b4); a3=PC(b3,b4,b0); a4=PC(b4,b0,b1);
        a5=PC(b5,b6,b7); a6=PC(b6,b7,b8); a7=PC(b7,b8,b9); a8=PC(b8,b9,b5); a9=PC(b9,b5,b6);
        a10=PC(b10,b11,b12); a11=PC(b11,b12,b13); a12=PC(b12,b13,b14); a13=PC(b13,b14,b10); a14=PC(b14,b10,b11);
        a15=PC(b15,b16,b17); a16=PC(b16,b17,b18); a17=PC(b17,b18,b19); a18=PC(b18,b19,b15); a19=PC(b19,b15,b16);
        a20=PC(b20,b21,b22); a21=PC(b21,b22,b23); a22=PC(b22,b23,b24); a23=PC(b23,b24,b20); a24=PC(b24,b20,b21); }
#undef PX
#undef PR
#undef PC
    s[0]=a0;s[1]=a1;s[2]=a2;s[3]=a3;s[4]=a4;s[5]=a5;s[6]=a6;s[7]=a7;s[8]=a8;s[9]=a9;s[10]=a10;s[11]=a11;s[12]=a12;
    s[13]=a13;s[14]=a14;s[15]=a15;s[16]=a16;s[17]=a17;s[18]=a18;s[19]=a19;s[20]=a20;s[21]=a21;s[22]=a22;s[23]=a23;s[24]=a24; }
static inline void pt_keccakf(uint64_t s[25]){ pt_keccak_t<PTL1>(s); }
static inline void pt_h0(PT128 key, PT128 iv, PT128& seed, uint64_t com[4]){
    uint64_t s[25]; std::memset(s,0,sizeof(s));
    s[0]=key.lo; s[1]=key.hi; s[2]=iv.lo; s[3]=iv.hi; s[4]=0x0000000000001F00ULL; s[20]=0x8000000000000000ULL;
    pt_keccakf(s); seed.lo=s[0]; seed.hi=s[1]; com[0]=s[2]; com[1]=s[3]; com[2]=s[4]; com[3]=s[5]; }
static inline void pt_h0_x4(const __m128i* k, PT128 iv, uint64_t* com){
    __m256i s[25]; for(int i=0;i<25;i++) s[i]=_mm256_setzero_si256();
    uint64_t lo[4],hi[4]; for(int j=0;j<4;j++){ lo[j]=(uint64_t)_mm_cvtsi128_si64(k[j]); hi[j]=(uint64_t)_mm_extract_epi64(k[j],1); }
    s[0]=_mm256_set_epi64x((long long)lo[3],(long long)lo[2],(long long)lo[1],(long long)lo[0]);
    s[1]=_mm256_set_epi64x((long long)hi[3],(long long)hi[2],(long long)hi[1],(long long)hi[0]);
    s[2]=_mm256_set1_epi64x((long long)iv.lo); s[3]=_mm256_set1_epi64x((long long)iv.hi);
    s[4]=_mm256_set1_epi64x(0x0000000000001F00LL); s[20]=_mm256_set1_epi64x((long long)0x8000000000000000ULL);
    pt_keccak_t<PTL4>(s);
    alignas(32) uint64_t o[4][4]; for(int q=0;q<4;q++) _mm256_store_si256((__m256i*)o[q],s[2+q]);
    for(int j=0;j<4;j++) for(int q=0;q<4;q++) com[j*4+q]=o[q][j]; }
static inline void pt_h1(const uint64_t* lanes, int n_coms, uint64_t out[4]){
    uint64_t s[25]; std::memset(s,0,sizeof(s));
    const int total=4*n_coms, full=total/21; int li=0;
    for(int b=0;b<full;b++){ for(int r=0;r<21;r++) s[r]^=lanes[li+r]; li+=21; pt_keccakf(s); }
    const int pos=total-li; for(int r=0;r<pos;r++) s[r]^=lanes[li+r];
    s[pos]^=0x0000000000001F01ULL; s[20]^=0x8000000000000000ULL; pt_keccakf(s);
    out[0]=s[0]; out[1]=s[1]; out[2]=s[2]; out[3]=s[3]; }
static inline void pt_h1_x4(const uint64_t* const in[4], int n_coms, uint64_t* out){
    __m256i s[25]; for(int i=0;i<25;i++) s[i]=_mm256_setzero_si256();
    const int total=4*n_coms, full=total/21; int li=0;
    auto ld=[&](int idx){ return _mm256_set_epi64x((long long)in[3][idx],(long long)in[2][idx],(long long)in[1][idx],(long long)in[0][idx]); };
    for(int b=0;b<full;b++){ for(int r=0;r<21;r++) s[r]=_mm256_xor_si256(s[r],ld(li+r)); li+=21; pt_keccak_t<PTL4>(s); }
    const int pos=total-li; for(int r=0;r<pos;r++) s[r]=_mm256_xor_si256(s[r],ld(li+r));
    s[pos]=_mm256_xor_si256(s[pos],_mm256_set1_epi64x(0x0000000000001F01LL)); s[20]=_mm256_xor_si256(s[20],_mm256_set1_epi64x((long long)0x8000000000000000ULL));
    pt_keccak_t<PTL4>(s);
    alignas(32) uint64_t o[4][4]; for(int q=0;q<4;q++) _mm256_store_si256((__m256i*)o[q],s[q]);
    for(int j=0;j<4;j++) for(int q=0;q<4;q++) out[j*4+q]=o[q][j]; }

static PT128 PT_T[128], PT_XP[PT_MASK];
static inline PT128 pt_gfmul(PT128 a, PT128 b){
    __m128i A=pt_m(a), B=pt_m(b);
    __m128i lo=_mm_clmulepi64_si128(A,B,0x00), hi=_mm_clmulepi64_si128(A,B,0x11);
    __m128i mid=_mm_xor_si128(_mm_clmulepi64_si128(A,B,0x10),_mm_clmulepi64_si128(A,B,0x01));
    uint64_t p0=(uint64_t)_mm_cvtsi128_si64(lo), p1=(uint64_t)_mm_extract_epi64(lo,1)^(uint64_t)_mm_cvtsi128_si64(mid);
    uint64_t p2=(uint64_t)_mm_cvtsi128_si64(hi)^(uint64_t)_mm_extract_epi64(mid,1), p3=(uint64_t)_mm_extract_epi64(hi,1);
    uint64_t o=(p3>>63)^(p3>>62)^(p3>>57), og=o^(o<<1)^(o<<2)^(o<<7);
    uint64_t glo=p2^(p2<<1)^(p2<<2)^(p2<<7);
    uint64_t ghi=p3^((p3<<1)|(p2>>63))^((p3<<2)|(p2>>62))^((p3<<7)|(p2>>57));
    return PT128{p0^glo^og, p1^ghi}; }
static inline PT128 pt_window(const uint8_t* base, int pos){
    uint64_t q0,q1,q2; std::memcpy(&q0,base+(pos>>3),8); std::memcpy(&q1,base+(pos>>3)+8,8); std::memcpy(&q2,base+(pos>>3)+16,8);
    int sh=pos&7; if(sh==0) return PT128{q0,q1};
    return PT128{(q0>>sh)|(q1<<(64-sh)), (q1>>sh)|(q2<<(64-sh))}; }
static bool pt_ready=false;
static inline void pt_init(){
    if(pt_ready) return;
    static const char* RKH[11]={"79656b20657479622036312027736541","ace20b5dd587607db0f3191f90c5283f","15c2c229b920c9746ca7a909dc54b016",
        "b9483763ac8af54a15aa3c3e790d9537","823339b23b7b0ed197f1fb9b825bc7a5","9bf1c85f19c2f1ed22b9ff3cb54804a7","dad663e14127abbe58e55a537a5ca56f",
        "411fc1d89bc9a239daee0987820b53d4","e3b0f94aa2af389239669aabe388932c","4de02fddae50d6970cffee05359974ae","1b3582c256d5ad1ff8857b88f47a958d"};
    for(int r=0;r<11;r++){ uint64_t hi=std::strtoull(std::string(RKH[r]).substr(0,16).c_str(),nullptr,16), lo=std::strtoull(std::string(RKH[r]).substr(16,16).c_str(),nullptr,16);
        PT_RK[r]=_mm_set_epi64x((long long)hi,(long long)lo); }
    ap_uint<128> xp=1;
    for(int i=0;i<PT_MASK;i++){ PT_XP[i]=pt_from(xp);
        xp=gf128_mul_shared(xp,ap_uint<128>(2)); }
    for(int fr=0;fr<128;fr++){ ap_uint<128> e=0; e[fr]=1; PT_T[fr]=pt_from(lift_f128b(e)); }
    bool ok=true; uint64_t z=0x243f6a8885a308d3ULL;
    for(int t=0;t<256;t++){ PT128 a{z*(2*t+1)^(z>>7), (z<<3)*(t+5)}, b{~z*(t+11), z^(0xdeadbeefcafef00dULL*(t+1))};
        if(t<128){ b=PT_XP[t]; } if(t==255){ a=PT128{~0ULL,~0ULL}; b=a; }
        if(pt_to(pt_gfmul(a,b))!=gf128_mul_shared(pt_to(a),pt_to(b))) ok=false; }
    for(int t=0;t<64;t++){
        PT128 k{z*(t+3), z^(0x9e3779b97f4a7c15ULL*(t+1))}, p{(uint64_t)t*0x100000001b3ULL, (uint64_t)(t&3)<<56};
        ap_uint<128> k4[4]={pt_to(k),pt_to(k),pt_to(k),pt_to(k)}, p4[4]={pt_to(p),pt_to(p),pt_to(p),pt_to(p)}, o4[4]; aes4_pt(k4,p4,o4);
        PT128 f=pt_u(pt_mmo(pt_m(k),pt_m(p))); if(pt_to(f)!=o4[0]) ok=false;
        ap_uint<128> sd; ap_uint<256> cm; h0_shake128(pt_to(k),pt_to(p),sd,cm); PT128 s2; uint64_t c2[4]; pt_h0(k,p,s2,c2);
        if(pt_to(s2)!=sd) ok=false; for(int q=0;q<4;q++) if(cm.range(64*q+63,64*q).to_uint64()!=c2[q]) ok=false; }
    for(int n : {16, 256}){ static ap_uint<256> cs[256]; static uint64_t ln[1024];
        for(int i=0;i<n;i++) for(int q=0;q<4;q++){ uint64_t v=z*(i*4+q+1)+n; cs[i].range(64*q+63,64*q)=v; ln[i*4+q]=v; }
        ap_uint<256> h; shake128_coms(cs,n,h); uint64_t h2[4]; pt_h1(ln,n,h2);
        for(int q=0;q<4;q++) if(h.range(64*q+63,64*q).to_uint64()!=h2[q]) ok=false; }
    if(!ok){ std::fprintf(stderr,"[FATAL] proof_tail fast paths disagree with the kernel C models\n"); std::exit(3); }
    pt_ready=true; }

static inline PT128 pt_vstar(const uint8_t* Vp, int chunks, int l){
    uint64_t lo=0, hi=0;
    for(int fr=0;fr<128;fr++){ PT128 w=pt_window(Vp+(size_t)fr*chunks*64,l); PT128 m=pt_gfmul(PT_T[fr],w); lo^=m.lo; hi^=m.hi; }
    return PT128{lo,hi}; }
static inline PT128 pt_ustar(const uint8_t* up, int l){ return pt_window(up,l); }

struct PTOpen { PT128 cop[PT_TAU][PT_DEPTH]; uint64_t comj[PT_TAU][4]; };
struct PTIv { __m128i tree0, tree1, root[PT_TAU]; PT128 iv; };
static inline PTIv pt_iv(const ap_uint<128>& iv){ PTIv r; r.iv=pt_from(iv);
    r.tree0=pt_m(pt_from(iv^PRG_TAG_TREE)); r.tree1=pt_m(pt_from((iv+ap_uint<128>(1))^PRG_TAG_TREE));
    for(int t=0;t<PT_TAU;t++) r.root[t]=pt_m(pt_from((iv+ap_uint<128>(t))^PRG_TAG_ROOT)); return r; }
static inline void pt_open(PT128 root, const PTIv& I, const uint8_t chall3[16], PTOpen& O){
    for(int t=0;t<PT_TAU;t++){ __m128i cur=pt_mmo(pt_m(root),I.root[t]);
        for(int d=0;d<PT_DEPTH;d++){ int b=(chall3[t]>>(PT_DEPTH-1-d))&1;
            __m128i c0=pt_mmo(cur,I.tree0), c1=pt_mmo(cur,I.tree1);
            O.cop[t][d]=pt_u(b? c0 : c1); cur=b? c1 : c0; }
        PT128 sd; pt_h0(pt_u(cur),I.iv,sd,O.comj[t]); } }
static inline void pt_recon_group(int t0, const PTIv& I, const uint8_t* chall3, const PTOpen& O, uint64_t* hs){
    static thread_local __m128i leaf[PT_LEAVES], buf[2][PT_LEAVES]; static thread_local uint64_t coms[4][PT_LEAVES*4];
    for(int g=0;g<4;g++){ int t=t0+g; uint8_t delta=chall3[t];
        for(int d=0;d<PT_DEPTH;d++){ int a=delta>>(PT_DEPTH-1-d), sib=a^1, rem=PT_DEPTH-1-d, n=1, w=0;
            buf[0][0]=pt_m(O.cop[t][d]);
            for(int lv=0;lv<rem;lv++){ for(int j=0;j<n;j++){ buf[w^1][2*j]=pt_mmo(buf[w][j],I.tree0); buf[w^1][2*j+1]=pt_mmo(buf[w][j],I.tree1); } n<<=1; w^=1; }
            int first=sib<<rem; for(int j=0;j<n;j++) leaf[first+j]=buf[w][j]; }
        leaf[delta]=_mm_setzero_si128();
        for(int j=0;j<PT_LEAVES;j+=4) pt_h0_x4(&leaf[j],I.iv,&coms[g][(size_t)j*4]);
        for(int q=0;q<4;q++) coms[g][(size_t)delta*4+q]=O.comj[t][q]; }
    const uint64_t* in[4]={coms[0],coms[1],coms[2],coms[3]};
    pt_h1_x4(in,PT_LEAVES,&hs[(size_t)t0*4]); }
struct PTPool { std::thread th[4]; int n=0; std::mutex mu; std::condition_variable cv; std::atomic<uint64_t> epoch{0}; std::atomic<int> next{4}, done{0}; std::atomic<bool> quit{false};
    const PTIv* I=nullptr; const uint8_t* c3=nullptr; const PTOpen* O=nullptr; uint64_t hs[PT_TAU*4]; bool spin=false;
    void work(){ for(;;){ int g=next.fetch_add(1); if(g>=4) return; pt_recon_group(4*g,*I,c3,*O,hs); done.fetch_add(1); } }
    void start_threads(int k){ n=k>4?4:k; spin=getenv("PT_SPIN")!=nullptr; for(int w=0;w<n;w++) th[w]=std::thread([this]{ uint64_t seen=0;
            for(;;){ if(spin){ uint64_t e=epoch.load(std::memory_order_acquire); if(quit.load()) return; if(e==seen){ _mm_pause(); continue; } seen=e; }
                     else { std::unique_lock<std::mutex> lk(mu); cv.wait(lk,[&]{ return quit.load()||epoch.load()!=seen; }); if(quit.load()) return; seen=epoch.load(); }
                     work(); } }); }
    void begin(const PTIv& I_, const uint8_t* c3_, const PTOpen& O_){ I=&I_; c3=c3_; O=&O_; done.store(0); next.store(0);
        { std::lock_guard<std::mutex> lk(mu); epoch.fetch_add(1,std::memory_order_release); } if(!spin) cv.notify_all(); if(n==0) work(); }
    void finish(uint64_t hcom[4]){ if(n) work(); while(done.load(std::memory_order_acquire)<4) _mm_pause(); pt_h1(hs,PT_TAU,hcom); }
    ~PTPool(){ { std::lock_guard<std::mutex> lk(mu); quit.store(true); epoch.fetch_add(1); } cv.notify_all(); for(int w=0;w<n;w++) if(th[w].joinable()) th[w].join(); } };
static inline void pt_recon_hcom(const PTIv& I, const uint8_t chall3[16], const PTOpen& O, uint64_t hcom[4], PTPool& P){ P.begin(I,chall3,O); P.finish(hcom); }

struct PTRef { PT128 vstar, ustar, b_tilde, a_tilde, az; uint8_t chall3[16]; PTOpen open; bool have=false; };
static inline int pt_hexn(char c){ if(c>='0'&&c<='9')return c-'0'; if(c>='a'&&c<='f')return c-'a'+10; if(c>='A'&&c<='F')return c-'A'+10; return 0; }
static inline PT128 pt_parse_msb(const char* h){ uint64_t hi=0,lo=0; for(int i=0;i<16;i++) hi=(hi<<4)|pt_hexn(h[i]); for(int i=16;i<32;i++) lo=(lo<<4)|pt_hexn(h[i]); return PT128{lo,hi}; }
static inline void pt_parse_bytes(const char* h, uint8_t* out, int n){ for(int i=0;i<n;i++) out[i]=(uint8_t)((pt_hexn(h[2*i])<<4)|pt_hexn(h[2*i+1])); }
static inline bool pt_load_ref(FILE* ffs, FILE* fop, PTRef& R){
    if(!ffs||!fop) return false; char h[128];
    PT128* dst[5]={&R.vstar,&R.ustar,&R.b_tilde,&R.a_tilde,&R.az};
    for(int i=0;i<5;i++){ if(std::fscanf(ffs,"%127s",h)!=1) return false; *dst[i]=pt_parse_msb(h); }
    if(std::fscanf(ffs,"%127s",h)!=1) return false; pt_parse_bytes(h,R.chall3,16);
    for(int t=0;t<PT_TAU;t++){
        for(int d=0;d<PT_DEPTH;d++){ if(std::fscanf(fop,"%127s",h)!=1) return false; uint8_t b[16]; pt_parse_bytes(h,b,16); std::memcpy(&R.open.cop[t][d].lo,b,8); std::memcpy(&R.open.cop[t][d].hi,b+8,8); }
        if(std::fscanf(fop,"%127s",h)!=1) return false; uint8_t b[32]; pt_parse_bytes(h,b,32); std::memcpy(R.open.comj[t],b,32); }
    R.have=true; return true; }
static inline bool pt_eq(PT128 a, PT128 b){ return a.lo==b.lo&&a.hi==b.hi; }
static inline bool pt_open_eq(const PTOpen& a, const PTOpen& b){ return std::memcmp(a.cop,b.cop,sizeof(a.cop))==0 && std::memcmp(a.comj,b.comj,sizeof(a.comj))==0; }
static inline ap_uint<128> pt_delta_raw(const uint8_t chall3[16]){ ap_uint<128> d=0; for(int j=0;j<16;j++) d.range(8*j+7,8*j)=chall3[j]; return d; }
