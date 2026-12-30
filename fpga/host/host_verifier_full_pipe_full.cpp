// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The VOLE-ocity Authors
#include <xrt/xrt_device.h>
#include <xrt/xrt_kernel.h>
#include <xrt/xrt_bo.h>
#include "ap_int.h"
#include "../src/superfield.h"
#include "../src/gf128.h"
#include "../src/PRG.h"
#include "../src/GgmDual.h"
#include "../src/shake.h"
#include "fs_transcript.h"
#include "proof_tail.h"
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

static int pload_mode=0;
static const int L_MAX=1<<20, HALF_LEAVES=2048, HALF_TAU=8, HALF_FRACS=64,
                 HALF_NCORR=8, MAX_CHUNKS=(L_MAX+272+511)/512;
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
static u128 tou(ap_uint<128> x){ u128 v; v.lo=(uint64_t)x.range(63,0); v.hi=(uint64_t)x.range(127,64); return v; }
static ap_uint<128> parse_hex128(const char* s){ if(s[0]=='0'&&(s[1]=='x'||s[1]=='X'))s+=2; ap_uint<128> v=0; for(;*s;s++){int d=hexnib(*s); if(d<0)continue; v=(v<<4)|ap_uint<128>(d);} return v; }
static void encode_lane(vge_bundle_t& b,int lane,int op,int s0b,int s0a,int s1b,int s1a,int cst,int dst){
    ap_uint<VGE_LANE_BITS> f=0; if(op>=4){f[40]=1;op-=3;} f.range(1,0)=op; f.range(3,2)=s0b; f.range(14,4)=s0a;
    f.range(16,15)=s1b; f.range(27,17)=s1a; f[28]=cst; f.range(39,29)=dst;
    b.range(VGE_LANE_BITS*lane+VGE_LANE_BITS-1, VGE_LANE_BITS*lane)=f; }

static ap_uint<128> INV[128];
static void build_inverse(){
    ap_uint<128> A[128], I[128];
    for(int i=0;i<128;i++){ A[i]=F8_16_TO_F128[i]; I[i]=ap_uint<128>(1)<<i; }
    for(int col=0; col<128; col++){
        int piv=-1; for(int r=col;r<128;r++) if(A[r][col]){piv=r;break;}
        if(piv<0){ std::printf("[FAIL] singular lift\n"); std::exit(2); }
        if(piv!=col){ ap_uint<128> t=A[piv];A[piv]=A[col];A[col]=t; t=I[piv];I[piv]=I[col];I[col]=t; }
        for(int r=0;r<128;r++) if(r!=col && A[r][col]){ A[r]^=A[col]; I[r]^=I[col]; } }
    for(int i=0;i<128;i++) INV[i]=I[i];
}
static ap_uint<128> matvec(const ap_uint<128>* M, ap_uint<128> x){
    ap_uint<128> o=0; for(int i=0;i<128;i++) o[i]=(M[i]&x).xor_reduce(); return o; }

static vge_bundle_t bundles[VGE_MAX_BUNDLES];
static char wbits[L_MAX], ubits[L_MAX];
static ap_uint<128> node[VC_DEPTH+1][GGM_HALF_TAU*VC_LEAVES_PER];
static ap_uint<128> pdecom[2][GGM_HALF_TAU*VC_DEPTH];
static unsigned char dsel[2][GGM_HALF_TAU];

int main(int argc,char** argv){
    if(argc<2){ std::printf("usage: %s <prover.xclbin> [iters] [circuit]\n",argv[0]); return 1; }
    int NP=(argc>=3)?std::atoi(argv[2]):50;
    if(argc>=4) CIRC=argv[3];
    build_inverse();

    ap_uint<128> root=0, iv=0; int l_hat=0;
    { FILE* f=open_first("gateeval_rootiv.hex"); if(!f){std::printf("[FAIL] rootiv\n");return 1;}
      char r[64],i[64]; std::fscanf(f,"%63s %63s %d",r,i,&l_hat); root=parse_hex128(r); iv=parse_hex128(i); std::fclose(f); }
    const int chunks=(l_hat+511)>>9;
    if(l_hat<=272||l_hat>L_MAX+272||chunks>MAX_CHUNKS){std::printf("[FAIL] l_hat=%d out of range (L_MAX=%d)\n",l_hat,L_MAX);return 1;}
    { FILE* f=open_first("gateeval_uv_dump.hex"); if(!f){std::printf("[FAIL] uv\n");return 1;}
      int ll=0; std::fscanf(f,"%d",&ll); char ub[8],lifted[64],raw[64];
      for(int k=0;k<ll;k++){ std::fscanf(f,"%7s %63s %63s",ub,lifted,raw);
        if(k<L_MAX) ubits[k]=(ub[0]=='1')?1:0; } std::fclose(f); }
    int lcs=0; static char chall1_hex[256], ut_exp[512], hv_exp[128];
    { FILE* f=open_first("vole_hash_dump.hex"); if(!f){std::printf("[FAIL] vole_hash_dump\n");return 1;}
      std::fscanf(f,"%d %255s %511s %127s",&lcs,chall1_hex,ut_exp,hv_exp); std::fclose(f); }
    auto hexb2=[&](const char* s2,int j)->int{ return (hexnib(s2[2*j])<<4)|hexnib(s2[2*j+1]); };
    static uint8_t ut_bits[144]; for(int r=0;r<144;r++) ut_bits[r]=(uint8_t)(hexb2(ut_exp,r)&1);
    MerlinTranscript mt0("basic happy test transcript");
    { auto app=[&](const char* lbl, uint64_t v){ uint8_t b[8]; for(int i=0;i<8;i++)b[i]=(uint8_t)(v>>(8*i)); mt0.append_message(lbl,b,8); };
      app("lambda: security parameter",128); app("p: field size",2);
      app("r: VOLE size parameter",8); app("tau: repetition parameter",16); }
    uint8_t sigb[128]; mt0.challenge_bytes("statement signature",sigb,128);
    uint8_t mu[32]; shake128_dom(sigb,128,0x01,mu,32);
    uint8_t ivb[16]; for(int j=0;j<16;j++) ivb[j]=(uint8_t)iv.range(8*j+7,8*j);

    ap_uint<128> chi=0, exp0=0, exp1=0; int l=0;
    { FILE* f=open_first("gateeval_meta_dump.hex"); if(!f){std::printf("[FAIL] meta\n");return 1;}
      std::fscanf(f,"%d",&l); char h[64];
      if(l<=0||l>L_MAX){std::printf("[FAIL] meta l=%d out of range\n",l);std::fclose(f);return 1;}
      std::fscanf(f,"%63s",h); chi=parse_hex128(h);
      std::fscanf(f,"%63s",h); exp0=parse_hex128(h);
      std::fscanf(f,"%63s",h); exp1=parse_hex128(h);
      for(int k=0;k<l;k++){int x=0;std::fscanf(f,"%d",&x); if(k<L_MAX) wbits[k]=x&1;} std::fclose(f); }
    int pc=0; { FILE* f=open_first((std::string(CIRC)+"_conv_private.sieve").c_str()); if(!f){std::printf("[FAIL] sieve\n");return 1;}
      char line[256]; while(std::fgets(line,sizeof(line),f)){ int b=-1; if(std::sscanf(line," <%d>;",&b)==1) ++pc; } std::fclose(f); }
    int nb=0,num_ands=0,spill_slots=0;
    { FILE* f=open_first((std::string(CIRC)+"_vliw_schedule.txt").c_str()); if(!f){std::printf("[FAIL] sched\n");return 1;}
      char tag[32];
      while(std::fscanf(f,"%31s",tag)==1){
        if(!std::strcmp(tag,"AND")) std::fscanf(f,"%d",&num_ands);
        else if(!std::strcmp(tag,"VLIW_BUNDLES")||!std::strcmp(tag,"LANES")||!std::strcmp(tag,"BANK_DEPTH")||
                !std::strcmp(tag,"HAZARD_GAP")||!std::strcmp(tag,"PRIVATE")||!std::strcmp(tag,"XOR")||!std::strcmp(tag,"XORC")){int x;std::fscanf(f,"%d",&x);}
        else if(!std::strcmp(tag,"PLOAD")){int x=0;std::fscanf(f,"%d",&x); pload_mode=1;}
        else if(!std::strcmp(tag,"SPILL_SLOTS")){std::fscanf(f,"%d",&spill_slots);}
        else if(!std::strcmp(tag,"B")){ int idx; std::fscanf(f,"%d",&idx); vge_bundle_t bu=0;
            for(int ln=0;ln<VGE_LANES;ln++){int op,a,b2,c2,d2,e,g; std::fscanf(f,"%d %d %d %d %d %d %d",&op,&a,&b2,&c2,&d2,&e,&g); encode_lane(bu,ln,op,a,b2,c2,d2,e,g);} bundles[nb++]=bu; }
        else break; } std::fclose(f); }
    if(l!=pc+num_ands||l_hat!=l+272){std::printf("[FAIL] dims: l=%d pc+ands=%d l_hat=%d\n",l,pc+num_ands,l_hat);return 1;}
    std::printf("FULL-FPGA verifier: %s l=%d l_hat=%d ands=%d bundles=%d\n",CIRC,l,l_hat,num_ands,nb);

    const ap_uint<128> iv1 = iv + ap_uint<128>(1);
    for(int half=0; half<2; half++){
        for(int t=0;t<GGM_HALF_TAU;t++){ ap_uint<128> k[4],p[4],o[4];
            for(int j=0;j<4;j++){ k[j]=root; p[j]=(iv+ap_uint<128>(half*GGM_HALF_TAU+t))^PRG_TAG_ROOT; }
            aes4_pt(k,p,o); node[0][t]=o[0]; }
        for(int d=0;d<VC_DEPTH;d++){ int cnt=1<<d;
            for(int t=0;t<GGM_HALF_TAU;t++) for(int j=0;j<cnt;j++){
                ap_uint<128> n=node[d][t*cnt+j],k[4],p[4],o[4];
                k[0]=n;k[1]=n;k[2]=n;k[3]=n;
                p[0]=iv^PRG_TAG_TREE; p[1]=iv1^PRG_TAG_TREE; p[2]=p[0]; p[3]=p[1];
                aes4_pt(k,p,o);
                node[d+1][t*2*cnt+2*j]=o[0]; node[d+1][t*2*cnt+2*j+1]=o[1]; } }
        static const unsigned char dpick[GGM_HALF_TAU]={0x00,0x01,0x7f,0x80,0xa5,0xfe,0xff,0x42};
        for(int t=0;t<GGM_HALF_TAU;t++){
            dsel[half][t]=dpick[t];
            for(int d=0;d<VC_DEPTH;d++){ int cnt=1<<(d+1);
                int onp=((int)dpick[t])>>(VC_DEPTH-1-d);
                pdecom[half][t*VC_DEPTH+d]=node[d+1][t*cnt+(onp^1)]; } }
    }
    pt_init();
    PTRef PR; { FILE* fa=open_first("proof_fs_dump.hex"); FILE* fb=open_first("vole_open_dump.hex"); pt_load_ref(fa,fb,PR); if(fa)std::fclose(fa); if(fb)std::fclose(fb); }
    const bool do_tail = PR.have && !getenv("PT_NO_TAIL");
    const PTIv PI=pt_iv(iv);
    if(do_tail){
        for(int half=0; half<2; half++) for(int t=0;t<GGM_HALF_TAU;t++){
            dsel[half][t]=PR.chall3[half*GGM_HALF_TAU+t];
            for(int d=0;d<VC_DEPTH;d++) pdecom[half][t*VC_DEPTH+d]=pt_to(PR.open.cop[half*GGM_HALF_TAU+t][d]); } }
    PTPool pool; pool.start_threads(getenv("PT_THREADS")? std::atoi(getenv("PT_THREADS")) : 4);
    PT128 qstar[2]={{0,0},{0,0}}; MerlinTranscript mtc[2]={mt0,mt0}; int fs2_s=0;
    double a_m6=0,a_fs1=0,a_harv=0,a_q=0,a_m3=0,a_fs2=0;
    ap_uint<128> Draw=0;
    for(int half=0; half<2; half++) for(int t=0;t<GGM_HALF_TAU;t++)
        for(int b=0;b<8;b++) if((dsel[half][t]>>b)&1) Draw[(half*GGM_HALF_TAU+t)*8+b]=1;
    ap_uint<128> Delta = lift_f128b(Draw);
    ap_uint<128> invD  = Draw;

    auto dev=xrt::device(0); auto uuid=dev.load_xclbin(argv[1]);
    auto K0=xrt::kernel(dev,uuid,"commit_hash_half:{CH0}");
    auto K1=xrt::kernel(dev,uuid,"commit_hash_half:{CH1}");
    auto KG=xrt::kernel(dev,uuid,"vliw_gate_eval");
    auto bo=[&](xrt::kernel&K,size_t b,int g){ return xrt::bo(dev,b,K.group_id(g)); };
    auto u=bo(KG,(size_t)MAX_CHUNKS*64,5);
    const size_t VHALF=(size_t)HALF_FRACS*chunks*64;
    xrt::bo VS[2]  ={ bo(KG,(size_t)VFRACS*chunks*64,6), bo(KG,(size_t)VFRACS*chunks*64,6) };
    xrt::bo V0S[2] ={ xrt::bo(VS[0],VHALF,0),      xrt::bo(VS[1],VHALF,0) };
    xrt::bo V1S[2] ={ xrt::bo(VS[0],VHALF,VHALF),  xrt::bo(VS[1],VHALF,VHALF) };
    auto sd0=bo(K0,(size_t)HALF_LEAVES*16,12), u0=bo(K0,(size_t)MAX_CHUNKS*64,13);
    auto c0=bo(K0,(size_t)HALF_NCORR*chunks*64,16), ci0=bo(K0,(size_t)HALF_TAU*32,17);
    auto vt0=bo(K0,(size_t)36*32,18), ut=bo(K0,192,19), scr0=bo(K0,(size_t)400*64,23);
    auto sd1=bo(K1,(size_t)HALF_LEAVES*16,12), u0d=bo(K1,(size_t)MAX_CHUNKS*64,13), ud=bo(K1,(size_t)MAX_CHUNKS*64,14);
    auto c1=bo(K1,(size_t)HALF_NCORR*chunks*64,16), ci1=bo(K1,(size_t)HALF_TAU*32,17);
    auto vt1=bo(K1,(size_t)36*32,18), utd=bo(K1,192,19), scr1=bo(K1,(size_t)400*64,23);
    auto ge_bnd=bo(KG,(size_t)nb*BSTRIDE,0), ge_pb=bo(KG,(size_t)PRIVATE_WORDS*64,3);
    auto ge_d=bo(KG,(size_t)MAX_CHUNKS*64,9), ge_tm=bo(KG,(size_t)(num_ands+2+spill_slots)*64,10);
    xrt::bo ge_sp;
    try{ ge_sp=bo(KG,(size_t)4096,20); }catch(...){}
    xrt::bo ge_outS[2]={ bo(KG,64,11), bo(KG,64,11) };
    auto fsdb=bo(KG,(size_t)2*64,13), mst=bo(KG,(size_t)4*64,14);
    auto vt0b=bo(KG,(size_t)18*64,15), vt1b=bo(KG,(size_t)18*64,16);
    auto utb=bo(KG,(size_t)3*64,17), d2b=bo(KG,(size_t)MAX_CHUNKS*64,18);

    { auto* p=ge_bnd.map<uint8_t*>(); std::memset(p,0,(size_t)nb*BSTRIDE);
      for(int i=0;i<nb;i++){ vge_bundle_t b=bundles[i]; for(int j=0;j<24;j++) p[(size_t)i*BSTRIDE+j]=(uint8_t)b.range(8*j+7,8*j); } }
    ge_bnd.sync(XCL_BO_SYNC_BO_TO_DEVICE);
    std::memset(ge_pb.map<void*>(),0,(size_t)PRIVATE_WORDS*64); ge_pb.sync(XCL_BO_SYNC_BO_TO_DEVICE);
    for(int half=0; half<2; half++){
        auto& b = half? sd1 : sd0;
        auto* p = b.map<ap_uint<128>*>();
        std::memset(p,0,(size_t)HALF_LEAVES*16);
        for(int i=0;i<GGM_HALF_TAU*VC_DEPTH;i++) p[i]=pdecom[half][i];
        ap_uint<128> dw=0; for(int t=0;t<GGM_HALF_TAU;t++) dw.range(8*t+7,8*t)=dsel[half][t];
        p[GGM_HALF_TAU*VC_DEPTH]=dw;
        b.sync(XCL_BO_SYNC_BO_TO_DEVICE); }
    { auto* up=u.map<ap_uint<512>*>();
      for(int i=0;i<MAX_CHUNKS;i++) up[i]=0;
      for(int k=0;k<l;k++) if(wbits[k]^ubits[k]) up[k>>9][k&511]=1;
      u.sync(XCL_BO_SYNC_BO_TO_DEVICE); }

    u128 z{0,0};
    auto mkchR=[&](xrt::kernel&K,int half,int mode,u128 rt,xrt::bo&sd,xrt::bo&uu0,xrt::bo&uu,xrt::bo&VV,
                  xrt::bo&cc,xrt::bo&cci,xrt::bo&vv,xrt::bo&uut,xrt::bo&sc){ xrt::run r(K);
        r.set_arg(0,mode); r.set_arg(1,half); r.set_arg(2,rt); r.set_arg(3,tou(iv));
        r.set_arg(4,l); r.set_arg(5,l_hat);
        for(int a=6;a<=11;a++) r.set_arg(a,z);
        r.set_arg(12,sd); r.set_arg(13,uu0); r.set_arg(14,uu); r.set_arg(15,VV);
        r.set_arg(16,cc); r.set_arg(17,cci); r.set_arg(18,vv); r.set_arg(19,uut);
        r.set_arg(20,z); r.set_arg(21,z); r.set_arg(22,(unsigned)0); r.set_arg(23,sc);
        r.set_arg(24,VV); r.set_arg(25,uu); return r; };
    { xrt::run PR0=mkchR(K0,0,4,tou(root),sd0,u0,u,V0S[0],c0,ci0,vt0,ut,scr0);
      xrt::run PR1=mkchR(K1,1,4,tou(root),sd1,u0d,ud,V1S[0],c1,ci1,vt1,utd,scr1);
      PR0.start(); PR1.start(); spin(PR0); spin(PR1);
      u.sync(XCL_BO_SYNC_BO_FROM_DEVICE); c0.sync(XCL_BO_SYNC_BO_FROM_DEVICE); c1.sync(XCL_BO_SYNC_BO_FROM_DEVICE);
      auto* u0p=u.map<ap_uint<512>*>();
      auto* c0p=c0.map<ap_uint<512>*>(); auto* c1p=c1.map<ap_uint<512>*>();
      for(int s2=0;s2<HALF_NCORR;s2++) for(int k=0;k<chunks;k++){
          c0p[s2*chunks+k] ^= u0p[k]; c1p[s2*chunks+k] ^= u0p[k]; }
      c0.sync(XCL_BO_SYNC_BO_TO_DEVICE); c1.sync(XCL_BO_SYNC_BO_TO_DEVICE); }
    static uint8_t CS0[(size_t)8*MAX_CHUNKS*64], CS1[(size_t)8*MAX_CHUNKS*64];
    std::memcpy(CS0,c0.map<uint8_t*>(),(size_t)HALF_NCORR*chunks*64);
    std::memcpy(CS1,c1.map<uint8_t*>(),(size_t)HALF_NCORR*chunks*64);
    for(int half=0; half<2; half++){
        auto& b = half? sd1 : sd0; auto* p = b.map<ap_uint<128>*>();
        for(int i=0;i<GGM_HALF_TAU*VC_DEPTH;i++) p[i]=pdecom[half][i];
        ap_uint<128> dw=0; for(int t=0;t<GGM_HALF_TAU;t++) dw.range(8*t+7,8*t)=dsel[half][t];
        p[GGM_HALF_TAU*VC_DEPTH]=dw; b.sync(XCL_BO_SYNC_BO_TO_DEVICE); }
    { auto* up=u.map<ap_uint<512>*>();
      for(int i=0;i<MAX_CHUNKS;i++) up[i]=0;
      for(int k=0;k<l;k++) if(wbits[k]^ubits[k]) up[k>>9][k&511]=1;
      u.sync(XCL_BO_SYNC_BO_TO_DEVICE); }
    xrt::run R0[2], R1[2];
    for(int s2=0;s2<2;s2++){
        R0[s2]=mkchR(K0,0,6,z,sd0,u0,u,V0S[s2],c0,ci0,vt0,ut,scr0);
        R1[s2]=mkchR(K1,1,6,z,sd1,u0d,ud,V1S[s2],c1,ci1,vt1,utd,scr1); }
    xrt::run R0m3[2], R1m3[2];
    for(int s2=0;s2<2;s2++){
        R0m3[s2]=mkchR(K0,0,3,z,sd0,u0,u,V0S[s2],c0,ci0,vt0,ut,scr0);
        R1m3[s2]=mkchR(K1,1,3,z,sd1,u0d,ud,V1S[s2],c1,ci1,vt1,utd,scr1); }
    auto mkg=[&](int pass,u128 sc,int s2){ xrt::run r(KG);
        r.set_arg(0,ge_bnd); r.set_arg(1,(pass==5)?0:nb); r.set_arg(2,num_ands);
        r.set_arg(3,ge_pb); r.set_arg(4,((pass==5)||pload_mode)?0:pc); r.set_arg(5,u); r.set_arg(6,VS[s2]);
        r.set_arg(7,sc); r.set_arg(8,chunks); r.set_arg(9,ge_d); r.set_arg(10,ge_tm);
        r.set_arg(11,ge_outS[s2]); r.set_arg(12,pass);
        r.set_arg(13,fsdb); r.set_arg(14,mst); r.set_arg(15,vt0b); r.set_arg(16,vt1b);
        r.set_arg(17,utb); r.set_arg(18,d2b); r.set_arg(19,(unsigned)0);
        try{ r.set_arg(20,ge_tm); }catch(...){} return r; };
    xrt::run P4[2], P5[2];
    for(int s2=0;s2<2;s2++){ P4[s2]=mkg(4,tou(Delta),s2); P5[s2]=mkg(5,tou(chi),s2); }

    ap_uint<128> agg_ref = exp0 ^ gf128_mul_shared(exp1,Delta);
    bool ok=true;
    auto decide=[&](ap_uint<128> a0, ap_uint<128> a1, int s2)->bool{
        if(!do_tail) return (a0^gf128_mul_shared(a1,Delta))==agg_ref;
        ap_uint<128> ct=(a0^gf128_mul_shared(a1,Delta))^pt_to(qstar[s2]);
        ap_uint<128> bt=ct^gf128_mul_shared(pt_to(PR.a_tilde),Delta);
        uint8_t bb[16],ab[16],zb[16]={0},c3[16]; pt_bytes(pt_from(bt),bb); pt_bytes(PR.a_tilde,ab);
        MerlinTranscript m3=mtc[s2];
        m3.append_message("b~: degree 0 commitment",bb,16); m3.append_message("a~: degree 1 commitment",ab,16); m3.append_message("assert_zero commitment",zb,16);
        m3.challenge_bytes("decommitment challenge",c3,16);
        return std::memcmp(c3,PR.chall3,16)==0; };
    auto harvest=[&](int s2,int idx){
        ge_outS[s2].sync(XCL_BO_SYNC_BO_FROM_DEVICE);
        auto* o=ge_outS[s2].map<uint8_t*>(); ap_uint<128> a0=0,a1=0;
        for(int j=0;j<16;j++){ a0.range(8*j+7,8*j)=o[j]; a1.range(8*j+7,8*j)=o[16+j]; }
        if(!decide(a0,a1,s2)){ if(idx>=0) std::printf("[FAIL] proof %d REJECTED an honest proof\n",idx); ok=false; } };

    R0[0].start(); R1[0].start(); spin(R0[0]); spin(R1[0]);
    P4[0].start(); spin(P4[0]); P5[0].start(); spin(P5[0]); harvest(0,-1);
    ok=true;

    static ap_uint<256> DT[72];
    for(int j=0;j<144*128;j++){ int f=j/144, r=j%144;
        if(Draw[f] && ut_bits[r]) DT[j>>8][j&255]=DT[j>>8][j&255]^1; }
    auto le16v=[&](const uint8_t* b)->u128{ u128 v{0,0}; for(int i2=0;i2<8;i2++){ v.lo|=(uint64_t)b[i2]<<(8*i2); v.hi|=(uint64_t)b[8+i2]<<(8*i2);} return v; };
    bool fs_asserted=false;
    auto fs1_chall1=[&](int s2){
        if(!do_tail){ ci0.sync(XCL_BO_SYNC_BO_FROM_DEVICE); ci1.sync(XCL_BO_SYNC_BO_FROM_DEVICE); }
        ap_uint<256> hcom2=0;
        { ap_uint<256> ci[16]; auto* p0=ci0.map<ap_uint<256>*>(); auto* p1=ci1.map<ap_uint<256>*>();
          for(int t2=0;t2<HALF_TAU;t2++){ ci[t2]=p0[t2]; ci[HALF_TAU+t2]=p1[t2]; }
          combine_hcom(ci,hcom2); }
        if(do_tail){ uint64_t hc[4]; pool.finish(hc); for(int q=0;q<4;q++) hcom2.range(64*q+63,64*q)=hc[q]; }
        uint8_t ch1[96];
        { Shake128Xof x; x.update(mu,32);
          uint8_t hcb[32]; for(int k2=0;k2<32;k2++) hcb[k2]=(uint8_t)hcom2.range(8*k2+7,8*k2);
          x.update(hcb,32);
          static uint8_t corr[(15*(size_t)(L_MAX+272))/8 + 16];
          const size_t slab=(size_t)chunks*64; size_t obit=0; const size_t nby=(size_t)(l_hat+7)/8;
          for(int s3=0;s3<15;s3++){ const uint8_t* base=(s3<7)? CS0+(size_t)s3*slab : CS1+(size_t)(s3-7)*slab;
            int sh=(int)(obit&7); size_t ob=obit>>3;
            if(sh==0){ std::memcpy(corr+ob, base, nby); }
            else { uint8_t carry=corr[ob]&(uint8_t)((1u<<sh)-1);
                   for(size_t j=0;j<nby+1;j++){ uint8_t b=(j<nby)? base[j]:0;
                       corr[ob+j]=(uint8_t)(carry|(b<<sh)); carry=(uint8_t)(b>>(8-sh)); } }
            obit+=(size_t)l_hat; }
          x.update(corr, obit>>3); x.update(ivb,16); x.finalize(0x02,ch1,96); }
        if(!fs_asserted){ int bad=0; for(int j=0;j<96;j++) if(ch1[j]!=hexb2(chall1_hex,j)) bad++;
          if(bad){std::printf("[FAIL] verifier chall1' (%d/96)\n",bad);ok=false;} }
        for(auto* r3:{&R0m3[s2],&R1m3[s2]}){ r3->set_arg(6,le16v(ch1)); r3->set_arg(7,le16v(ch1+16)); r3->set_arg(8,le16v(ch1+32));
            r3->set_arg(9,le16v(ch1+48)); r3->set_arg(10,le16v(ch1+64)); r3->set_arg(11,le16v(ch1+80)); }
        R0m3[s2].start(); R1m3[s2].start(); };
    auto fs2_chi=[&]()->ap_uint<128>{
        vt0.sync(XCL_BO_SYNC_BO_FROM_DEVICE); vt1.sync(XCL_BO_SYNC_BO_FROM_DEVICE);
        ap_uint<128> chi2v=0;
        { ap_uint<256> vtf[72]; auto* q0=vt0.map<ap_uint<256>*>(); auto* q1=vt1.map<ap_uint<256>*>();
          for(int w=0;w<36;w++){ vtf[w]=q0[w]^DT[w]; vtf[36+w]=q1[w]^DT[36+w]; }
          ap_uint<256> hv2; shake128_coms(vtf,72,hv2);
          if(!fs_asserted){ int bad=0; for(int k2=0;k2<32;k2++) if((int)hv2.range(8*k2+7,8*k2)!=hexb2(hv_exp,k2)) bad++;
            if(bad){std::printf("[FAIL] VOLE-hash check h_V'\n");ok=false;} else std::printf("[ok] VOLE-hash check + chall1' (pipe)\n"); }
          MerlinTranscript m2=mt0;
          m2.append_message("u_tilda",ut_bits,144);
          { uint8_t hvb[32]; for(int k2=0;k2<32;k2++) hvb[k2]=(uint8_t)hv2.range(8*k2+7,8*k2); m2.append_message("h_V",hvb,32); }
          { static uint8_t db2[L_MAX]; for(int k2=0;k2<l;k2++) db2[k2]=(uint8_t)((wbits[k2]^ubits[k2])&1); m2.append_message("d: commitment to witness",db2,l); }
          uint8_t chid[16]; m2.challenge_bytes("chi_i: witness challenge",chid,16); mtc[fs2_s]=m2;
          for(int k2=0;k2<16;k2++) chi2v.range(8*k2+7,8*k2)=chid[k2]; }
        fs_asserted=true;
        return chi2v; };
    auto tp0=now(); if(do_tail) pool.begin(PI,PR.chall3,PR.open);
    R0[0].start(); R1[0].start();
    for(int i=0; i<NP; i++){
        int s2 = i & 1, p2 = s2 ^ 1;
        auto tq=now(); spin(R0[s2]); spin(R1[s2]); a_m6+=ms(tq); tq=now();
        auto tf1=now(); fs1_chall1(s2); double d_f1=ms(tf1); a_fs1+=ms(tq); tq=now();
        static double f1acc=0; static int f1n=0; f1acc+=d_f1; f1n++;
        if(f1n==NP && getenv("VOLE_FSTIME")) std::fprintf(stderr,"[fs1] avg %.3f ms\n", f1acc/f1n);
        if(i){ spin(P4[p2]); spin(P5[p2]); harvest(p2,i-1); } a_harv+=ms(tq); tq=now();
        if(do_tail){ VS[s2].sync(XCL_BO_SYNC_BO_FROM_DEVICE); qstar[s2]=pt_vstar(VS[s2].map<uint8_t*>(),chunks,l); }
        a_q+=ms(tq); tq=now(); spin(R0m3[s2]); spin(R1m3[s2]); a_m3+=ms(tq); tq=now();
        if(i+1<NP){ if(do_tail) pool.begin(PI,PR.chall3,PR.open); R0[p2].start(); R1[p2].start(); }
        fs2_s=s2; ap_uint<128> chi2v = fs2_chi(); a_fs2+=ms(tq);
        P5[s2].set_arg(7,tou(chi2v));
        P4[s2].start(); P5[s2].start();
    }
    { int p2=(NP-1)&1; spin(P4[p2]); spin(P5[p2]); harvest(p2,NP-1); }
    double total=ms(tp0);
    if(ok) std::printf("[ok] VERIFY ACCEPT (all %d proofs)\n",NP);

    { auto* up=u.map<ap_uint<512>*>();
      up[(l/2)>>9][(l/2)&511] = up[(l/2)>>9][(l/2)&511] ^ 1;
      u.sync(XCL_BO_SYNC_BO_TO_DEVICE);
      R0[0].start(); R1[0].start(); spin(R0[0]); spin(R1[0]);
      P4[0].start(); spin(P4[0]); P5[0].start(); spin(P5[0]);
      ge_outS[0].sync(XCL_BO_SYNC_BO_FROM_DEVICE);
      auto* o=ge_outS[0].map<uint8_t*>(); ap_uint<128> a0=0,a1=0;
      for(int j=0;j<16;j++){ a0.range(8*j+7,8*j)=o[j]; a1.range(8*j+7,8*j)=o[16+j]; }
      if(decide(a0,a1,0)){ std::printf("[FAIL] NEGATIVE control ACCEPTED\n"); ok=false; }
      else std::printf("[ok] NEGATIVE control: corrupted d REJECTED\n"); }

    if(do_tail){
      { auto* up=u.map<ap_uint<512>*>(); up[(l/2)>>9][(l/2)&511] = up[(l/2)>>9][(l/2)&511] ^ 1; u.sync(XCL_BO_SYNC_BO_TO_DEVICE); }
      PTOpen bad=PR.open; bad.comj[3][1]^=0x10ULL;
      pool.begin(PI,PR.chall3,bad);
      R0[0].start(); R1[0].start(); spin(R0[0]); spin(R1[0]);
      fs1_chall1(0); VS[0].sync(XCL_BO_SYNC_BO_FROM_DEVICE); qstar[0]=pt_vstar(VS[0].map<uint8_t*>(),chunks,l);
      spin(R0m3[0]); spin(R1m3[0]);
      fs2_s=0; ap_uint<128> c2=fs2_chi(); P5[0].set_arg(7,tou(c2));
      P4[0].start(); spin(P4[0]); P5[0].start(); spin(P5[0]);
      ge_outS[0].sync(XCL_BO_SYNC_BO_FROM_DEVICE);
      auto* o=ge_outS[0].map<uint8_t*>(); ap_uint<128> a0=0,a1=0;
      for(int j=0;j<16;j++){ a0.range(8*j+7,8*j)=o[j]; a1.range(8*j+7,8*j)=o[16+j]; }
      if(decide(a0,a1,0)){ std::printf("[FAIL] NEGATIVE control 2 ACCEPTED\n"); ok=false; }
      else std::printf("[ok] NEGATIVE control 2: corrupted opening (hidden-leaf commitment) REJECTED\n"); }
    std::printf("  PROF per proof: wait mode6 %.3f | chall1' (incl. tree-commitment check) %.3f | drain ge(i-1)+decide %.3f | q* under mode3 %.3f | rest of mode3 %.3f | h_V'+chi' %.3f ms\n",
                a_m6/NP,a_fs1/NP,a_harv/NP,a_q/NP,a_m3/NP,a_fs2/NP);
    std::printf("  complete verifier: %s\n", do_tail? "Delta+opening from the proof, tree commitments rebuilt on the host, accept iff chall3' == chall3" : "NO (original flow: fixed Delta, prover's commitments, aggregate compared with reference)");
    std::printf("\n=== SW-PIPELINED FULL ON-FPGA VERIFIER (%s) -- SAME xclbin as the prover ===\n",CIRC);
    std::printf("  %d proofs, total %.3f ms  ->  %.3f ms/proof  (%.0f verifies/s)\n",
                NP,total,total/NP,1000.0*NP/total);
    std::printf("  steady state = max(CH0||CH1 mode6, ge pass4+pass5), not their sum\n");
    std::printf("  [%s]\n", ok?"PASS -- accepts honest proofs, rejects corrupted d":"FAIL");
    return ok?0:1;
}
