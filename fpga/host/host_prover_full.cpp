// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The VOLE-ocity Authors
#include <xrt/xrt_device.h>
#include <xrt/xrt_kernel.h>
#include <xrt/xrt_bo.h>
#include "ap_int.h"
#include "../src/shake.h"
#include "../src/CommitHashHalf.h"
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
                 VGE_MAX_BUNDLES=1<<21, PRIVATE_WORDS=(L_MAX>>9)+1 , VFRACS=128,
                 BSTRIDE=32;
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
static char ubits_exp[L_MAX], wbits[L_MAX];
static ap_uint<128> vraw_exp[L_MAX];

int main(int argc, char** argv){
    if(argc<2){ std::printf("usage: %s <prover.xclbin> [iters] [circuit=sha256]\n",argv[0]); return 1; }
    int ITER=(argc>=3)? std::atoi(argv[2]) : 20;
    if(argc>=4) CIRC=argv[3];

    static char root_hex[64], iv_hex[64], chi_hex[64];
    int l_hat=0;
    { FILE* f=open_first("gateeval_rootiv.hex"); if(!f){std::printf("[FAIL] rootiv\n");return 1;}
      std::fscanf(f,"%63s %63s %d",root_hex,iv_hex,&l_hat); std::fclose(f); }
    int l=0;
    const int chunks=(l_hat+511)>>9;
    static char chall1_hex[256], ut_exp[512], hv_exp[128]; int lcs=0;
    { FILE* f=open_first("vole_hash_dump.hex"); if(!f){std::printf("[FAIL] vole_hash_dump\n");return 1;}
      std::fscanf(f,"%d",&lcs); std::fscanf(f,"%255s",chall1_hex); std::fscanf(f,"%511s",ut_exp); std::fscanf(f,"%127s",hv_exp); std::fclose(f); }
    { FILE* f=open_first("gateeval_uv_dump.hex"); if(!f){std::printf("[FAIL] uv_dump\n");return 1;}
      int ll=0; std::fscanf(f,"%d",&ll); char ub[8],lifted[64],raw[64];
      for(int k=0;k<ll;k++){ std::fscanf(f,"%7s %63s %63s",ub,lifted,raw);
        if(k<L_MAX){ ubits_exp[k]=(ub[0]=='1')?1:0;
          ap_uint<128> rv=0; { const char* s=raw; for(;*s;s++){int d2=hexnib(*s); if(d2<0)continue; rv=(rv<<4)|ap_uint<128>(d2);} }
          vraw_exp[k]=rv; } }
      std::fclose(f); }
    ap_uint<128> exp0=0, exp1=0;
    { FILE* f=open_first("gateeval_meta_dump.hex"); if(!f){std::printf("[FAIL] meta_dump\n");return 1;}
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
      std::fclose(f); if(pc<=0){std::printf("[FAIL] sieve empty\n");return 1;} }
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
      if(bad||eb!=nb||lanes!=VGE_LANES||nb<=0){std::printf("[FAIL] schedule parse\n");return 1;} }

    auto hexb=[&](const char* s,int j)->int{ return (hexnib(s[2*j])<<4)|hexnib(s[2*j+1]); };
    MerlinTranscript mt("basic happy test transcript");
    { auto app=[&](const char* lbl, uint64_t v){ uint8_t b[8]; for(int i=0;i<8;i++)b[i]=(uint8_t)(v>>(8*i)); mt.append_message(lbl,b,8); };
      app("lambda: security parameter",128); app("p: field size",2);
      app("r: VOLE size parameter",8); app("tau: repetition parameter",16); }
    uint8_t sig[128]; mt.challenge_bytes("statement signature",sig,128);
    uint8_t mu[32]; shake128_dom(sig,128,0x01,mu,32);
    static uint8_t wb[L_MAX]; for(int k=0;k<l;k++) wb[k]=(uint8_t)wbits[k];
    uint8_t riv[32]; { Shake128Xof x; x.update(wb,l); x.update(mu,32); x.finalize(0x03,riv,32); }
    bool ok=true;
    { int bad=0; for(int j=0;j<16;j++){ if(riv[j]!=hexb(root_hex,15-j)) bad++; if(riv[16+j]!=hexb(iv_hex,15-j)) bad++; }
      if(bad){std::printf("[FAIL] FS root/iv (%d)\n",bad); ok=false;} else std::printf("[ok] FS root/iv == swanky (self-hosted)\n"); }
    u128 root=le16(riv), iv=le16(riv+16);
    pt_init();
    const PT128 ptroot{root.lo,root.hi}; const PTIv PI=pt_iv(pt_to(PT128{iv.lo,iv.hi}));
    PTRef PR; { FILE* fa=open_first("proof_fs_dump.hex"); FILE* fb=open_first("vole_open_dump.hex"); pt_load_ref(fa,fb,PR); if(fa)std::fclose(fa); if(fb)std::fclose(fb); }
    const bool do_tail = !getenv("PT_NO_TAIL");
    PTCirc PC; { FILE* fg=open_first((std::string(CIRC)+"_gates.bin").c_str()); pt_load_circ(fg,PC); if(fg)std::fclose(fg); }
    int wit_mode = getenv("PT_WIT")? std::atoi(getenv("PT_WIT")) : 1;
    if(!PC.have || (int)(PC.pc+PC.na)!=l || (int)PC.pc!=pc) wit_mode=0;
    static uint8_t privb[L_MAX]; for(int k=0;k<pc;k++) privb[k]=(uint8_t)(int)private_bits[k>>9][k&511];
    int wit_bad=0, seed_bad=0, wit_n=0; double a_wit=0;
    static uint8_t wext[L_MAX]; uint8_t riv2[32]; const uint8_t* curw=(const uint8_t*)wbits;
    PT128 vstar{0,0}, ustar{0,0}, bt{0,0}, at{0,0}; PTOpen popen; uint8_t chall3[16]={0}; double t_mask=0, t_tail=0; int n_tail=0;

    auto dev=xrt::device(0); auto uuid=dev.load_xclbin(argv[1]);
    auto K0=xrt::kernel(dev,uuid,"commit_hash_half:{CH0}");
    auto K1=xrt::kernel(dev,uuid,"commit_hash_half:{CH1}");
    auto KG=xrt::kernel(dev,uuid,"vliw_gate_eval");
    auto bo=[&](xrt::kernel&K,size_t b,int g){ return xrt::bo(dev,b,K.group_id(g)); };
    auto u    =bo(KG,(size_t)MAX_CHUNKS*64,5);
    auto Vfull=bo(KG,(size_t)VFRACS*chunks*64,6);
    const size_t VHALF=(size_t)HALF_FRACS*chunks*64;
    xrt::bo V0(Vfull, VHALF, 0), V1(Vfull, VHALF, VHALF);
    auto sd0=bo(K0,(size_t)HALF_LEAVES*16,12), u0 =bo(K0,(size_t)MAX_CHUNKS*64,13);
    auto c0 =bo(K0,(size_t)HALF_NCORR*chunks*64,16);
    auto ci0=bo(K0,(size_t)HALF_TAU*32,17), vt0=bo(K0,(size_t)HALF_VTILDA*32,18), ut =bo(K0,192,19);
    auto sd1=bo(K1,(size_t)HALF_LEAVES*16,12), u0_d=bo(K1,(size_t)MAX_CHUNKS*64,13), u_d=bo(K1,(size_t)MAX_CHUNKS*64,14);
    auto c1 =bo(K1,(size_t)HALF_NCORR*chunks*64,16);
    auto ci1=bo(K1,(size_t)HALF_TAU*32,17), vt1=bo(K1,(size_t)HALF_VTILDA*32,18), ut_d=bo(K1,144,19);
    auto ge_bnd=bo(KG,(size_t)nb*BSTRIDE,0), ge_pb=bo(KG,(size_t)PRIVATE_WORDS*64,3);
    auto ge_d  =bo(KG,(size_t)MAX_CHUNKS*64,9);
    auto ge_tm =bo(KG,(size_t)(num_ands+2+spill_slots)*64,10);
    xrt::bo ge_sp;
    try{ ge_sp=bo(KG,(size_t)(num_ands+2+(spill_slots?spill_slots:1))*64,20); }catch(...){}
    auto ge_out=bo(KG,64,11);
    auto fsdb=bo(KG,(size_t)2*64,13), mst=bo(KG,(size_t)4*64,14);
    { std::memset(fsdb.map<void*>(),0,128); fsdb.sync(XCL_BO_SYNC_BO_TO_DEVICE); }
    {
      auto* p=mst.map<uint8_t*>(); std::memset(p,0,256);
      std::memcpy(p,mt.st,200); p[200]=(uint8_t)mt.pos; p[201]=(uint8_t)mt.pos_begin; p[202]=mt.cur_flags;
      mst.sync(XCL_BO_SYNC_BO_TO_DEVICE); }
    auto scr=bo(K0,(size_t)400*64,23);
    u128 mu_lo=le16(mu), mu_hi=le16(mu+16);
    uint32_t ep=0;
    { auto* p=ge_bnd.map<uint8_t*>(); std::memset(p,0,(size_t)nb*BSTRIDE);
      for(int i=0;i<nb;i++){ vge_bundle_t b=bundles[i]; for(int j=0;j<24;j++) p[(size_t)i*BSTRIDE+j]=(uint8_t)b.range(8*j+7,8*j); } }
    std::memcpy(ge_pb.map<void*>(), private_bits, (size_t)PRIVATE_WORDS*64);
    ge_bnd.sync(XCL_BO_SYNC_BO_TO_DEVICE); ge_pb.sync(XCL_BO_SYNC_BO_TO_DEVICE);

    u128 r0{},r1{},r2{},r3{},s0{},s1{},chi{};
    uint8_t chall1_d[96]={0}, chid[16]={0};
    ap_uint<256> h_v=0, h_com=0;

    auto mkr0=[&](int mode){ xrt::run r(K0);
        r.set_arg(0,mode); r.set_arg(1,0); r.set_arg(2,root); r.set_arg(3,iv);
        r.set_arg(4,l); r.set_arg(5,l_hat);
        r.set_arg(6,r0); r.set_arg(7,r1); r.set_arg(8,r2); r.set_arg(9,r3);
        r.set_arg(10,s0); r.set_arg(11,s1);
        r.set_arg(12,sd0); r.set_arg(13,u0); r.set_arg(14,u); r.set_arg(15,V0);
        r.set_arg(16,c0); r.set_arg(17,ci0); r.set_arg(18,vt0); r.set_arg(19,ut);
        r.set_arg(20,mu_lo); r.set_arg(21,mu_hi); r.set_arg(22,ep); r.set_arg(23,scr);
        r.set_arg(24,V0); r.set_arg(25,u); return r; };
    auto mkr1=[&](int mode){ xrt::run r(K1);
        r.set_arg(0,mode); r.set_arg(1,1); r.set_arg(2,root); r.set_arg(3,iv);
        r.set_arg(4,l); r.set_arg(5,l_hat);
        r.set_arg(6,r0); r.set_arg(7,r1); r.set_arg(8,r2); r.set_arg(9,r3);
        r.set_arg(10,s0); r.set_arg(11,s1);
        r.set_arg(12,sd1); r.set_arg(13,u0_d); r.set_arg(14,u_d); r.set_arg(15,V1);
        r.set_arg(16,c1); r.set_arg(17,ci1); r.set_arg(18,vt1); r.set_arg(19,ut_d);
        r.set_arg(20,mu_lo); r.set_arg(21,mu_hi); r.set_arg(22,ep); r.set_arg(23,scr);
        r.set_arg(24,V1); r.set_arg(25,u_d); return r; };
    xrt::run R0m0=mkr0(0), R0m2=mkr0(2), R0m3=mkr0(3), R0m4=mkr0(4), R0m5=mkr0(5);
    xrt::run R1m0=mkr1(0), R1m2=mkr1(2), R1m3=mkr1(3), R1m4=mkr1(4), R1m5=mkr1(5);
    const bool split = (std::getenv("VOLE_SPLIT") != nullptr);
    const bool g3    = (std::getenv("VOLE_G3")    != nullptr);
    const bool m5    = (std::getenv("VOLE_M5")    != nullptr);
    const bool m4    = !split && !m5;
    const bool g2    = !g3;
    auto poll_convert_done=[&](uint32_t e){
        for(;;){ scr.sync(XCL_BO_SYNC_BO_FROM_DEVICE,(size_t)6*64,0);
            auto* p=scr.map<uint8_t*>(); uint32_t dv,db;
            std::memcpy(&dv,p+(size_t)CH5_W_DBV*64,4); std::memcpy(&db,p+(size_t)CH5_W_DBB*64,4);
            if(dv>=e&&db>=e) return; } };
    auto mkg=[&](int pass){ xrt::run r(KG);
        r.set_arg(0,ge_bnd); r.set_arg(1,(pass==2)?0:nb); r.set_arg(2,num_ands);
        r.set_arg(3,ge_pb); r.set_arg(4,((pass==2)||pload_mode)?0:pc); r.set_arg(5,u); r.set_arg(6,Vfull);
        r.set_arg(7,u128{0,0}); r.set_arg(8,chunks); r.set_arg(9,ge_d); r.set_arg(10,ge_tm);
        r.set_arg(11,ge_out); r.set_arg(12,pass);
        r.set_arg(13,fsdb); r.set_arg(14,mst); r.set_arg(15,vt0); r.set_arg(16,vt1);
        r.set_arg(17,ut); r.set_arg(18,ge_d); r.set_arg(19,(unsigned)0);
        try{ r.set_arg(20,ge_tm); }catch(...){} return r; };
    xrt::run G1=mkg(1), G2=mkg(2), G3=mkg(3);
    auto set_rs=[&](){ for(xrt::run* r:{&R0m3,&R1m3}){
        r->set_arg(6,r0); r->set_arg(7,r1); r->set_arg(8,r2); r->set_arg(9,r3);
        r->set_arg(10,s0); r->set_arg(11,s1); } };

    bool dbg_timing=true;
    auto hcom_fold=[&](){
        for(auto* b:{&ci0,&ci1}) b->sync(XCL_BO_SYNC_BO_FROM_DEVICE);
        ap_uint<256> com16[16]; auto*q0=ci0.map<ap_uint<256>*>(),*q1=ci1.map<ap_uint<256>*>();
        for(int t2=0;t2<HALF_TAU;t2++){ com16[t2]=q0[t2]; com16[HALF_TAU+t2]=q1[t2]; }
        shake128_coms(com16,16,h_com); };
    MerlinTranscript mt_chi=mt;
    auto host_chi=[&](){
        for(auto* b:{&vt0,&vt1,&ut,&u}) b->sync(XCL_BO_SYNC_BO_FROM_DEVICE);
        { ap_uint<256> vtf[72]; auto*p0=vt0.map<ap_uint<256>*>(),*p1=vt1.map<ap_uint<256>*>();
          for(int w=0;w<HALF_VTILDA;w++){ vtf[w]=p0[w]; vtf[HALF_VTILDA+w]=p1[w]; }
          shake128_coms(vtf,72,h_v); }
        MerlinTranscript m2=mt;
        { auto* utp=ut.map<uint8_t*>(); m2.append_message("u_tilda",utp,144); }
        { uint8_t hvb[32]; for(int k2=0;k2<32;k2++) hvb[k2]=(uint8_t)h_v.range(8*k2+7,8*k2);
          m2.append_message("h_V",hvb,32); }
        { static uint8_t db[L_MAX]; auto* up=u.map<uint8_t*>();
          for(int k2=0;k2<l;k2++) db[k2]=(uint8_t)(curw[k2]^((up[(k2>>9)*64+((k2&511)>>3)]>>(k2&7))&1));
          m2.append_message("d: commitment to witness",db,l); }
        m2.challenge_bytes("chi_i: witness challenge",chid,16); mt_chi=m2;
        chi=le16(chid); };
    auto prove=[&](double t[4]){
        auto tp=now();
        if(wit_mode){ auto tw=now();
            pt_extend(PC,privb,wext); pt_seed(wext,l,mu,riv2); curw=wext;
            u128 rt=le16(riv2), ivv=le16(riv2+16);
            for(xrt::run* r:{&R0m0,&R1m0,&R0m2,&R1m2,&R0m3,&R1m3,&R0m4,&R1m4}){ r->set_arg(2,rt); r->set_arg(3,ivv); }
            a_wit+=ms(tw); wit_n++;
            if(std::memcmp(riv2,riv,32)) seed_bad++;
            if(std::memcmp(wext,wbits,(size_t)l)) wit_bad++; }
        if(split){
            R0m0.start(); R1m0.start(); spin(R0m0); spin(R1m0);
            t[0]=ms(tp);
            tp=now();
            R0m2.start(); R1m2.start();
            hcom_fold();
            spin(R0m2); spin(R1m2);
            t[1]=ms(tp);
        } else if(m4){
            R0m4.start(); R1m4.start(); spin(R0m4); spin(R1m4);
            t[0]=ms(tp); t[1]=0.0;
        } else {
            ep++; R0m5.set_arg(22,ep); R1m5.set_arg(22,ep);
            R0m5.start(); R1m5.start();
            poll_convert_done(ep);
            t[0]=ms(tp); t[1]=0.0;
            tp=now();
            G1.start();
            auto ts5=now();
            spin(R0m5); spin(R1m5); double d_dev=ms(ts5); ts5=now();
            spin(G1); double d_g1t=ms(ts5);
            scr.sync(XCL_BO_SYNC_BO_FROM_DEVICE,(size_t)6*64,0);
            { auto* p=scr.map<uint8_t*>(); std::memcpy(chall1_d,p+(size_t)CH5_W_CH1*64,96); }
            if(dbg_timing) std::fprintf(stderr,"[t3/m5] dev(chall1+hash tail)=%.3f g1_tail=%.3f\n",d_dev,d_g1t);
            t[2]=ms(tp);
        }
        if(split||m4){
        static const bool vole_serial = getenv("VOLE_SERIAL") != nullptr;
        tp=now();
        if(!vole_serial) G1.start();
        auto ts=now();
        if(!split) hcom_fold();
        for(auto* b:{&u,&c0,&c1}) b->sync(XCL_BO_SYNC_BO_FROM_DEVICE);
        double d_sync=ms(ts); ts=now();
        { auto* u0p=u.map<uint8_t*>(); auto* c0p=c0.map<uint8_t*>(); auto* c1p=c1.map<uint8_t*>();
          for(int k=0;k<chunks;k++) for(int bb=0;bb<64;bb++){ uint8_t uv=u0p[(size_t)k*64+bb];
              for(int s=0;s<7;s++) c0p[(size_t)(s*chunks+k)*64+bb]^=uv;
              for(int s=0;s<8;s++) c1p[(size_t)(s*chunks+k)*64+bb]^=uv; } }
        { Shake128Xof x; x.update(mu,32);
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
          x.finalize(0x02,chall1_d,96); }
        double d_chal=ms(ts); ts=now();
        r0=le16(chall1_d); r1=le16(chall1_d+16); r2=le16(chall1_d+32);
        r3=le16(chall1_d+48); s0=le16(chall1_d+64); s1=le16(chall1_d+80);
        set_rs();
        R0m3.start(); R1m3.start();
        spin(R0m3); spin(R1m3); double d_hash=ms(ts); ts=now();
        if(vole_serial) G1.start();
        spin(G1); double d_g1tail=ms(ts);
        if(dbg_timing) std::fprintf(stderr,"[t3] sync=%.3f xor+chall1=%.3f hash=%.3f g1_tail=%.3f\n",d_sync,d_chal,d_hash,d_g1tail);
        t[2]=ms(tp);
        }
        tp=now();
        if(split||g2){
            host_chi();
            G2.set_arg(7,chi);
            if(dbg_timing){ double d_host=ms(tp); auto tg=now();
                G2.start(); spin(G2);
                std::fprintf(stderr,"[t4] host(chi round)=%.3f pass2=%.3f\n",d_host,ms(tg)); }
            else { G2.start();
                if(do_tail){ auto tm=now();
                    Vfull.sync(XCL_BO_SYNC_BO_FROM_DEVICE);
                    vstar=pt_vstar(Vfull.map<uint8_t*>(),chunks,l); ustar=pt_ustar(u.map<uint8_t*>(),l); t_mask+=ms(tm); }
                spin(G2);
                if(do_tail){ auto tm=now();
                    ge_out.sync(XCL_BO_SYNC_BO_FROM_DEVICE);
                    ap_uint<128> a0=0,a1=0; auto*o=ge_out.map<uint8_t*>();
                    for(int j=0;j<16;j++){ a0.range(8*j+7,8*j)=o[j]; a1.range(8*j+7,8*j)=o[16+j]; }
                    PT128 A0=pt_from(a0), A1=pt_from(a1); bt=PT128{A0.lo^vstar.lo,A0.hi^vstar.hi}; at=PT128{A1.lo^ustar.lo,A1.hi^ustar.hi};
                    uint8_t bb[16],ab[16],zb[16]={0}; pt_bytes(bt,bb); pt_bytes(at,ab);
                    MerlinTranscript m3=mt_chi;
                    m3.append_message("b~: degree 0 commitment",bb,16); m3.append_message("a~: degree 1 commitment",ab,16); m3.append_message("assert_zero commitment",zb,16);
                    m3.challenge_bytes("decommitment challenge",chall3,16);
                    pt_open(ptroot,PI,chall3,popen); t_tail+=ms(tm); n_tail++; } }
            t[3]=ms(tp);
        } else {
            ep++;
            G3.set_arg(19,ep);
            { auto* p=fsdb.map<uint8_t*>(); std::memcpy(p,&ep,4); }
            fsdb.sync(XCL_BO_SYNC_BO_TO_DEVICE,(size_t)64,0);
            G3.start();
            if(dbg_timing){ auto tg=now(); spin(G3);
                std::fprintf(stderr,"[t4/g3] dev(chi round + pass2)=%.3f\n",ms(tg)); }
            else spin(G3);
            t[3]=ms(tp);
            host_chi();
        }
        dbg_timing=false;
    };

    double t[4]; prove(t);
    double a0t=0,a1t=0,a2t=0,a3t=0;
    for(int it=0; it<ITER; it++){ prove(t); a0t+=t[0]; a1t+=t[1]; a2t+=t[2]; a3t+=t[3]; }
    a0t/=ITER; a1t/=ITER; a2t/=ITER; a3t/=ITER;

    double b_ggm=0,b_conv=0,b_hash=0,b_ge1=0,b_ge2=0,b_m4=0;
    double x_ci=0,x_u0c=0,x_vtu=0,x_out=0, h_hcom=0,h_chal=0,h_chi=0;
    const int NB=10;
    double b_m5=0,b_ge3=0;
    for(int it=0; it<NB; it++){
        auto tp=now();
        if(m5){ ep++; R0m5.set_arg(22,ep); R1m5.set_arg(22,ep);
        R0m5.start(); R1m5.start(); spin(R0m5); spin(R1m5);        b_m5  +=ms(tp); } tp=now();
        R0m4.start(); R1m4.start(); spin(R0m4); spin(R1m4);        b_m4  +=ms(tp); tp=now();
        R0m0.start(); R1m0.start(); spin(R0m0); spin(R1m0);        b_ggm +=ms(tp); tp=now();
        for(auto* b:{&ci0,&ci1}) b->sync(XCL_BO_SYNC_BO_FROM_DEVICE); x_ci+=ms(tp); tp=now();
        { ap_uint<256> com16[16]; auto*q0=ci0.map<ap_uint<256>*>(),*q1=ci1.map<ap_uint<256>*>();
          for(int t2=0;t2<HALF_TAU;t2++){ com16[t2]=q0[t2]; com16[HALF_TAU+t2]=q1[t2]; }
          shake128_coms(com16,16,h_com); }                         h_hcom+=ms(tp); tp=now();
        R0m2.start(); R1m2.start(); spin(R0m2); spin(R1m2);        b_conv+=ms(tp); tp=now();
        for(auto* b:{&u,&c0,&c1}) b->sync(XCL_BO_SYNC_BO_FROM_DEVICE); x_u0c+=ms(tp); tp=now();
        { auto* u0p=u.map<uint8_t*>(); auto* c0p=c0.map<uint8_t*>(); auto* c1p=c1.map<uint8_t*>();
          for(int k=0;k<chunks;k++) for(int bb=0;bb<64;bb++){ uint8_t uv=u0p[(size_t)k*64+bb];
              for(int s=0;s<7;s++) c0p[(size_t)(s*chunks+k)*64+bb]^=uv;
              for(int s=0;s<8;s++) c1p[(size_t)(s*chunks+k)*64+bb]^=uv; }
          Shake128Xof x; x.update(mu,32);
          uint8_t hcb[32]; for(int k2=0;k2<32;k2++) hcb[k2]=(uint8_t)h_com.range(8*k2+7,8*k2);
          x.update(hcb,32);
          static uint8_t corr[(15*(L_MAX+272))/8 + 16];
          { const size_t slab=(size_t)chunks*64; size_t obit=0;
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
          r3=le16(chall1_d+48); s0=le16(chall1_d+64); s1=le16(chall1_d+80); } h_chal+=ms(tp); tp=now();
        set_rs(); R0m3.start(); R1m3.start(); spin(R0m3); spin(R1m3); b_hash+=ms(tp); tp=now();
        G1.start(); spin(G1);                                      b_ge1 +=ms(tp); tp=now();
        for(auto* b:{&vt0,&vt1,&ut,&u}) b->sync(XCL_BO_SYNC_BO_FROM_DEVICE); x_vtu+=ms(tp); tp=now();
        { ap_uint<256> vtf[72]; auto*p0=vt0.map<ap_uint<256>*>(),*p1=vt1.map<ap_uint<256>*>();
          for(int w=0;w<HALF_VTILDA;w++){ vtf[w]=p0[w]; vtf[HALF_VTILDA+w]=p1[w]; }
          shake128_coms(vtf,72,h_v);
          MerlinTranscript m2=mt;
          { auto* utp=ut.map<uint8_t*>(); m2.append_message("u_tilda",utp,144); }
          { uint8_t hvb[32]; for(int k2=0;k2<32;k2++) hvb[k2]=(uint8_t)h_v.range(8*k2+7,8*k2);
            m2.append_message("h_V",hvb,32); }
          { static uint8_t db[L_MAX]; auto* up=u.map<uint8_t*>();
            for(int k2=0;k2<l;k2++) db[k2]=(uint8_t)(curw[k2]^((up[(k2>>9)*64+((k2&511)>>3)]>>(k2&7))&1));
            m2.append_message("d: commitment to witness",db,l); }
          m2.challenge_bytes("chi_i: witness challenge",chid,16); mt_chi=m2;
          chi=le16(chid); }                                        h_chi +=ms(tp); tp=now();
        G2.set_arg(7,chi); G2.start(); spin(G2);                   b_ge2 +=ms(tp); tp=now();
        if(g3){ ep++; G3.set_arg(19,ep);
        { auto* pp=fsdb.map<uint8_t*>(); std::memcpy(pp,&ep,4); }
        fsdb.sync(XCL_BO_SYNC_BO_TO_DEVICE,(size_t)64,0);
        G3.start(); spin(G3);                                      b_ge3 +=ms(tp); } tp=now();
        for(auto* b:{&ge_d,&ge_out}) b->sync(XCL_BO_SYNC_BO_FROM_DEVICE); x_out+=ms(tp);
    }
    auto avg=[&](double& v){ v/=NB; };
    for(double* v:{&b_ggm,&b_conv,&b_hash,&b_ge1,&b_ge2,&b_m4,&b_m5,&b_ge3,&x_ci,&x_u0c,&x_vtu,&x_out,&h_hcom,&h_chal,&h_chi}) avg(*v);
    const double kB=1.0/1024.0;
    double byt_u0c=(size_t)chunks*64 + 2.0*HALF_NCORR*chunks*64;
    double byt_vtu=2.0*HALF_VTILDA*32 + 144 + (size_t)chunks*64;
    double byt_out=(size_t)chunks*64 + 64;
    double c_sum=b_ggm+b_conv+b_hash+b_ge1+b_ge2, x_sum=x_ci+x_u0c+x_vtu+x_out, h_sum=h_hcom+h_chal+h_chi;
    std::printf("\n--- component breakdown (%s), SERIALIZED, avg of %d ---\n",CIRC,NB);
    std::printf("  compute  GGM+coms (mode0, 2 CUs)     : %7.3f ms\n", b_ggm);
    std::printf("  compute  Convert  (mode2, 2 CUs)     : %7.3f ms\n", b_conv);
    std::printf("  compute  GGM+Convert MERGED (mode4)  : %7.3f ms  (vs split %.3f)\n", b_m4, b_ggm+b_conv);
    std::printf("  compute  FULL COMMIT (mode5, dev FS) : %7.3f ms  (vs m4+chall1+hash %.3f)\n", b_m5, b_m4+h_chal+b_hash);
    std::printf("  compute  VOLEHash (mode3, 2 CUs)     : %7.3f ms\n", b_hash);
    std::printf("  compute  GateEval pass1 (eval+d+spill): %6.3f ms\n", b_ge1);
    std::printf("  compute  GateEval pass2 (chi accum)  : %7.3f ms\n", b_ge2);
    std::printf("  compute  GateEval pass3 (DEV chi+acc) : %6.3f ms  (vs host chi+pass2 %.3f)\n", b_ge3, h_chi+b_ge2);
    std::printf("  pcie-d2h coms ci0+ci1   (%6.1f KB)   : %7.3f ms\n", 2*HALF_TAU*32*kB, x_ci);
    std::printf("  pcie-d2h u0+corrections (%6.1f KB)   : %7.3f ms\n", byt_u0c*kB, x_u0c);
    std::printf("  pcie-d2h vt+ut+u        (%6.1f KB)   : %7.3f ms\n", byt_vtu*kB, x_vtu);
    std::printf("  pcie-d2h d+a0/a1 out    (%6.1f KB)   : %7.3f ms\n", byt_out*kB, x_out);
    std::printf("  host     h_com fold                  : %7.3f ms\n", h_hcom);
    std::printf("  host     chall1 (xor+SHAKE corr)     : %7.3f ms\n", h_chal);
    std::printf("  host     chi round (h_V+merlin+d)    : %7.3f ms\n", h_chi);
    std::printf("  SUM compute %.3f + pcie %.3f + host %.3f = %.3f ms (serialized; overlapped total %.3f)\n",
                c_sum,x_sum,h_sum,c_sum+x_sum+h_sum,a0t+a1t+a2t+a3t);
    std::printf("  hbm-internal handoff (inside kernel time, never crosses PCIe):\n");
    std::printf("    u %zu B + V %zu B (Convert->GateEval) + terms %zu B (GE pass1->pass2)\n",
                (size_t)chunks*64, (size_t)VFRACS*chunks*64, (size_t)((num_ands+1)/2+1)*64);

    for(auto* b:{&ge_d,&ge_out}) b->sync(XCL_BO_SYNC_BO_FROM_DEVICE);
    Vfull.sync(XCL_BO_SYNC_BO_FROM_DEVICE);
    { int bad=0; for(int j=0;j<96;j++) if(chall1_d[j]!=hexb(chall1_hex,j)) bad++;
      if(bad){std::printf("[FAIL] FS chall1 (%d/96)\n",bad);ok=false;} else std::printf("[ok] FS chall1 == swanky (self-hosted)\n"); }
    if(m5){
      scr.sync(XCL_BO_SYNC_BO_FROM_DEVICE,(size_t)6*64,0);
      auto* p=scr.map<uint8_t*>(); int bad=0;
      for(int j=0;j<96;j++) if(p[(size_t)CH5_W_CH1*64+j]!=(uint8_t)hexb(chall1_hex,j)) bad++;
      if(bad){std::printf("[FAIL] DEVICE chall1 (%d/96)\n",bad);ok=false;}
      else std::printf("[ok] DEVICE chall1 == swanky (computed ON-CHIP, mode 5)\n"); }
    { int bad=0; for(int j=0;j<16;j++) if(chid[j]!=hexb(chi_hex,15-j)) bad++;
      if(bad){std::printf("[FAIL] FS chi (%d/16)\n",bad);ok=false;} else std::printf("[ok] FS chi == swanky (self-hosted)\n"); }
    if(g3){ fsdb.sync(XCL_BO_SYNC_BO_FROM_DEVICE,(size_t)128,0); auto* p=fsdb.map<uint8_t*>(); int bad=0;
      for(int j=0;j<16;j++) if(p[64+j]!=(uint8_t)hexb(chi_hex,15-j)) bad++;
      if(bad){std::printf("[FAIL] DEVICE chi (%d/16)\n",bad);ok=false;}
      else std::printf("[ok] DEVICE chi == swanky (computed ON-CHIP, ge pass 3)\n"); }
    { auto*up=u.map<uint8_t*>(); int bad=0;
      for(int k=0;k<l;k++){ int g=(up[(k>>9)*64+((k&511)>>3)]>>(k&7))&1; if(g!=ubits_exp[k])bad++; }
      if(bad){std::printf("[FAIL] u (%d)\n",bad);ok=false;} else std::printf("[ok] u == swanky\n"); }
    { auto*vp=Vfull.map<ap_uint<512>*>(); long bad=0;
      for(int k=0;k<l;k++){ int ch=k>>9, bit=k&511;
        for(int fr=0;fr<VFRACS;fr++) if(vp[(size_t)fr*chunks+ch][bit]!=vraw_exp[k][fr]) bad++; }
      if(bad){std::printf("[FAIL] V (%ld)\n",bad);ok=false;} else std::printf("[ok] V (128x%d) == swanky\n",l); }
    { auto*utp=ut.map<uint8_t*>(); int bad=0;
      for(int i=0;i<144;i++){int hi=hexnib(ut_exp[2*i]),lo=hexnib(ut_exp[2*i+1]); if(utp[i]!=((hi<<4)|lo))bad++;}
      if(bad){std::printf("[FAIL] u_tilda (%d)\n",bad);ok=false;} else std::printf("[ok] u_tilda == swanky (hash ran with DERIVED chall1)\n"); }
    { int bad=0; for(int k=0;k<32;k++){int hi=hexnib(hv_exp[2*k]),lo=hexnib(hv_exp[2*k+1]); if((int)h_v.range(8*k+7,8*k)!=((hi<<4)|lo))bad++;}
      if(bad){std::printf("[FAIL] h_V\n");ok=false;} else std::printf("[ok] h_V == swanky\n"); }
    { ap_uint<128> a0=0,a1=0; auto*o=ge_out.map<uint8_t*>();
      for(int j=0;j<16;j++){ a0.range(8*j+7,8*j)=o[j]; a1.range(8*j+7,8*j)=o[16+j]; }
      if(a0!=exp0){std::printf("[FAIL] a0_tilde\n");ok=false;} else std::printf("[ok] a0_tilde == swanky (chi-split, DERIVED chi)\n");
      if(a1!=exp1){std::printf("[FAIL] a1_tilde\n");ok=false;} else std::printf("[ok] a1_tilde == swanky (chi-split, DERIVED chi)\n"); }
    { auto*dp=ge_d.map<uint8_t*>(); int bad=0;
      for(int k=0;k<l;k++){ int g=(dp[(k>>9)*64+((k&511)>>3)]>>(k&7))&1; if(g!=(wbits[k]^ubits_exp[k]))bad++; }
      if(bad){std::printf("[FAIL] d (%d)\n",bad);ok=false;} else std::printf("[ok] d == swanky (ge pass1)\n"); }

    if(do_tail){
      if(!PR.have){ std::printf("[FAIL] no reference for the proof tail (proof_fs_dump.hex / vole_open_dump.hex)\n"); ok=false; }
      else {
        auto ck=[&](bool c,const char* w){ if(c) std::printf("[ok] %s == swanky\n",w); else { std::printf("[FAIL] %s\n",w); ok=false; } };
        ck(pt_eq(vstar,PR.vstar),"v* (mask, from V[l..l+128) read off the device)"); ck(pt_eq(ustar,PR.ustar),"u* (mask)");
        ck(pt_eq(bt,PR.b_tilde),"b~ = a0 + v*"); ck(pt_eq(at,PR.a_tilde),"a~ = a1 + u*");
        ck(std::memcmp(chall3,PR.chall3,16)==0,"chall3 (decommitment challenge)");
        ck(pt_open_eq(popen,PR.open),"opening: 16 x (8 siblings + hidden-leaf commitment)"); }
      std::printf("  proof tail per proof: masks %.3f ms (overlapped with pass 2) + b~/a~/chall3/opening %.3f ms (after pass 2)\n", t_mask/(n_tail?n_tail:1), t_tail/(n_tail?n_tail:1)); }
    else std::printf("  proof tail SKIPPED (PT_NO_TAIL)\n");
    if(wit_mode){ std::printf("%s extended witness (host plain evaluation) %s reference\n", wit_bad?"[FAIL]":"[ok]", wit_bad?"!=":"==");
        std::printf("%s seed (root, iv) derived from it %s reference\n", seed_bad?"[FAIL]":"[ok]", seed_bad?"!=":"=="); if(wit_bad||seed_bad) ok=false;
        std::printf("  witness extension + seed per proof: %.3f ms (before the commit, inside the total)\n", a_wit/(wit_n?wit_n:1)); }
    else std::printf("  witness NOT computed by the host (reference dump used)\n");
    std::printf("\n=== SELF-HOSTED VOLEitH PROVER (%s) on U280 -- avg of %d iters, warm ===\n",CIRC,ITER);
    std::printf("  real Fiat-Shamir: chall1 + chi derived on host mid-proof (dumps = assertions)\n");
    if(split){
    std::printf("  [1] GGM+coms + h_com                 : %7.3f ms\n", a0t);
    std::printf("  [2] Convert (mode 2, 2 SLRs)         : %7.3f ms\n", a1t);
    } else if(m4){
    std::printf("  [1+2] commit front (mode4 GGM+Conv)  : %7.3f ms  (h_com folded in [3])\n", a0t);
    } else {
    std::printf("  [1+2] mode5 GGM+Conv (to ge-gate)    : %7.3f ms  (chall1 ON-DEVICE)\n", a0t);
    }
    std::printf("  [3] OVERLAP ge-pass1 || chall1+Hash  : %7.3f ms\n", a2t);
    std::printf("  [4] chi round + ge-pass2 (accumulate): %7.3f ms\n", a3t);
    std::printf("  TOTAL prover latency                 : %7.3f ms\n", a0t+a1t+a2t+a3t);
    std::printf("  [%s]\n", ok?"PASS -- self-hosted FS, all outputs identical to swanky":"FAIL");
    return ok?0:1;
}
