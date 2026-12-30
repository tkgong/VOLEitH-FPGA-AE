// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The VOLE-ocity Authors
#include "../src/CommitHashHalf.h"
#include "../src/GgmDual.h"
#include "../src/GateEval.h"
#include "../src/superfield.h"
#include "../src/gf128.h"
#include "../src/PRG.h"
#include "../src/shake.h"
#include "../host/fs_transcript.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>

static const int L_MAX=1<<20, VFRACS=128;
static int pload_mode=0;
static const char* CIRC = std::getenv("TB_CIRC") ? std::getenv("TB_CIRC") : "sha256";
static int hexnib(char c){ if(c>='0'&&c<='9')return c-'0'; if(c>='a'&&c<='f')return c-'a'+10; if(c>='A'&&c<='F')return c-'A'+10; return -1; }
static ap_uint<128> parse_hex128(const char* s){ if(s[0]=='0'&&(s[1]=='x'||s[1]=='X'))s+=2; ap_uint<128> v=0; for(;*s;s++){int d=hexnib(*s); if(d<0)continue; v=(v<<4)|ap_uint<128>(d);} return v; }
static FILE* open_first(const char* n){ char p[512];
    if(const char* td=std::getenv("TB_DIR")){ std::snprintf(p,sizeof(p),"%s%s",td,n); FILE* f=std::fopen(p,"r"); if(f)return f; }
 const char* pre[]={"../../../tb/","../../tb/","../tb/","tb/",""};
    for(int i=0;i<5;i++){ std::snprintf(p,sizeof(p),"%s%s",pre[i],n); FILE* f=std::fopen(p,"r"); if(f)return f;} return nullptr; }

static ap_uint<128> SD[2][GGM_HALF_LEAVES];
static ap_uint<512> U0IO[VC_GOLD_MAX_CHUNKS], U[VC_GOLD_MAX_CHUNKS];
static ap_uint<512> U0D[VC_GOLD_MAX_CHUNKS], UD[VC_GOLD_MAX_CHUNKS];
static ap_uint<512> VFULL[VFRACS*VC_GOLD_MAX_CHUNKS];
static ap_uint<512> C[2][GGM_HALF_NCORR*VC_GOLD_MAX_CHUNKS];
static ap_uint<256> CI[2][GGM_HALF_TAU], VT[2][GGM_HALF_VTILDA];
static ap_uint<8>   UT[2][144];
static ap_uint<512> SCR[400];
static ap_uint<512> GE_D[VC_GOLD_MAX_CHUNKS], TERMS[(1<<22)+2], PB[(L_MAX>>9)+1];
static ap_uint<512> FS0[2],FS1[4],FS2[18],FS3[18],FS4[3];
static vge_bundle_t BUN[VGE_MAX_BUNDLES];
static ap_uint<512> GE_D2[VC_GOLD_MAX_CHUNKS], SPB[(1<<22)+2];
static char wbits[L_MAX], ubits[L_MAX];
static uint8_t db[L_MAX];
static ap_uint<128> node[VC_DEPTH+1][GGM_HALF_TAU*VC_LEAVES_PER];
static ap_uint<128> PDEC[2][GGM_HALF_TAU*VC_DEPTH];
static unsigned char DSEL[2][GGM_HALF_TAU];

int main(){
    ap_uint<128> root=0, iv=0; int l_hat=0;
    { FILE* f=open_first("gateeval_rootiv.hex"); if(!f){printf("[FAIL] rootiv\n");return 1;}
      char r[64],i[64]; std::fscanf(f,"%63s %63s %d",r,i,&l_hat); root=parse_hex128(r); iv=parse_hex128(i); std::fclose(f); }
    const int chunks=(l_hat+511)>>9;
    { FILE* f=open_first("gateeval_uv_dump.hex"); if(!f){printf("[FAIL] uv\n");return 1;}
      int ll=0; std::fscanf(f,"%d",&ll); char ub[8],a[64],b[64];
      for(int k=0;k<ll;k++){ std::fscanf(f,"%7s %63s %63s",ub,a,b); if(k<L_MAX) ubits[k]=(ub[0]=='1')?1:0; } std::fclose(f); }
    ap_uint<128> chi=0, exp0=0, exp1=0; int l=0;
    { FILE* f=open_first("gateeval_meta_dump.hex"); if(!f){printf("[FAIL] meta\n");return 1;}
      std::fscanf(f,"%d",&l); char h[64];
      std::fscanf(f,"%63s",h); chi=parse_hex128(h);
      std::fscanf(f,"%63s",h); exp0=parse_hex128(h);
      std::fscanf(f,"%63s",h); exp1=parse_hex128(h);
      for(int k=0;k<l;k++){int x=0;std::fscanf(f,"%d",&x); if(k<L_MAX) wbits[k]=x&1;} std::fclose(f); }
    char nm[96]; std::snprintf(nm,sizeof nm,"%s_conv_private.sieve",CIRC);
    int pc=0; { FILE* f=open_first(nm); if(!f){printf("[FAIL] sieve\n");return 1;}
      char line[256]; while(std::fgets(line,sizeof(line),f)){int b=-1; if(std::sscanf(line," <%d>;",&b)==1) ++pc;} std::fclose(f); }
    int nb=0,nand=0;
    { std::snprintf(nm,sizeof nm,"%s_vliw_schedule.txt",CIRC); FILE* f=open_first(nm); if(!f){printf("[FAIL] sched\n");return 1;}
      char tag[32];
      while(std::fscanf(f,"%31s",tag)==1){
        if(!strcmp(tag,"AND")) std::fscanf(f,"%d",&nand);
        else if(!strcmp(tag,"VLIW_BUNDLES")||!strcmp(tag,"LANES")||!strcmp(tag,"BANK_DEPTH")||
                !strcmp(tag,"HAZARD_GAP")||!strcmp(tag,"PRIVATE")||!strcmp(tag,"XOR")||!strcmp(tag,"XORC")){int x;std::fscanf(f,"%d",&x);}
        else if(!strcmp(tag,"PLOAD")){int x=0;std::fscanf(f,"%d",&x); pload_mode=1;}
        else if(!strcmp(tag,"SPILL_SLOTS")){int x=0;std::fscanf(f,"%d",&x); }
        else if(!strcmp(tag,"B")){ int idx;std::fscanf(f,"%d",&idx); vge_bundle_t bu=0;
            for(int ln=0;ln<VGE_LANES;ln++){int op,a2,b2,c2,d2,e,g; std::fscanf(f,"%d %d %d %d %d %d %d",&op,&a2,&b2,&c2,&d2,&e,&g); vge_encode_lane(bu,ln,op,a2,b2,c2,d2,e,g);} BUN[nb++]=bu; }
        else break; } std::fclose(f); }
    printf("host-model verifier csim: %s l=%d ands=%d bundles=%d chunks=%d cache=%d\n",CIRC,l,nand,nb,chunks,VC_CACHE_CHUNKS);

    int lcs=0; static char chall1_hex[256], ut_exp[512], hv_exp[128];
    { FILE* f=open_first("vole_hash_dump.hex"); if(!f){printf("[FAIL] vole_hash_dump\n");return 1;}
      std::fscanf(f,"%d",&lcs); std::fscanf(f,"%255s",chall1_hex); std::fscanf(f,"%511s",ut_exp); std::fscanf(f,"%127s",hv_exp); std::fclose(f); }
    auto hexb=[&](const char* s2,int j)->int{ return (hexnib(s2[2*j])<<4)|hexnib(s2[2*j+1]); };
    uint8_t ut_bits[144]; for(int r=0;r<144;r++) ut_bits[r]=(uint8_t)(hexb(ut_exp,r)&1);

    MerlinTranscript mt("basic happy test transcript");
    { auto app=[&](const char* lbl, uint64_t v){ uint8_t b[8]; for(int i=0;i<8;i++)b[i]=(uint8_t)(v>>(8*i)); mt.append_message(lbl,b,8); };
      app("lambda: security parameter",128); app("p: field size",2);
      app("r: VOLE size parameter",8); app("tau: repetition parameter",16); }
    uint8_t sig[128]; mt.challenge_bytes("statement signature",sig,128);
    uint8_t mu[32]; shake128_dom(sig,128,0x01,mu,32);
    uint8_t ivb[16]; for(int j=0;j<16;j++) ivb[j]=(uint8_t)iv.range(8*j+7,8*j);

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
                aes4_pt(k,p,o); node[d+1][t*2*cnt+2*j]=o[0]; node[d+1][t*2*cnt+2*j+1]=o[1]; } }
        static const unsigned char dp[GGM_HALF_TAU]={0x00,0x01,0x7f,0x80,0xa5,0xfe,0xff,0x42};
        for(int t=0;t<GGM_HALF_TAU;t++){ DSEL[half][t]=dp[t];
            for(int d=0;d<VC_DEPTH;d++){ int cnt=1<<(d+1); int onp=((int)dp[t])>>(VC_DEPTH-1-d);
                PDEC[half][t*VC_DEPTH+d]=node[d+1][t*cnt+(onp^1)]; } } }
    ap_uint<128> Draw=0;
    for(int half=0;half<2;half++) for(int t=0;t<GGM_HALF_TAU;t++) for(int b=0;b<8;b++)
        if((DSEL[half][t]>>b)&1) Draw[(half*GGM_HALF_TAU+t)*8+b]=1;
    ap_uint<128> Delta = lift_f128b(Draw);
    ap_uint<128> z=0;

    ap_uint<512>* V0=&VFULL[0];
    ap_uint<512>* V1=&VFULL[(size_t)GGM_HALF_FRACS*chunks];
    commit_hash_half(4,0, root,iv, l,l_hat, z,z,z,z,z,z, SD[0],U0IO,U,V0,C[0],CI[0],VT[0],UT[0], z,z,ap_uint<32>(0),SCR, reinterpret_cast<const ap_uint<256>*>(V0), reinterpret_cast<const ap_uint<256>*>(U));
    commit_hash_half(4,1, root,iv, l,l_hat, z,z,z,z,z,z, SD[1],U0D,UD,V1,C[1],CI[1],VT[1],UT[1], z,z,ap_uint<32>(0),SCR, reinterpret_cast<const ap_uint<256>*>(V1), reinterpret_cast<const ap_uint<256>*>(UD));
    for(int h=0;h<2;h++) for(int s=0;s<GGM_HALF_NCORR;s++) for(int k=0;k<chunks;k++)
        C[h][s*chunks+k] ^= U[k];
    static ap_uint<512> CSAVE[2][GGM_HALF_NCORR*VC_GOLD_MAX_CHUNKS];
    std::memcpy(CSAVE,C,sizeof(CSAVE));
    for(int h=0;h<2;h++){
        for(int i=0;i<GGM_HALF_LEAVES;i++) SD[h][i]=0;
        for(int i=0;i<GGM_HALF_TAU*VC_DEPTH;i++) SD[h][i]=PDEC[h][i];
        ap_uint<128> dw=0; for(int t=0;t<GGM_HALF_TAU;t++) dw.range(8*t+7,8*t)=DSEL[h][t];
        SD[h][GGM_HALF_TAU*VC_DEPTH]=dw; }
    for(int i=0;i<VC_GOLD_MAX_CHUNKS;i++) U[i]=0;
    for(int k=0;k<l;k++) if(wbits[k]^ubits[k]) U[k>>9][k&511]=1;
    for(int i=0;i<(L_MAX>>9)+1;i++) PB[i]=0;

    ap_uint<128> agg_ref = exp0 ^ gf128_mul_shared(exp1,Delta);
    bool ok=true;
    const int iters = std::getenv("TB_ITERS") ? std::atoi(std::getenv("TB_ITERS")) : 3;
    for(int it=0; it<iters; it++){
        commit_hash_half(6,0, z,iv, l,l_hat, z,z,z,z,z,z, SD[0],U0IO,U,V0,C[0],CI[0],VT[0],UT[0], z,z,ap_uint<32>(0),SCR, reinterpret_cast<const ap_uint<256>*>(V0), reinterpret_cast<const ap_uint<256>*>(U));
        commit_hash_half(6,1, z,iv, l,l_hat, z,z,z,z,z,z, SD[1],U0D,UD,V1,C[1],CI[1],VT[1],UT[1], z,z,ap_uint<32>(0),SCR, reinterpret_cast<const ap_uint<256>*>(V1), reinterpret_cast<const ap_uint<256>*>(UD));
        ap_uint<256> hcom2=0;
        { ap_uint<256> ci[VC_TAU]; for(int t2=0;t2<GGM_HALF_TAU;t2++){ ci[t2]=CI[0][t2]; ci[GGM_HALF_TAU+t2]=CI[1][t2]; }
          combine_hcom(ci,hcom2); }
        uint8_t ch1[96];
        { Shake128Xof x; x.update(mu,32);
          uint8_t hcb[32]; for(int k2=0;k2<32;k2++) hcb[k2]=(uint8_t)hcom2.range(8*k2+7,8*k2);
          x.update(hcb,32);
          static uint8_t corr[(15*(size_t)(L_MAX+272))/8 + 16];
          auto slab_byte=[&](int s2,size_t j)->uint8_t{ const ap_uint<512>* base=(s2<7)? &CSAVE[0][(size_t)s2*chunks] : &CSAVE[1][(size_t)(s2-7)*chunks];
              return (uint8_t)base[j>>6].range(8*(int)(j&63)+7,8*(int)(j&63)); };
          size_t obit=0; const size_t nby=(size_t)(l_hat+7)/8;
          for(int s2=0;s2<15;s2++){ int sh=(int)(obit&7); size_t ob=obit>>3;
              if(sh==0){ for(size_t j=0;j<nby;j++) corr[ob+j]=slab_byte(s2,j); }
              else { uint8_t carry=corr[ob]&(uint8_t)((1u<<sh)-1);
                     for(size_t j=0;j<nby+1;j++){ uint8_t b2=(j<nby)? slab_byte(s2,j):0;
                         corr[ob+j]=(uint8_t)(carry|(b2<<sh)); carry=(uint8_t)(b2>>(8-sh)); } }
              obit+=(size_t)l_hat; }
          x.update(corr, obit>>3); x.update(ivb,16); x.finalize(0x02,ch1,96); }
        if(!it){ int bad=0; for(int j=0;j<96;j++) if(ch1[j]!=hexb(chall1_hex,j)) bad++;
          if(bad){printf("[FAIL] verifier chall1' (%d/96)\n",bad);ok=false;} else printf("[ok] verifier chall1' == proof transcript\n"); }
        auto le16v=[&](const uint8_t* b)->ap_uint<128>{ ap_uint<128> v=0; for(int k2=0;k2<16;k2++) v.range(8*k2+7,8*k2)=b[k2]; return v; };
        ap_uint<128> r0v=le16v(ch1),r1v=le16v(ch1+16),r2v=le16v(ch1+32),r3v=le16v(ch1+48),s0v=le16v(ch1+64),s1v=le16v(ch1+80);
        commit_hash_half(6,0, z,iv, l,l_hat, z,z,z,z,z,z, SD[0],U0IO,U,V0,C[0],CI[0],VT[0],UT[0], z,z,ap_uint<32>(0),SCR, reinterpret_cast<const ap_uint<256>*>(V0), reinterpret_cast<const ap_uint<256>*>(U));
        commit_hash_half(3,0, z,iv, l,l_hat, r0v,r1v,r2v,r3v,s0v,s1v, SD[0],U0IO,U,V0,C[0],CI[0],VT[0],UT[0], z,z,ap_uint<32>(0),SCR, reinterpret_cast<const ap_uint<256>*>(V0), reinterpret_cast<const ap_uint<256>*>(U));
        commit_hash_half(6,1, z,iv, l,l_hat, z,z,z,z,z,z, SD[1],U0D,UD,V1,C[1],CI[1],VT[1],UT[1], z,z,ap_uint<32>(0),SCR, reinterpret_cast<const ap_uint<256>*>(V1), reinterpret_cast<const ap_uint<256>*>(UD));
        commit_hash_half(3,1, z,iv, l,l_hat, r0v,r1v,r2v,r3v,s0v,s1v, SD[1],U0D,UD,V1,C[1],CI[1],VT[1],UT[1], z,z,ap_uint<32>(0),SCR, reinterpret_cast<const ap_uint<256>*>(V1), reinterpret_cast<const ap_uint<256>*>(UD));
        ap_uint<256> vtf[2*GGM_HALF_VTILDA];
        for(int w=0;w<GGM_HALF_VTILDA;w++){ vtf[w]=VT[0][w]; vtf[GGM_HALF_VTILDA+w]=VT[1][w]; }
        for(int j=0;j<144*128;j++){ int f=j/144, r=j%144;
            if(Draw[f] && ut_bits[r]) vtf[j>>8][j&255]=vtf[j>>8][j&255]^1; }
        ap_uint<256> hv2; shake128_coms(vtf,2*GGM_HALF_VTILDA,hv2);
        if(!it){ int bad=0; for(int k2=0;k2<32;k2++) if((int)hv2.range(8*k2+7,8*k2)!=hexb(hv_exp,k2)) bad++;
          if(bad){printf("[FAIL] VOLE-hash check h_V' (%d/32)\n",bad);ok=false;} else printf("[ok] VOLE-hash check: H(Q~ ^ u~*D) == proof h_V\n"); }
        MerlinTranscript m2=mt;
        { uint8_t utb2[144]; for(int r=0;r<144;r++) utb2[r]=ut_bits[r]; m2.append_message("u_tilda",utb2,144); }
        { uint8_t hvb[32]; for(int k2=0;k2<32;k2++) hvb[k2]=(uint8_t)hv2.range(8*k2+7,8*k2); m2.append_message("h_V",hvb,32); }
        { for(int k2=0;k2<l;k2++) db[k2]=(uint8_t)((wbits[k2]^ubits[k2])&1); m2.append_message("d: commitment to witness",db,l); }
        uint8_t chid[16]; m2.challenge_bytes("chi_i: witness challenge",chid,16);
        ap_uint<128> chi2=le16v(chid);
        if(!it){ if(chi2!=chi){printf("[FAIL] verifier chi'\n");ok=false;} else printf("[ok] verifier chi' == transcript\n"); }
        ge_accum_t gv;
        vliw_gate_eval(BUN,nb,nand,PB,(pload_mode?0:pc),U,VFULL,Delta,chunks,GE_D,TERMS,&gv,4,FS0,FS1,FS2,FS3,FS4,GE_D2,0,SPB);
        vliw_gate_eval(BUN,0, nand,PB,(pload_mode?0:pc),U,VFULL,chi2, chunks,GE_D,TERMS,&gv,5,FS0,FS1,FS2,FS3,FS4,GE_D2,0,SPB);
        ap_uint<128> agg = gv.a0_tilde ^ gf128_mul_shared(gv.a1_tilde,Delta);
        if(agg!=agg_ref){ printf("[FAIL] iter %d REJECTED an honest proof\n",it); ok=false; }
        else printf("[ok] iter %d ACCEPT (full FS + VOLE-hash check)\n",it);
    }
    if(!std::getenv("TB_NO_NEG")){ U[(l/2)>>9][(l/2)&511] = U[(l/2)>>9][(l/2)&511] ^ 1;
      commit_hash_half(6,0, z,iv, l,l_hat, z,z,z,z,z,z, SD[0],U0IO,U,V0,C[0],CI[0],VT[0],UT[0], z,z,ap_uint<32>(0),SCR, reinterpret_cast<const ap_uint<256>*>(V0), reinterpret_cast<const ap_uint<256>*>(U));
      commit_hash_half(6,1, z,iv, l,l_hat, z,z,z,z,z,z, SD[1],U0D,UD,V1,C[1],CI[1],VT[1],UT[1], z,z,ap_uint<32>(0),SCR, reinterpret_cast<const ap_uint<256>*>(V1), reinterpret_cast<const ap_uint<256>*>(UD));
      ge_accum_t gv;
      vliw_gate_eval(BUN,nb,nand,PB,(pload_mode?0:pc),U,VFULL,Delta,chunks,GE_D,TERMS,&gv,4,FS0,FS1,FS2,FS3,FS4,GE_D2,0,SPB);
      vliw_gate_eval(BUN,0, nand,PB,(pload_mode?0:pc),U,VFULL,chi,  chunks,GE_D,TERMS,&gv,5,FS0,FS1,FS2,FS3,FS4,GE_D2,0,SPB);
      if((gv.a0_tilde^gf128_mul_shared(gv.a1_tilde,Delta))==agg_ref){ printf("[FAIL] corrupted d ACCEPTED\n"); ok=false; }
      else printf("[ok] NEGATIVE control: corrupted d REJECTED\n"); }

    printf(ok? "\n[PASS] VERIFIER host-model: every verify ACCEPTS on shared buffers\n"
             : "\n[FAIL] host-model verifier\n");
    return ok?0:1;
}
