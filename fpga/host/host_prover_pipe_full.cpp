// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The VOLE-ocity Authors
#include <xrt/xrt_device.h>
#include <xrt/xrt_kernel.h>
#include <xrt/xrt_bo.h>
#include "ap_int.h"
#include "../src/shake.h"
#include "fs_transcript.h"
#include "proof_tail.h"
#include "wit_gen.h"
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

static int pload_mode=0;
static const int L_MAX=1<<20, HALF_LEAVES=2048, HALF_TAU=8, HALF_FRACS=64,
                 HALF_NCORR=8, HALF_VTILDA=36, MAX_CHUNKS=(L_MAX+272+511)/512;
static const int VGE_LANES=4, VGE_LANE_BITS=48, VGE_BUNDLE_BITS=192,
                 VGE_MAX_BUNDLES=1<<21, PRIVATE_WORDS=(L_MAX>>9)+1 , VFRACS=128, BSTRIDE=32;
typedef ap_uint<VGE_BUNDLE_BITS> vge_bundle_t;
struct u128 { uint64_t lo, hi; };

static int hexnib(char c){ if(c>='0'&&c<='9')return c-'0'; if(c>='a'&&c<='f')return c-'a'+10; if(c>='A'&&c<='F')return c-'A'+10; return -1; }
static const char* CIRC="sha256";
static FILE* open_first(const char* n){ char p[300]; const char* pre[]={"../testvector/","testvector/","../../testvector/","./",""};
    for(int i=0;i<5;i++){std::snprintf(p,sizeof(p),"%s%s/%s",pre[i],CIRC,n); FILE* f=std::fopen(p,"r"); if(f)return f;}
    for(int i=0;i<5;i++){std::snprintf(p,sizeof(p),"%s%s",pre[i],n); FILE* f=std::fopen(p,"r"); if(f)return f;}
    return nullptr; }
static double ms(std::chrono::high_resolution_clock::time_point t0){ return std::chrono::duration<double,std::milli>(std::chrono::high_resolution_clock::now()-t0).count(); }
static std::chrono::high_resolution_clock::time_point now(){ return std::chrono::high_resolution_clock::now(); }
static inline void spin(xrt::run& r){
    static const bool blk = []{ const char* e=getenv("VOLE_WAIT"); return e&&e[0]=='b'; }();
    if(blk){ ert_cmd_state s=r.wait();
        if(s==ERT_CMD_STATE_COMPLETED) return;
        std::fprintf(stderr,"[xrt] run failed, state=%d\n",(int)s); std::exit(2); }
    for(;;){ ert_cmd_state s=r.state();
        if(s==ERT_CMD_STATE_COMPLETED) return;
        if(s==ERT_CMD_STATE_ERROR||s==ERT_CMD_STATE_ABORT||s==ERT_CMD_STATE_TIMEOUT){
            std::fprintf(stderr,"[xrt] run failed, state=%d\n",(int)s); std::exit(2); } } }
static u128 le16(const uint8_t* b){ u128 v{0,0}; for(int i=0;i<8;i++){ v.lo|=(uint64_t)b[i]<<(8*i); v.hi|=(uint64_t)b[8+i]<<(8*i); } return v; }
static void encode_lane(vge_bundle_t& b,int lane,int op,int s0b,int s0a,int s1b,int s1a,int cst,int dst){
    ap_uint<VGE_LANE_BITS> f=0; if(op>=4){f[40]=1;op-=3;} f.range(1,0)=op; f.range(3,2)=s0b; f.range(14,4)=s0a;
    f.range(16,15)=s1b; f.range(27,17)=s1a; f[28]=cst; f.range(39,29)=dst;
    b.range(VGE_LANE_BITS*lane+VGE_LANE_BITS-1, VGE_LANE_BITS*lane)=f; }

static vge_bundle_t bundles[VGE_MAX_BUNDLES];
static char wbits[L_MAX];

int main(int argc, char** argv){
    if(argc<2){ std::printf("usage: %s <prover.xclbin> [nproofs] [circuit=sha256]\n",argv[0]); return 1; }
    int NP=(argc>=3)? std::atoi(argv[2]) : 50;
    if(argc>=4) CIRC=argv[3];
    if(NP<2) NP=2;

    static char root_hex[64], iv_hex[64], chi_hex[64], chall1_hex[256];
    int l_hat=0;
    { FILE* f=open_first("gateeval_rootiv.hex"); if(!f){std::printf("[FAIL] rootiv\n");return 1;}
      std::fscanf(f,"%63s %63s %d",root_hex,iv_hex,&l_hat); std::fclose(f); }
    int l=0;
    const int chunks=(l_hat+511)>>9;
    { FILE* f=open_first("vole_hash_dump.hex"); if(!f){std::printf("[FAIL] vole_hash_dump\n");return 1;}
      int lcs; char skip1[512],skip2[128];
      std::fscanf(f,"%d %255s %511s %127s",&lcs,chall1_hex,skip1,skip2); std::fclose(f); }
    ap_uint<128> exp0=0, exp1=0;
    { FILE* f=open_first("gateeval_meta_dump.hex"); if(!f){std::printf("[FAIL] meta\n");return 1;}
      int ll=0; std::fscanf(f,"%d",&ll); char h[64];
      if(ll<=0||ll>L_MAX){std::printf("[FAIL] meta l=%d out of range\n",ll);return 1;} l=ll;
      std::fscanf(f,"%63s",h); std::strncpy(chi_hex,h,63);
      std::fscanf(f,"%63s",h); { const char* s=h; for(;*s;s++){int d2=hexnib(*s); if(d2<0)continue; exp0=(exp0<<4)|ap_uint<128>(d2);} }
      std::fscanf(f,"%63s",h); { const char* s=h; for(;*s;s++){int d2=hexnib(*s); if(d2<0)continue; exp1=(exp1<<4)|ap_uint<128>(d2);} }
      for(int k=0;k<ll;k++){int x=0;std::fscanf(f,"%d",&x); if(k<L_MAX) wbits[k]=x&1;} std::fclose(f); }
    static ap_uint<512> private_bits[PRIVATE_WORDS]; int pc=0;
    { FILE* f=open_first((std::string(CIRC)+"_conv_private.sieve").c_str()); if(!f){std::printf("[FAIL] sieve\n");return 1;}
      private_bits[0]=0; private_bits[1]=0; char line[256];
      while(std::fgets(line,sizeof(line),f)){ int bit=-1; if(std::sscanf(line," <%d>;",&bit)==1){ if(pc>=PRIVATE_WORDS*512){std::printf("[FAIL] private bits > %d\n",PRIVATE_WORDS*512);std::fclose(f);return 1;} if(bit&1) private_bits[pc>>9][pc&511]=1; ++pc; } }
      std::fclose(f); }
    int nb=0, num_ands=0, spill_slots=0;
    { FILE* f=open_first((std::string(CIRC)+"_vliw_schedule.txt").c_str()); if(!f){std::printf("[FAIL] schedule\n");return 1;}
      int eb=-1,lanes=0; char tag[32]; bool bad=false;
      while(std::fscanf(f,"%31s",tag)==1){
        if(!std::strcmp(tag,"VLIW_BUNDLES")) std::fscanf(f,"%d",&eb);
        else if(!std::strcmp(tag,"LANES")) std::fscanf(f,"%d",&lanes);
        else if(!std::strcmp(tag,"AND")) std::fscanf(f,"%d",&num_ands);
        else if(!std::strcmp(tag,"BANK_DEPTH")||!std::strcmp(tag,"HAZARD_GAP")||!std::strcmp(tag,"PRIVATE")||!std::strcmp(tag,"XOR")||!std::strcmp(tag,"XORC")){int x;std::fscanf(f,"%d",&x);}
        else if(!std::strcmp(tag,"PLOAD")){int x=0;std::fscanf(f,"%d",&x); pload_mode=1;}
        else if(!std::strcmp(tag,"SPILL_SLOTS")){std::fscanf(f,"%d",&spill_slots);}
        else if(!std::strcmp(tag,"B")){ int idx=-1; if(std::fscanf(f,"%d",&idx)!=1||idx!=nb||idx>=VGE_MAX_BUNDLES){bad=true;break;}
            vge_bundle_t bu=0; for(int ln=0;ln<VGE_LANES;ln++){int op,a,b2,c2,d2,e,g; if(std::fscanf(f,"%d %d %d %d %d %d %d",&op,&a,&b2,&c2,&d2,&e,&g)!=7){bad=true;break;} encode_lane(bu,ln,op,a,b2,c2,d2,e,g);} bundles[nb++]=bu; }
        else { bad=true; break; } }
      std::fclose(f); if(l!=pc+num_ands||l_hat!=l+272){std::printf("[FAIL] dims: l=%d pc+ands=%d l_hat=%d\n",l,pc+num_ands,l_hat);return 1;}
      if(bad||eb!=nb||lanes!=VGE_LANES||nb<=0){std::printf("[FAIL] schedule\n");return 1;} }

    auto hexb=[&](const char* s,int j)->int{ return (hexnib(s[2*j])<<4)|hexnib(s[2*j+1]); };
    MerlinTranscript mt("basic happy test transcript");
    { auto app=[&](const char* lbl, uint64_t v){ uint8_t b[8]; for(int i=0;i<8;i++)b[i]=(uint8_t)(v>>(8*i)); mt.append_message(lbl,b,8); };
      app("lambda: security parameter",128); app("p: field size",2);
      app("r: VOLE size parameter",8); app("tau: repetition parameter",16); }
    uint8_t sig[128]; mt.challenge_bytes("statement signature",sig,128);
    uint8_t mu[32]; shake128_dom(sig,128,0x01,mu,32);
    static uint8_t wb[L_MAX]; for(int k=0;k<l;k++) wb[k]=(uint8_t)wbits[k];
    uint8_t riv[32]; { Shake128Xof x; x.update(wb,l); x.update(mu,32); x.finalize(0x03,riv,32); }
    u128 root=le16(riv), iv=le16(riv+16);
    pt_init();
    const PT128 ptroot{root.lo,root.hi}; const PTIv PI=pt_iv(pt_to(PT128{iv.lo,iv.hi}));
    PTRef PR; { FILE* fa=open_first("proof_fs_dump.hex"); FILE* fb=open_first("vole_open_dump.hex"); pt_load_ref(fa,fb,PR); if(fa)std::fclose(fa); if(fb)std::fclose(fb); }
    const bool do_tail = !getenv("PT_NO_TAIL");
    PTCirc PC; { FILE* fg=open_first((std::string(CIRC)+"_gates.bin").c_str()); pt_load_circ(fg,PC); if(fg)std::fclose(fg); }
    int wit_mode = getenv("PT_WIT")? std::atoi(getenv("PT_WIT")) : 2;
    if(!PC.have || (int)(PC.pc+PC.na)!=l || (int)PC.pc!=pc) wit_mode=0;
    static uint8_t privb[L_MAX]; for(int k=0;k<pc;k++) privb[k]=(uint8_t)(int)private_bits[k>>9][k&511];
    int wit_bad=0, seed_bad=0, wit_n=0; double a_wit=0;
    struct WitOut { std::vector<uint8_t> w; uint8_t riv[32]; }; static WitOut wout[3]; for(auto& o: wout) o.w.assign(L_MAX,0);
    auto wit_compute=[&](int slot){ pt_extend(PC,privb,wout[slot].w.data()); pt_seed(wout[slot].w.data(),l,mu,wout[slot].riv); };
    std::mutex wit_mu; std::condition_variable wit_cv; int wit_req=-1; std::atomic<int> wit_done{-1}; bool wit_quit=false; std::thread wit_th;
    if(wit_mode==2) wit_th=std::thread([&]{ int seen=-1; for(;;){ int r;
            { std::unique_lock<std::mutex> lk(wit_mu); wit_cv.wait(lk,[&]{ return wit_quit||wit_req!=seen; }); if(wit_quit) return; r=wit_req; seen=r; }
            wit_compute(r%3); wit_done.store(r,std::memory_order_release); } });
    auto wit_kick=[&](int i){ if(wit_mode==2){ { std::lock_guard<std::mutex> lk(wit_mu); wit_req=i; } wit_cv.notify_one(); } };
    const uint8_t* curw=(const uint8_t*)wbits;

    auto dev=xrt::device(0); auto uuid=dev.load_xclbin(argv[1]);
    auto K0=xrt::kernel(dev,uuid,"commit_hash_half:{CH0}");
    auto K1=xrt::kernel(dev,uuid,"commit_hash_half:{CH1}");
    auto KG=xrt::kernel(dev,uuid,"vliw_gate_eval");
    auto bo=[&](xrt::kernel&K,size_t b,int g){ return xrt::bo(dev,b,K.group_id(g)); };
    const size_t VHALF=(size_t)HALF_FRACS*chunks*64;
    xrt::bo uS[2]={ bo(KG,(size_t)MAX_CHUNKS*64,5), bo(KG,(size_t)MAX_CHUNKS*64,5) };
    xrt::bo VS[2]={ bo(KG,(size_t)VFRACS*chunks*64,6), bo(KG,(size_t)VFRACS*chunks*64,6) };
    xrt::bo V0S[2]={ xrt::bo(VS[0],VHALF,0), xrt::bo(VS[1],VHALF,0) };
    xrt::bo V1S[2]={ xrt::bo(VS[0],VHALF,VHALF), xrt::bo(VS[1],VHALF,VHALF) };
    auto sd0=bo(K0,(size_t)HALF_LEAVES*16,12), u0 =bo(K0,(size_t)MAX_CHUNKS*64,13);
    auto c0 =bo(K0,(size_t)HALF_NCORR*chunks*64,16);
    auto ci0=bo(K0,(size_t)HALF_TAU*32,17), vt0=bo(K0,(size_t)HALF_VTILDA*32,18), ut =bo(K0,144,19);
    auto sd1=bo(K1,(size_t)HALF_LEAVES*16,12), u0_d=bo(K1,(size_t)MAX_CHUNKS*64,13), u_d=bo(K1,(size_t)MAX_CHUNKS*64,14);
    auto c1 =bo(K1,(size_t)HALF_NCORR*chunks*64,16);
    auto ci1=bo(K1,(size_t)HALF_TAU*32,17), vt1=bo(K1,(size_t)HALF_VTILDA*32,18), ut_d=bo(K1,144,19);
    auto ge_bnd=bo(KG,(size_t)nb*BSTRIDE,0), ge_pb=bo(KG,(size_t)PRIVATE_WORDS*64,3);
    auto ge_d  =bo(KG,(size_t)MAX_CHUNKS*64,9);
    auto ge_tm =bo(KG,(size_t)(num_ands+2+spill_slots)*64,10);
    xrt::bo ge_sp;
    try{ ge_sp=bo(KG,(size_t)4096,20); }catch(...){}
    auto ge_out=bo(KG,64,11);
    { auto* p=ge_bnd.map<uint8_t*>(); std::memset(p,0,(size_t)nb*BSTRIDE);
      for(int i=0;i<nb;i++){ vge_bundle_t b=bundles[i]; for(int j=0;j<24;j++) p[(size_t)i*BSTRIDE+j]=(uint8_t)b.range(8*j+7,8*j); } }
    std::memcpy(ge_pb.map<void*>(), private_bits, (size_t)PRIVATE_WORDS*64);
    ge_bnd.sync(XCL_BO_SYNC_BO_TO_DEVICE); ge_pb.sync(XCL_BO_SYNC_BO_TO_DEVICE);

    u128 r0{},r1{},r2{},r3{},s0{},s1{},chi{};
    uint8_t chall1_d[96]={0}, chid[16]={0};
    ap_uint<256> h_v=0, h_com=0;
    auto mk0=[&](int mode,int s){ xrt::run r(K0);
        r.set_arg(0,mode); r.set_arg(1,0); r.set_arg(2,root); r.set_arg(3,iv);
        r.set_arg(4,l); r.set_arg(5,l_hat);
        r.set_arg(6,r0); r.set_arg(7,r1); r.set_arg(8,r2); r.set_arg(9,r3);
        r.set_arg(10,s0); r.set_arg(11,s1);
        r.set_arg(12,sd0); r.set_arg(13,u0); r.set_arg(14,uS[s]); r.set_arg(15,V0S[s]);
        r.set_arg(16,c0); r.set_arg(17,ci0); r.set_arg(18,vt0); r.set_arg(19,ut);
        r.set_arg(24,V0S[s]); r.set_arg(25,uS[s]); return r; };
    auto mk1=[&](int mode,int s){ xrt::run r(K1);
        r.set_arg(0,mode); r.set_arg(1,1); r.set_arg(2,root); r.set_arg(3,iv);
        r.set_arg(4,l); r.set_arg(5,l_hat);
        r.set_arg(6,r0); r.set_arg(7,r1); r.set_arg(8,r2); r.set_arg(9,r3);
        r.set_arg(10,s0); r.set_arg(11,s1);
        r.set_arg(12,sd1); r.set_arg(13,u0_d); r.set_arg(14,u_d); r.set_arg(15,V1S[s]);
        r.set_arg(16,c1); r.set_arg(17,ci1); r.set_arg(18,vt1); r.set_arg(19,ut_d);
        r.set_arg(24,V1S[s]); r.set_arg(25,u_d); return r; };
    auto mkg=[&](int pass,int s){ xrt::run r(KG);
        r.set_arg(0,ge_bnd); r.set_arg(1,(pass==2)?0:nb); r.set_arg(2,num_ands);
        r.set_arg(3,ge_pb); r.set_arg(4,((pass==2)||pload_mode)?0:pc); r.set_arg(5,uS[s]); r.set_arg(6,VS[s]);
        r.set_arg(7,u128{0,0}); r.set_arg(8,chunks); r.set_arg(9,ge_d); r.set_arg(10,ge_tm);
        r.set_arg(11,ge_out); r.set_arg(12,pass);
        try{ r.set_arg(20,ge_tm); }catch(...){} return r; };
    xrt::run Rm0[2][2], Rm2[2][2], Rm3[2][2], G1r[2], G2r[2];
    for(int s=0;s<2;s++){ Rm0[0][s]=mk0(0,s); Rm2[0][s]=mk0(2,s); Rm3[0][s]=mk0(3,s);
                          Rm0[1][s]=mk1(0,s); Rm2[1][s]=mk1(2,s); Rm3[1][s]=mk1(3,s);
                          G1r[s]=mkg(1,s);    G2r[s]=mkg(2,s); }
    auto wit_get=[&](int i){
        if(!wit_mode) return; auto tw=now();
        if(wit_mode==1) wit_compute(i%3); else while(wit_done.load(std::memory_order_acquire)<i) _mm_pause();
        const WitOut& W=wout[i%3]; u128 rt=le16(W.riv), ivv=le16(W.riv+16); int s=i&1;
        for(xrt::run* r:{&Rm0[0][s],&Rm0[1][s],&Rm2[0][s],&Rm2[1][s],&Rm3[0][s],&Rm3[1][s]}){ r->set_arg(2,rt); r->set_arg(3,ivv); }
        a_wit+=ms(tw); wit_n++;
        if(std::memcmp(W.riv,riv,32)) seed_bad++;
        if(wit_n<=8 && std::memcmp(W.w.data(),wbits,(size_t)l)) wit_bad++; };
    auto set_rs=[&](int s){ for(xrt::run* r:{&Rm3[0][s],&Rm3[1][s]}){
        r->set_arg(6,r0); r->set_arg(7,r1); r->set_arg(8,r2); r->set_arg(9,r3);
        r->set_arg(10,s0); r->set_arg(11,s1); } };

    auto do_hcom=[&](){ for(auto* b:{&ci0,&ci1}) b->sync(XCL_BO_SYNC_BO_FROM_DEVICE);
        ap_uint<256> com16[16]; auto*q0=ci0.map<ap_uint<256>*>(),*q1=ci1.map<ap_uint<256>*>();
        for(int t2=0;t2<HALF_TAU;t2++){ com16[t2]=q0[t2]; com16[HALF_TAU+t2]=q1[t2]; }
        shake128_coms(com16,16,h_com); };
    auto do_chall1=[&](int s){
        for(auto* b:{&uS[s],&c0,&c1}) b->sync(XCL_BO_SYNC_BO_FROM_DEVICE);
        { auto* u0p=uS[s].map<uint8_t*>(); auto* c0p=c0.map<uint8_t*>(); auto* c1p=c1.map<uint8_t*>();
          for(int k=0;k<chunks;k++) for(int bb=0;bb<64;bb++){ uint8_t uv=u0p[(size_t)k*64+bb];
              for(int s=0;s<7;s++) c0p[(size_t)(s*chunks+k)*64+bb]^=uv;
              for(int s=0;s<8;s++) c1p[(size_t)(s*chunks+k)*64+bb]^=uv; } }
        Shake128Xof x; x.update(mu,32);
        uint8_t hcb[32]; for(int k2=0;k2<32;k2++) hcb[k2]=(uint8_t)h_com.range(8*k2+7,8*k2);
        x.update(hcb,32);
        static uint8_t corr[(15*(L_MAX+272))/8 + 16];
        { auto* c0p=c0.map<uint8_t*>(); auto* c1p=c1.map<uint8_t*>();
          const size_t slab=(size_t)chunks*64; size_t obit=0;
          for(int s=0;s<15;s++){ const uint8_t* base=(s<7)? c0p+(size_t)s*slab : c1p+(size_t)(s-7)*slab;
            int sh=(int)(obit&7); size_t ob=obit>>3;
            if(sh==0){ std::memcpy(corr+ob, base, (l_hat+7)/8); }
            else { uint8_t carry=corr[ob]&(uint8_t)((1u<<sh)-1);
                   for(int j=0;j<(l_hat+7)/8+1;j++){ uint8_t b=(j<(l_hat+7)/8)? base[j]:0;
                       corr[ob+j]=(uint8_t)(carry|(b<<sh)); carry=(uint8_t)(b>>(8-sh)); } }
            obit+=(size_t)l_hat; }
          x.update(corr, obit>>3); }
        uint8_t ivb[16]; std::memcpy(ivb,riv+16,16); x.update(ivb,16);
        x.finalize(0x02,chall1_d,96);
        r0=le16(chall1_d); r1=le16(chall1_d+16); r2=le16(chall1_d+32);
        r3=le16(chall1_d+48); s0=le16(chall1_d+64); s1=le16(chall1_d+80); };
    MerlinTranscript mt_chi=mt; PT128 vstar{0,0}, ustar{0,0}; PTOpen popen; uint8_t chall3[16]={0}; int ntail=0;
    auto do_chi=[&](int s){
        for(auto* b:{&vt0,&vt1,&ut}) b->sync(XCL_BO_SYNC_BO_FROM_DEVICE);
        uS[s].sync(XCL_BO_SYNC_BO_FROM_DEVICE);
        { ap_uint<256> vtf[72]; auto*p0=vt0.map<ap_uint<256>*>(),*p1=vt1.map<ap_uint<256>*>();
          for(int w=0;w<HALF_VTILDA;w++){ vtf[w]=p0[w]; vtf[HALF_VTILDA+w]=p1[w]; }
          shake128_coms(vtf,72,h_v); }
        MerlinTranscript m2=mt;
        { auto* utp=ut.map<uint8_t*>(); m2.append_message("u_tilda",utp,144); }
        { uint8_t hvb[32]; for(int k2=0;k2<32;k2++) hvb[k2]=(uint8_t)h_v.range(8*k2+7,8*k2);
          m2.append_message("h_V",hvb,32); }
        { static uint8_t db[L_MAX]; auto* up=uS[s].map<uint8_t*>();
          for(int k2=0;k2<l;k2++) db[k2]=(uint8_t)(curw[k2]^((up[(k2>>9)*64+((k2&511)>>3)]>>(k2&7))&1));
          m2.append_message("d: commitment to witness",db,l); }
        m2.challenge_bytes("chi_i: witness challenge",chid,16); mt_chi=m2;
        chi=le16(chid); };
    bool ok=true;
    auto check_proof=[&](int i){
        ge_out.sync(XCL_BO_SYNC_BO_FROM_DEVICE);
        ap_uint<128> a0=0,a1=0; auto*o=ge_out.map<uint8_t*>();
        for(int j=0;j<16;j++){ a0.range(8*j+7,8*j)=o[j]; a1.range(8*j+7,8*j)=o[16+j]; }
        bool p=(a0==exp0)&&(a1==exp1);
        if(do_tail){ PT128 A0=pt_from(a0), A1=pt_from(a1), bt{A0.lo^vstar.lo,A0.hi^vstar.hi}, at{A1.lo^ustar.lo,A1.hi^ustar.hi};
            uint8_t bb[16],ab[16],zb[16]={0}; pt_bytes(bt,bb); pt_bytes(at,ab);
            MerlinTranscript m3=mt_chi;
            m3.append_message("b~: degree 0 commitment",bb,16); m3.append_message("a~: degree 1 commitment",ab,16); m3.append_message("assert_zero commitment",zb,16);
            m3.challenge_bytes("decommitment challenge",chall3,16);
            pt_open(ptroot,PI,chall3,popen); ntail++;
            if(PR.have) p = p && pt_eq(vstar,PR.vstar) && pt_eq(ustar,PR.ustar) && pt_eq(bt,PR.b_tilde) && pt_eq(at,PR.a_tilde)
                            && std::memcmp(chall3,PR.chall3,16)==0 && pt_open_eq(popen,PR.open); }
        for(int j=0;j<96&&p;j++) if(chall1_d[j]!=hexb(chall1_hex,j)) p=false;
        for(int j=0;j<16&&p;j++) if(chid[j]!=hexb(chi_hex,15-j)) p=false;
        if(!p){ std::printf("[FAIL] proof %d (a0/a1/chall1/chi mismatch)\n",i); ok=false; } };

    double a_ggm=0,a_hash=0,a_chi=0,a_wg1=0,a_mask=0,a_p2=0,a_tail=0,a_wconv=0; auto T0=now(); wit_kick(0); wit_get(0); wit_kick(1); if(wit_mode) curw=wout[0].w.data();
    Rm0[0][0].start(); Rm0[1][0].start(); spin(Rm0[0][0]); spin(Rm0[1][0]); do_hcom();
    Rm2[0][0].start(); Rm2[1][0].start(); spin(Rm2[0][0]); spin(Rm2[1][0]);
    G1r[0].start(); int p1s=0; bool p1live=true;
    for(int i=0;i<NP;i++){
        int s=i&1, sn=(i+1)&1;
        auto tp=now(); wit_get(i+1); wit_kick(i+2); if(wit_mode) curw=wout[i%3].w.data(); Rm0[0][sn].start(); Rm0[1][sn].start();
        do_chall1(s);
        spin(Rm0[0][sn]); spin(Rm0[1][sn]); a_ggm+=ms(tp); tp=now();
        set_rs(s); Rm3[0][s].start(); Rm3[1][s].start();
        bool more=(i+1<NP);
        if(more){ Rm2[0][sn].start(); Rm2[1][sn].start(); }
        do_hcom();
        spin(Rm3[0][s]); spin(Rm3[1][s]); a_hash+=ms(tp); tp=now();
        do_chi(s); a_chi+=ms(tp); tp=now();
        if(p1live){ spin(G1r[p1s]); p1live=false; } a_wg1+=ms(tp); tp=now();
        G2r[s].set_arg(7,chi); G2r[s].start();
        if(do_tail){ VS[s].sync(XCL_BO_SYNC_BO_FROM_DEVICE);
            vstar=pt_vstar(VS[s].map<uint8_t*>(),chunks,l); ustar=pt_ustar(uS[s].map<uint8_t*>(),l); }
        a_mask+=ms(tp); tp=now();
        spin(G2r[s]); a_p2+=ms(tp); tp=now(); check_proof(i); a_tail+=ms(tp); tp=now();
        if(more){
            spin(Rm2[0][sn]); spin(Rm2[1][sn]); a_wconv+=ms(tp);
            G1r[sn].start(); p1s=sn; p1live=true;
        }
    }
    double total=ms(T0);

    std::printf("=== SOFTWARE-PIPELINED self-hosted prover (%s): %d proofs ===\n",CIRC,NP);
    std::printf("  total %.3f ms  ->  %.3f ms/proof  (%.0f proofs/s)\n", total, total/NP, 1000.0*NP/total);
    std::printf("  PROF per proof: GGM||chall1 %.3f | Hash %.3f | host chi %.3f | wait pass1 %.3f | masks under pass2 %.3f | rest of pass2 %.3f | check+chall3+open %.3f | wait Convert %.3f ms\n",a_ggm/NP,a_hash/NP,a_chi/NP,a_wg1/NP,a_mask/NP,a_p2/NP,a_tail/NP,a_wconv/NP);
    if(wit_mode==2){ { std::lock_guard<std::mutex> lk(wit_mu); wit_quit=true; } wit_cv.notify_one(); wit_th.join(); }
    std::printf("  witness: %s", wit_mode==0? "NOT computed (reference dump used)\n" : (wit_mode==1? "extended + seed derived ON THE SPINE" : "extended + seed derived on a HELPER THREAD, one proof ahead"));
    if(wit_mode){ std::printf(": %.3f ms/proof on the main thread; witness %s, seed %s\n", a_wit/(wit_n?wit_n:1), wit_bad?"MISMATCH":"== reference", seed_bad?"MISMATCH":"== reference"); if(wit_bad||seed_bad) ok=false; }
    std::printf("  proof tail: %s; reference for it: %s\n", do_tail?"masks + chall3 + opening computed for every proof":"SKIPPED (PT_NO_TAIL)", PR.have?"present, compared":"MISSING");
    std::printf("  (single-proof latency: ./host_prover <xclbin> 20 %s)\n", CIRC);
    std::printf("  [%s]\n", ok?((do_tail&&PR.have)?"PASS -- every proof: a0/a1, chall1, chi, v*/u*, b~/a~, chall3 and the opening == CPU prover":"PASS -- every proof's a0/a1 + chall1 + chi correct"):"FAIL");
    return ok?0:1;
}
