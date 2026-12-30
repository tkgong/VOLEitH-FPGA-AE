// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The VOLE-ocity Authors
#include <xrt/xrt_device.h>
#include <xrt/xrt_kernel.h>
#include <xrt/xrt_bo.h>
#include "ap_int.h"
#include "../src/shake.h"
#include "fs_transcript.h"
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

static const int L_MAX=65536, HALF_LEAVES=2048, HALF_TAU=8, HALF_FRACS=64,
                 HALF_NCORR=8, HALF_VTILDA=36, MAX_CHUNKS=(L_MAX+272+511)/512;
static const int VGE_LANES=4, VGE_LANE_BITS=48, VGE_BUNDLE_BITS=192,
                 VGE_MAX_BUNDLES=262144, PRIVATE_WORDS=(L_MAX>>9)+1 , VFRACS=128, BSTRIDE=32;
typedef ap_uint<VGE_BUNDLE_BITS> vge_bundle_t;
struct u128 { uint64_t lo, hi; };

static int pload_mode=0; static int hexnib(char c){ if(c>='0'&&c<='9')return c-'0'; if(c>='a'&&c<='f')return c-'a'+10; if(c>='A'&&c<='F')return c-'A'+10; return -1; }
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

struct WSet { char chi_hex[64]; char chall1_hex[256]; ap_uint<128> exp0, exp1; char* w; ap_uint<512>* pb; int l, l_hat, pc; u128 root, iv; uint8_t riv[32]; };
static std::string g_base;
static bool load_wset(int k, WSet& W){
    static std::string nm; nm=g_base+"_w"+std::to_string(k); const char* keep=CIRC; CIRC=nm.c_str();
    W.exp0=0; W.exp1=0; W.l=0; W.l_hat=0; W.pc=0; W.w=(char*)std::calloc(L_MAX,1); W.pb=new ap_uint<512>[PRIVATE_WORDS];
    for(int i=0;i<PRIVATE_WORDS;i++) W.pb[i]=0;
    bool good=false;
    do{ char rh[64],ih[64]; FILE* f=open_first("gateeval_rootiv.hex"); if(!f)break; std::fscanf(f,"%63s %63s %d",rh,ih,&W.l_hat); std::fclose(f);
        f=open_first("vole_hash_dump.hex"); if(!f)break; { int lcs; char s1[512],s2[128]; std::fscanf(f,"%d %255s %511s %127s",&lcs,W.chall1_hex,s1,s2); } std::fclose(f);
        f=open_first("gateeval_meta_dump.hex"); if(!f)break; { int ll=0; std::fscanf(f,"%d",&ll); if(ll<=0||ll>L_MAX){std::fclose(f);break;} W.l=ll; char h[64];
          std::fscanf(f,"%63s",h); std::memset(W.chi_hex,0,64); std::strncpy(W.chi_hex,h,63);
          std::fscanf(f,"%63s",h); for(const char* s=h;*s;s++){int d2=hexnib(*s); if(d2<0)continue; W.exp0=(W.exp0<<4)|ap_uint<128>(d2);}
          std::fscanf(f,"%63s",h); for(const char* s=h;*s;s++){int d2=hexnib(*s); if(d2<0)continue; W.exp1=(W.exp1<<4)|ap_uint<128>(d2);}
          for(int q=0;q<ll;q++){int x=0;std::fscanf(f,"%d",&x); W.w[q]=x&1;} } std::fclose(f);
        f=open_first((nm+"_conv_private.sieve").c_str()); if(!f)break; { char line[256];
          while(std::fgets(line,sizeof(line),f)){ int bit=-1; if(std::sscanf(line," <%d>;",&bit)==1){ if(W.pc>=PRIVATE_WORDS*512)break; if(bit&1) W.pb[W.pc>>9][W.pc&511]=1; W.pc++; } } } std::fclose(f);
        good=true; }while(0);
    CIRC=keep; return good; }

int main(int argc, char** argv){
    if(argc<2){ std::printf("usage: %s <prover.xclbin> [nproofs] [circuit=sha256]\n",argv[0]); return 1; }
    int NP=(argc>=3)? std::atoi(argv[2]) : 50;
    if(argc>=4) CIRC=argv[3];
    g_base=CIRC; static std::string c0name=g_base+"_w0"; CIRC=c0name.c_str();
    const int K=(argc>=5)? std::atoi(argv[4]) : 2; const char* MODE=(argc>=6)? argv[5] : "rand";
    const int FAULT=getenv("AB_FAULT")? std::atoi(getenv("AB_FAULT")) : 0;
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
    std::vector<WSet> sets(K);
    for(int k=0;k<K;k++){ if(!load_wset(k,sets[k])){ std::printf("[FAIL] witness set %d\n",k); return 1; }
        if(sets[k].l!=l||sets[k].l_hat!=l_hat||sets[k].pc!=pc){ std::printf("[FAIL] witness set %d dims\n",k); return 1; }
        static uint8_t wb2[L_MAX]; for(int q=0;q<l;q++) wb2[q]=(uint8_t)sets[k].w[q];
        uint8_t rv[32]; { Shake128Xof x; x.update(wb2,l); x.update(mu,32); x.finalize(0x03,rv,32); }
        sets[k].root=le16(rv); sets[k].iv=le16(rv+16); std::memcpy(sets[k].riv,rv,32); }
    std::vector<int> seq(NP+1);
    { uint32_t st=12345u; for(int i=0;i<=NP;i++){
        if(!std::strcmp(MODE,"alt")) seq[i]=i%K;
        else if(MODE[0]>='0'&&MODE[0]<='9') seq[i]=std::atoi(MODE)%K;
        else { st=st*1664525u+1013904223u; seq[i]=(int)((st>>16)%(uint32_t)K); } } }
    const char* curw=sets[seq[0]].w; const uint8_t* curiv=sets[seq[0]].riv;
    std::vector<double> tit(NP,0.0);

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
    std::vector<xrt::bo> pbS; for(int k=0;k<K;k++){ pbS.push_back(bo(KG,(size_t)PRIVATE_WORDS*64,3));
        std::memcpy(pbS[k].map<void*>(), sets[k].pb, (size_t)PRIVATE_WORDS*64); pbS[k].sync(XCL_BO_SYNC_BO_TO_DEVICE); }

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
        uint8_t ivb[16]; std::memcpy(ivb,curiv+16,16); x.update(ivb,16);
        x.finalize(0x02,chall1_d,96);
        r0=le16(chall1_d); r1=le16(chall1_d+16); r2=le16(chall1_d+32);
        r3=le16(chall1_d+48); s0=le16(chall1_d+64); s1=le16(chall1_d+80); };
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
        m2.challenge_bytes("chi_i: witness challenge",chid,16);
        chi=le16(chid); };
    bool ok=true; int nfail=0;
    auto arm=[&](int i,int s){
        const WSet& W=sets[(FAULT==2&&i>0)? seq[i-1] : seq[i]];
        for(xrt::run* r:{&Rm0[0][s],&Rm0[1][s],&Rm2[0][s],&Rm2[1][s],&Rm3[0][s],&Rm3[1][s]}){ r->set_arg(2,W.root); r->set_arg(3,W.iv); }
        G1r[s].set_arg(3,pbS[(FAULT==1&&i>0)? seq[i-1] : seq[i]]); };
    auto check_proof=[&](int i){
        ge_out.sync(XCL_BO_SYNC_BO_FROM_DEVICE);
        ap_uint<128> a0=0,a1=0; auto*o=ge_out.map<uint8_t*>();
        for(int j=0;j<16;j++){ a0.range(8*j+7,8*j)=o[j]; a1.range(8*j+7,8*j)=o[16+j]; }
        const WSet& W=sets[seq[i]]; bool p=(a0==W.exp0)&&(a1==W.exp1);
        for(int j=0;j<96&&p;j++) if(chall1_d[j]!=hexb(W.chall1_hex,j)) p=false;
        for(int j=0;j<16&&p;j++) if(chid[j]!=hexb(W.chi_hex,15-j)) p=false;
        if(!p){ if(nfail<4) std::printf("[FAIL] proof %d (witness %d after %d): a0/a1/chall1/chi mismatch\n",i,seq[i],i?seq[i-1]:-1); nfail++; ok=false; } };

    arm(0,0); auto T0=now();
    Rm0[0][0].start(); Rm0[1][0].start(); spin(Rm0[0][0]); spin(Rm0[1][0]); do_hcom();
    Rm2[0][0].start(); Rm2[1][0].start(); spin(Rm2[0][0]); spin(Rm2[1][0]);
    G1r[0].start(); int p1s=0; bool p1live=true;
    for(int i=0;i<NP;i++){
        int s=i&1, sn=(i+1)&1;
        auto ti=now(); arm(i+1,sn); curw=sets[seq[i]].w; curiv=sets[seq[i]].riv; Rm0[0][sn].start(); Rm0[1][sn].start();
        do_chall1(s);
        spin(Rm0[0][sn]); spin(Rm0[1][sn]);
        set_rs(s); Rm3[0][s].start(); Rm3[1][s].start();
        bool more=(i+1<NP);
        if(more){ Rm2[0][sn].start(); Rm2[1][sn].start(); }
        do_hcom();
        spin(Rm3[0][s]); spin(Rm3[1][s]);
        do_chi(s);
        if(p1live){ spin(G1r[p1s]); p1live=false; }
        G2r[s].set_arg(7,chi); G2r[s].start();
        spin(G2r[s]); check_proof(i);
        if(more){
            spin(Rm2[0][sn]); spin(Rm2[1][sn]);
            G1r[sn].start(); p1s=sn; p1live=true;
        }
        tit[i]=ms(ti);
    }
    double total=ms(T0);

    std::printf("=== SOFTWARE-PIPELINED self-hosted prover (%s): %d proofs ===\n",CIRC,NP);
    std::printf("  total %.3f ms  ->  %.3f ms/proof  (%.0f proofs/s)\n", total, total/NP, 1000.0*NP/total);
    { int tr=0; for(int i=1;i<NP;i++) if(seq[i]!=seq[i-1]) tr++;
      std::printf("  AB: witnesses=%d order=%s fault=%d | proofs whose predecessor had a different witness: %d | MISMATCHING PROOFS: %d of %d\n",K,MODE,FAULT,tr,nfail,NP);
      if(getenv("AB_CSV")){ FILE* f=std::fopen(getenv("AB_CSV"),"w"); if(f){ for(int i=0;i<NP;i++) std::fprintf(f,"%d,%d,%d,%.6f\n",i,seq[i],seq[i+1],tit[i]); std::fclose(f); } } }
    std::printf("  (single-proof latency: ./host_prover <xclbin> 20 %s)\n", CIRC);
    std::printf("  [%s]\n", ok?"PASS -- every proof's a0/a1 + chall1 + chi correct":"FAIL");
    return ok?0:1;
}
