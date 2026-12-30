// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The VOLE-ocity Authors
#include "proof_tail.h"
#include "fs_transcript.h"
#include <chrono>
#include <string>
#include <vector>
static double us(std::chrono::high_resolution_clock::time_point t0){ return std::chrono::duration<double,std::micro>(std::chrono::high_resolution_clock::now()-t0).count(); }
static std::string D;
static FILE* op(const char* n){ return std::fopen((D+"/"+n).c_str(),"r"); }
int main(int argc,char** argv){
    D=argv[1]; pt_init(); bool ok=true;
    auto chk=[&](bool c,const char* what){ std::printf("%s %s\n",c?"[ok]  ":"[FAIL]",what); if(!c) ok=false; };
    char rh[64],ih[64]; int l_hat=0; { FILE* f=op("gateeval_rootiv.hex"); std::fscanf(f,"%63s %63s %d",rh,ih,&l_hat); std::fclose(f); }
    PT128 root=pt_parse_msb(rh), iv=pt_parse_msb(ih); PTIv I=pt_iv(pt_to(iv));
    PTRef R; { FILE* a=op("proof_fs_dump.hex"); FILE* b=op("vole_open_dump.hex"); chk(pt_load_ref(a,b,R),"reference proof tail loaded"); if(a)std::fclose(a); if(b)std::fclose(b); }
    int l=0; char chi_h[64],a0h[64],a1h[64]; std::vector<uint8_t> w;
    { FILE* f=op("gateeval_meta_dump.hex"); std::fscanf(f,"%d %63s %63s %63s",&l,chi_h,a0h,a1h); w.resize(l); for(int k=0;k<l;k++){int x;std::fscanf(f,"%d",&x); w[k]=x&1;} std::fclose(f); }
    PT128 a0=pt_parse_msb(a0h), a1=pt_parse_msb(a1h), chi=pt_parse_msb(chi_h);
    PTOpen O; auto t=std::chrono::high_resolution_clock::now(); for(int r=0;r<1000;r++) pt_open(root,I,R.chall3,O); double t_open=us(t)/1000;
    chk(pt_open_eq(O,R.open),"opening (16 x 8 siblings + hidden-leaf commitment) == CPU prover");
    uint64_t hc_p[4]; { static uint64_t hs[PT_TAU*4]; static uint64_t coms[PT_LEAVES*4];
      for(int tt=0;tt<PT_TAU;tt++){ __m128i lv[2][PT_LEAVES]; int n=1,wv=0; lv[0][0]=pt_mmo(pt_m(root),I.root[tt]);
        for(int d=0;d<PT_DEPTH;d++){ for(int j=0;j<n;j++){ lv[wv^1][2*j]=pt_mmo(lv[wv][j],I.tree0); lv[wv^1][2*j+1]=pt_mmo(lv[wv][j],I.tree1);} n<<=1; wv^=1; }
        for(int j=0;j<PT_LEAVES;j++){ PT128 sd; pt_h0(pt_u(lv[wv][j]),I.iv,sd,&coms[j*4]); }
        pt_h1(coms,PT_LEAVES,&hs[tt*4]); }
      pt_h1(hs,PT_TAU,hc_p); }
    uint64_t hc_v[4]; t=std::chrono::high_resolution_clock::now(); PTPool P0; for(int r=0;r<200;r++) pt_recon_hcom(I,R.chall3,R.open,hc_v,P0); double t_rec1=us(t)/200;
    chk(std::memcmp(hc_p,hc_v,32)==0,"h_com rebuilt from the opening == h_com of the full trees");
    t=std::chrono::high_resolution_clock::now(); PTPool P4; P4.start_threads(4); uint64_t hc4[4]; t=std::chrono::high_resolution_clock::now(); for(int r=0;r<200;r++) pt_recon_hcom(I,R.chall3,R.open,hc4,P4); double t_rec16=us(t)/200; chk(std::memcmp(hc_p,hc4,32)==0,"h_com from the 4-thread pool agrees");
    { PTOpen B=R.open; B.cop[5][3].lo^=1; uint64_t hb[4]; pt_recon_hcom(I,R.chall3,B,hb,P0); chk(std::memcmp(hc_p,hb,32)!=0,"a flipped sibling bit changes h_com (negative control)"); }
    { FILE* f=op("proof_mask_coords.hex"); if(f){ ap_uint<128> vs=0,usx=0; char h[64];
        for(int i=0;i<128;i++){ std::fscanf(f,"%63s",h); vs^=gf128_mul_shared(pt_to(pt_parse_msb(h)),pt_to(PT_XP[i])); }
        for(int i=0;i<128;i++){ std::fscanf(f,"%63s",h); usx^=gf128_mul_shared(pt_to(pt_parse_msb(h)),pt_to(PT_XP[i])); }
        std::fclose(f);
        chk(pt_eq(pt_from(vs),R.vstar),"v* = sum v_i X^i == CPU prover"); chk(pt_eq(pt_from(usx),R.ustar),"u* = sum u_i X^i == CPU prover"); }
      else std::printf("[skip] proof_mask_coords.hex not present\n"); }
    chk(pt_eq(PT128{a0.lo^R.vstar.lo,a0.hi^R.vstar.hi},R.b_tilde),"b~ = a0 + v*"); chk(pt_eq(PT128{a1.lo^R.ustar.lo,a1.hi^R.ustar.hi},R.a_tilde),"a~ = a1 + u*");
    std::vector<uint8_t> ub; double t_vs=0;
    { FILE* f=op("gateeval_uv_dump.hex"); int ll=0; std::fscanf(f,"%d",&ll); ub.resize(ll); const int chunks=(l_hat+511)>>9;
      std::vector<uint8_t> V((size_t)128*chunks*64,0), U((size_t)chunks*64,0); char u1[8],lf[64],raw[64];
      for(int k=0;k<ll;k++){ std::fscanf(f,"%7s %63s %63s",u1,lf,raw); ub[k]=(u1[0]=='1'); if(ub[k]) U[k>>3]|=(uint8_t)(1<<(k&7));
          PT128 rw=pt_parse_msb(raw); for(int fr=0;fr<128;fr++){ uint64_t bit=(fr<64)? (rw.lo>>fr)&1 : (rw.hi>>(fr-64))&1; if(bit) V[(size_t)fr*chunks*64+(k>>3)]|=(uint8_t)(1<<(k&7)); } }
      std::fclose(f);
      if(ll>=l+PT_MASK){ t=std::chrono::high_resolution_clock::now(); PT128 vs{0,0}; for(int r=0;r<200;r++) vs=pt_vstar(V.data(),chunks,l); t_vs=us(t)/200;
          chk(pt_eq(vs,R.vstar),"v* from raw fraction-major V == CPU prover"); chk(pt_eq(pt_ustar(U.data(),l),R.ustar),"u* from packed u == CPU prover"); }
      else std::printf("[skip] uv dump has %d coords (< l+128 = %d): raw-V mask path is checked on the board\n",ll,l+PT_MASK); }
    { int lcs; static char c1[256],ut[512],hv[128]; FILE* f=op("vole_hash_dump.hex"); std::fscanf(f,"%d %255s %511s %127s",&lcs,c1,ut,hv); std::fclose(f);
      uint8_t utb[144]; for(int r=0;r<144;r++) utb[r]=(uint8_t)(((pt_hexn(ut[2*r])<<4)|pt_hexn(ut[2*r+1]))&1);
      uint8_t hvb[32]; pt_parse_bytes(hv,hvb,32);
      MerlinTranscript mt("basic happy test transcript");
      { auto app=[&](const char* lbl,uint64_t v){ uint8_t b[8]; for(int i=0;i<8;i++)b[i]=(uint8_t)(v>>(8*i)); mt.append_message(lbl,b,8); };
        app("lambda: security parameter",128); app("p: field size",2); app("r: VOLE size parameter",8); app("tau: repetition parameter",16); }
      uint8_t sig[128]; mt.challenge_bytes("statement signature",sig,128);
      MerlinTranscript m2=mt; m2.append_message("u_tilda",utb,144); m2.append_message("h_V",hvb,32);
      std::vector<uint8_t> db(l); for(int k=0;k<l;k++) db[k]=(uint8_t)(w[k]^(k<(int)ub.size()?ub[k]:0)); m2.append_message("d: commitment to witness",db.data(),l);
      uint8_t chid[16]; m2.challenge_bytes("chi_i: witness challenge",chid,16); uint8_t chb[16]; pt_bytes(chi,chb);
      chk(std::memcmp(chid,chb,16)==0,"chi re-derived == CPU prover");
      uint8_t bb[16],ab[16],zb[16]={0}; pt_bytes(R.b_tilde,bb); pt_bytes(R.a_tilde,ab);
      m2.append_message("b~: degree 0 commitment",bb,16); m2.append_message("a~: degree 1 commitment",ab,16); m2.append_message("assert_zero commitment",zb,16);
      uint8_t c3[16]; m2.challenge_bytes("decommitment challenge",c3,16);
      chk(std::memcmp(c3,R.chall3,16)==0,"chall3 = merlin(b~, a~, assert_zero) == CPU prover"); }
    std::printf("timing: opening %.2f us | v* from raw V %.1f us | h_com reconstruct %.0f us (1 thread) / %.0f us (4 helper threads)\n",t_open,t_vs,t_rec1,t_rec16);
    std::printf("%s\n",ok?"ALL OK":"FAILED"); return ok?0:1; }
