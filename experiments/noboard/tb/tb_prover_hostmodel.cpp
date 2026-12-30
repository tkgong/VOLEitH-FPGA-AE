// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The VOLE-ocity Authors
#include "../src/CommitHashHalf.h"
#include "../src/GgmDual.h"
#include "../src/GateEval.h"
#include "../src/shake.h"
#include "../src/VOLECommit.h"
#include "../host/fs_transcript.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <chrono>

static const int L_MAX=1<<20;
static int pload_mode=0;
static const char* CIRC = std::getenv("TB_CIRC") ? std::getenv("TB_CIRC") : "sha256";
static int hexnib(char c){ if(c>='0'&&c<='9')return c-'0'; if(c>='a'&&c<='f')return c-'a'+10; if(c>='A'&&c<='F')return c-'A'+10; return -1; }
static FILE* open_first(const char* n){ char p[512];
    if(const char* td=std::getenv("TB_DIR")){ std::snprintf(p,sizeof(p),"%s%s",td,n); FILE* f=std::fopen(p,"r"); if(f)return f; }
 const char* pre[]={"../../../tb/","../../tb/","../tb/","tb/",""};
    for(int i=0;i<5;i++){ std::snprintf(p,sizeof(p),"%s%s",pre[i],n); FILE* f=std::fopen(p,"r"); if(f)return f;} return nullptr; }
static double ms(std::chrono::high_resolution_clock::time_point t0){ return std::chrono::duration<double,std::milli>(std::chrono::high_resolution_clock::now()-t0).count(); }
static std::chrono::high_resolution_clock::time_point now(){ return std::chrono::high_resolution_clock::now(); }
static ap_uint<128> le16ap(const uint8_t* p){ ap_uint<128> v=0; for(int k=0;k<16;k++) v.range(8*k+7,8*k)=p[k]; return v; }

static ap_uint<128> SD[2][GGM_HALF_LEAVES];
static ap_uint<512> U0IO[VC_GOLD_MAX_CHUNKS], U[VC_GOLD_MAX_CHUNKS];
static ap_uint<512> U0D[VC_GOLD_MAX_CHUNKS], UD[VC_GOLD_MAX_CHUNKS];
static ap_uint<512> VFULL[128*VC_GOLD_MAX_CHUNKS];
static ap_uint<512> C[2][GGM_HALF_NCORR*VC_GOLD_MAX_CHUNKS];
static ap_uint<256> CI[2][GGM_HALF_TAU], VT[2][GGM_HALF_VTILDA];
static ap_uint<8>   UT[2][144];
static ap_uint<512> SCR[400];
static ap_uint<512> GE_D[VC_GOLD_MAX_CHUNKS], TERMS[(1<<22)+2], PB[(L_MAX>>9)+1];
static ap_uint<512> FS0[2],FS1[4],FS2[18],FS3[18],FS4[3];
static ap_uint<512> GE_D2[VC_GOLD_MAX_CHUNKS], SPB[(1<<22)+2];
static vge_bundle_t BUN[VGE_MAX_BUNDLES];
static char wbits[L_MAX], ubits[L_MAX];
static uint8_t corr[(15*(size_t)(L_MAX+272))/8 + 16];
static uint8_t db[L_MAX];

int main(){
    char root_hex[64], iv_hex[64]; int l_hat=0;
    { FILE* f=open_first("gateeval_rootiv.hex"); if(!f){printf("[FAIL] rootiv\n");return 1;}
      std::fscanf(f,"%63s %63s %d",root_hex,iv_hex,&l_hat); std::fclose(f); }
    const int chunks=(l_hat+511)>>9;
    { FILE* f=open_first("gateeval_uv_dump.hex"); if(!f){printf("[FAIL] uv\n");return 1;}
      int ll=0; std::fscanf(f,"%d",&ll); char ub[8],a[64],b[64];
      for(int k=0;k<ll;k++){ std::fscanf(f,"%7s %63s %63s",ub,a,b); if(k<L_MAX) ubits[k]=(ub[0]=='1')?1:0; } std::fclose(f); }
    ap_uint<128> chi_exp=0, exp0=0, exp1=0; int l=0;
    { FILE* f=open_first("gateeval_meta_dump.hex"); if(!f){printf("[FAIL] meta\n");return 1;}
      std::fscanf(f,"%d",&l); char h[64];
      auto p128=[&](ap_uint<128>&v){ std::fscanf(f,"%63s",h); v=0; for(char*s=h;*s;s++){int d=hexnib(*s); if(d>=0) v=(v<<4)|ap_uint<128>(d);} };
      p128(chi_exp); p128(exp0); p128(exp1);
      for(int k=0;k<l;k++){int x=0;std::fscanf(f,"%d",&x); if(k<L_MAX) wbits[k]=x&1;} std::fclose(f); }
    int lcs=0; static char chall1_hex[256], ut_exp[512], hv_exp[128];
    { FILE* f=open_first("vole_hash_dump.hex"); if(!f){printf("[FAIL] vole_hash_dump\n");return 1;}
      std::fscanf(f,"%d",&lcs); std::fscanf(f,"%255s",chall1_hex); std::fscanf(f,"%511s",ut_exp); std::fscanf(f,"%127s",hv_exp); std::fclose(f); }
    char nm[96]; int pc=0;
    std::snprintf(nm,sizeof nm,"%s_conv_private.sieve",CIRC);
    { FILE* f=open_first(nm); if(!f){printf("[FAIL] sieve\n");return 1;}
      char line[256]; for(int w=0;w<(L_MAX>>9)+1;w++) PB[w]=0;
      while(std::fgets(line,sizeof(line),f)){ int bit=-1; if(std::sscanf(line," <%d>;",&bit)==1){ if(bit&1) PB[pc>>9][pc&511]=1; ++pc; } } std::fclose(f); }
    int nb=0,num_ands=0;
    std::snprintf(nm,sizeof nm,"%s_vliw_schedule.txt",CIRC);
    { FILE* f=open_first(nm); if(!f){printf("[FAIL] sched\n");return 1;}
      char tag[32];
      while(std::fscanf(f,"%31s",tag)==1){
        if(!strcmp(tag,"AND")) std::fscanf(f,"%d",&num_ands);
        else if(!strcmp(tag,"VLIW_BUNDLES")||!strcmp(tag,"LANES")||!strcmp(tag,"BANK_DEPTH")||
                !strcmp(tag,"HAZARD_GAP")||!strcmp(tag,"PRIVATE")||!strcmp(tag,"XOR")||!strcmp(tag,"XORC")){int x;std::fscanf(f,"%d",&x);}
        else if(!strcmp(tag,"PLOAD")){int x=0;std::fscanf(f,"%d",&x); pload_mode=1;}
        else if(!strcmp(tag,"SPILL_SLOTS")){int x=0;std::fscanf(f,"%d",&x); }
        else if(!strcmp(tag,"B")){ int idx;std::fscanf(f,"%d",&idx); vge_bundle_t bu=0;
            for(int ln=0;ln<VGE_LANES;ln++){int op,a2,b2,c2,d2,e,g; std::fscanf(f,"%d %d %d %d %d %d %d",&op,&a2,&b2,&c2,&d2,&e,&g); vge_encode_lane(bu,ln,op,a2,b2,c2,d2,e,g);} BUN[nb++]=bu; }
        else break; } std::fclose(f); }
    if(l!=pc+num_ands||l_hat!=l+272){printf("[FAIL] dims l=%d pc+ands=%d l_hat=%d\n",l,pc+num_ands,l_hat);return 1;}
    printf("prover host-model csim: %s l=%d ands=%d bundles=%d chunks=%d cache=%d\n",CIRC,l,num_ands,nb,chunks,VC_CACHE_CHUNKS);

    bool ok=true;
    auto hexb=[&](const char* s,int j)->int{ return (hexnib(s[2*j])<<4)|hexnib(s[2*j+1]); };
    auto t0=now();

    MerlinTranscript mt("basic happy test transcript");
    { auto app=[&](const char* lbl, uint64_t v){ uint8_t b[8]; for(int i=0;i<8;i++)b[i]=(uint8_t)(v>>(8*i)); mt.append_message(lbl,b,8); };
      app("lambda: security parameter",128); app("p: field size",2);
      app("r: VOLE size parameter",8); app("tau: repetition parameter",16); }
    uint8_t sig[128]; mt.challenge_bytes("statement signature",sig,128);
    uint8_t mu[32]; shake128_dom(sig,128,0x01,mu,32);
    static uint8_t wb[L_MAX]; for(int k=0;k<l;k++) wb[k]=(uint8_t)wbits[k];
    uint8_t riv[32]; { Shake128Xof x; x.update(wb,l); x.update(mu,32); x.finalize(0x03,riv,32); }
    { int bad=0; for(int j=0;j<16;j++){ if(riv[j]!=hexb(root_hex,15-j)) bad++; if(riv[16+j]!=hexb(iv_hex,15-j)) bad++; }
      if(bad){printf("[FAIL] FS root/iv (%d)\n",bad); ok=false;} else printf("[ok] FS root/iv == swanky (self-hosted)\n"); }
    ap_uint<128> root=le16ap(riv), iv=le16ap(riv+16), z=0;
    double t_fs0=ms(t0); t0=now();

    ap_uint<512>* V0=&VFULL[0];
    ap_uint<512>* V1=&VFULL[(size_t)GGM_HALF_FRACS*chunks];
    commit_hash_half(4,0, root,iv, l,l_hat, z,z,z,z,z,z, SD[0],U0IO,U ,V0,C[0],CI[0],VT[0],UT[0], z,z,ap_uint<32>(0),SCR, reinterpret_cast<const ap_uint<256>*>(V0), reinterpret_cast<const ap_uint<256>*>(U));
    commit_hash_half(4,1, root,iv, l,l_hat, z,z,z,z,z,z, SD[1],U0D ,UD,V1,C[1],CI[1],VT[1],UT[1], z,z,ap_uint<32>(0),SCR, reinterpret_cast<const ap_uint<256>*>(V1), reinterpret_cast<const ap_uint<256>*>(UD));
    double t_m4=ms(t0); t0=now();
    { int bad=0; for(int k=0;k<l;k++) if((int)U[k>>9][k&511]!=(int)ubits[k]) bad++;
      if(bad){printf("[FAIL] u vs dump (%d)\n",bad);ok=false;} else printf("[ok] u == swanky dump\n"); }

    ap_uint<256> h_com=0;
    { ap_uint<256> ci[VC_TAU]; for(int t=0;t<GGM_HALF_TAU;t++){ ci[t]=CI[0][t]; ci[GGM_HALF_TAU+t]=CI[1][t]; }
      combine_hcom(ci,h_com); }
    for(int h=0;h<2;h++) for(int s=0;s<GGM_HALF_NCORR;s++) for(int k=0;k<chunks;k++)
        C[h][s*chunks+k] ^= U[k];
    { static ap_uint<512> gu[VC_GOLD_MAX_CHUNKS], gV[128*VC_GOLD_MAX_CHUNKS], gc[15*VC_GOLD_MAX_CHUNKS];
      ap_uint<256> gh=0; vole_commit(le16ap(riv), le16ap(riv+16), l_hat, gu, gV, gc, gh);
      printf("[BISECT] h_com %s golden\n", (gh==h_com)?"==":"MISMATCH vs");
      int badu=0; for(int k=0;k<chunks;k++) if(U[k]!=gu[k]) badu++;
      printf("[BISECT] u vs golden: %d/%d words\n", badu, chunks);
      int badc=0, first=-1;
      for(int s=0;s<15;s++) for(int k=0;k<chunks;k++){
        ap_uint<512> kw = (s<7)? C[0][(size_t)s*chunks+k] : C[1][(size_t)(s-7)*chunks+k];
        if(kw != gc[(size_t)s*chunks+k]){ if(first<0) first=s*chunks+k; badc++; } }
      printf("[BISECT] corrections vs golden: %d/%d words, first=%d (slab %d chunk %d)\n",
             badc, 15*chunks, first, first<0?-1:first/chunks, first<0?-1:first%chunks); }
    uint8_t chall1_d[96];
    { Shake128Xof x; x.update(mu,32);
      uint8_t hcb[32]; for(int k2=0;k2<32;k2++) hcb[k2]=(uint8_t)h_com.range(8*k2+7,8*k2);
      x.update(hcb,32);
      size_t obit=0;
      auto slab_byte=[&](int s,size_t j)->uint8_t{ const ap_uint<512>* base=(s<7)? &C[0][(size_t)s*chunks] : &C[1][(size_t)(s-7)*chunks];
          return (uint8_t)base[j>>6].range(8*(int)(j&63)+7,8*(int)(j&63)); };
      for(int s=0;s<15;s++){ int sh=(int)(obit&7); size_t ob=obit>>3, nby=(size_t)(l_hat+7)/8;
          if(sh==0){ for(size_t j=0;j<nby;j++) corr[ob+j]=slab_byte(s,j); }
          else { uint8_t carry=corr[ob]&(uint8_t)((1u<<sh)-1);
                 for(size_t j=0;j<nby+1;j++){ uint8_t b2=(j<nby)? slab_byte(s,j):0;
                     corr[ob+j]=(uint8_t)(carry|(b2<<sh)); carry=(uint8_t)(b2>>(8-sh)); } }
          obit+=(size_t)l_hat; }
      x.update(corr, obit>>3);
      uint8_t ivb[16]; std::memcpy(ivb,riv+16,16); x.update(ivb,16);
      x.finalize(0x02,chall1_d,96); }
    { int bad=0; for(int j=0;j<96;j++) if(chall1_d[j]!=hexb(chall1_hex,j)) bad++;
      if(bad){printf("[FAIL] FS chall1 (%d/96)\n",bad);ok=false;} else printf("[ok] FS chall1 == swanky (self-hosted)\n"); }
    ap_uint<128> r0=le16ap(chall1_d),    r1=le16ap(chall1_d+16), r2=le16ap(chall1_d+32),
                 r3=le16ap(chall1_d+48), s0=le16ap(chall1_d+64), s1=le16ap(chall1_d+80);
    double t_ch1=ms(t0); t0=now();

    commit_hash_half(2,0, root,iv, l,l_hat, z,z,z,z,z,z, SD[0],U0IO,U ,V0,C[0],CI[0],VT[0],UT[0], z,z,ap_uint<32>(0),SCR, reinterpret_cast<const ap_uint<256>*>(V0), reinterpret_cast<const ap_uint<256>*>(U));
    commit_hash_half(3,0, root,iv, l,l_hat, r0,r1,r2,r3,s0,s1, SD[0],U0IO,U ,V0,C[0],CI[0],VT[0],UT[0], z,z,ap_uint<32>(0),SCR, reinterpret_cast<const ap_uint<256>*>(V0), reinterpret_cast<const ap_uint<256>*>(U));
    commit_hash_half(2,1, root,iv, l,l_hat, z,z,z,z,z,z, SD[1],U0D ,UD,V1,C[1],CI[1],VT[1],UT[1], z,z,ap_uint<32>(0),SCR, reinterpret_cast<const ap_uint<256>*>(V1), reinterpret_cast<const ap_uint<256>*>(UD));
    commit_hash_half(3,1, root,iv, l,l_hat, r0,r1,r2,r3,s0,s1, SD[1],U0D ,UD,V1,C[1],CI[1],VT[1],UT[1], z,z,ap_uint<32>(0),SCR, reinterpret_cast<const ap_uint<256>*>(V1), reinterpret_cast<const ap_uint<256>*>(UD));
    double t_m3=ms(t0); t0=now();
    ap_uint<256> h_v=0;
    { ap_uint<256> vtf[72]; for(int w=0;w<GGM_HALF_VTILDA;w++){ vtf[w]=VT[0][w]; vtf[GGM_HALF_VTILDA+w]=VT[1][w]; }
      shake128_coms(vtf,72,h_v); }
    { int bad=0; for(int i=0;i<144;i++) if((int)UT[0][i]!=hexb(ut_exp,i)) bad++;
      if(bad){printf("[FAIL] u_tilda (%d/144)\n",bad);ok=false;} else printf("[ok] u_tilda == swanky (DERIVED chall1)\n"); }
    { int bad=0; for(int k=0;k<32;k++) if((int)h_v.range(8*k+7,8*k)!=hexb(hv_exp,k)) bad++;
      if(bad){printf("[FAIL] h_V (%d/32)\n",bad);ok=false;} else printf("[ok] h_V == swanky\n"); }

    ge_accum_t gv;
    vliw_gate_eval(BUN,nb,num_ands,PB,(pload_mode?0:pc),U,VFULL,z,  chunks,GE_D,TERMS,&gv,1,FS0,FS1,FS2,FS3,FS4,GE_D2,0,SPB);
    double t_ge1=ms(t0); t0=now();
    { for(int k=0;k<l;k++) db[k]=(uint8_t)(wbits[k]^(int)U[k>>9][k&511]);
      int bad=0; for(int k=0;k<l;k++) if((int)GE_D[k>>9][k&511]!=(int)db[k]) bad++;
      if(bad){printf("[FAIL] d (%d)\n",bad);ok=false;} else printf("[ok] d == wbits^u (ge pass1)\n"); }
    ap_uint<128> chi=0;
    { MerlinTranscript m2=mt; uint8_t utb[144]; for(int i=0;i<144;i++) utb[i]=(uint8_t)UT[0][i];
      m2.append_message("u_tilda",utb,144);
      uint8_t hvb[32]; for(int k2=0;k2<32;k2++) hvb[k2]=(uint8_t)h_v.range(8*k2+7,8*k2);
      m2.append_message("h_V",hvb,32);
      m2.append_message("d: commitment to witness",db,l);
      uint8_t chid[16]; m2.challenge_bytes("chi_i: witness challenge",chid,16); chi=le16ap(chid); }
    if(chi!=chi_exp){printf("[FAIL] FS chi\n");ok=false;} else printf("[ok] FS chi == swanky (self-hosted)\n");
    double t_chi=ms(t0); t0=now();
    vliw_gate_eval(BUN,0,num_ands,PB,0,U,VFULL,chi,chunks,GE_D,TERMS,&gv,2,FS0,FS1,FS2,FS3,FS4,GE_D2,0,SPB);
    double t_ge2=ms(t0);
    if(gv.a0_tilde!=exp0){printf("[FAIL] a0_tilde\n");ok=false;} else printf("[ok] a0_tilde == swanky (DERIVED chi)\n");
    if(gv.a1_tilde!=exp1){printf("[FAIL] a1_tilde\n");ok=false;} else printf("[ok] a1_tilde == swanky (DERIVED chi)\n");

    printf("--- csim model wall times (NOT silicon; ge prints its own cycle model) ---\n");
    printf("  fs0 %.1f  mode4x2 %.1f  chall1 %.1f  mode3x2 %.1f  ge1 %.1f  chi %.1f  ge2 %.1f ms\n",
           t_fs0,t_m4,t_ch1,t_m3,t_ge1,t_chi,t_ge2);
    printf(ok? "[PASS] PROVER host-model end-to-end (%s): real FS, all outputs == swanky\n"
             : "[FAIL] PROVER host-model end-to-end (%s)\n", CIRC);
    return ok?0:1;
}
