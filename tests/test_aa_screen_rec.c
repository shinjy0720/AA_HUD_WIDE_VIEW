/* 1.1.14: the screen recording writes two files in turn (no rename: it fails on QNX /dev/shmem) and skips iDrive screens over
   Android Auto (NBT-AAD's /dev/shmem/nbt-aad-gctx). Host test: clang -Iaa -I<screencam.h dir> tests/test_aa_screen_rec.c */
#include <fcntl.h>
#define AAS_O_NEW (O_WRONLY|O_CREAT|O_TRUNC)
#define AAS_O_APPEND (O_WRONLY|O_CREAT|O_APPEND)
#define AAS_REC "/tmp/aas_rec_test_rec.yuv"
#define AAS_REC_OLD "/tmp/aas_rec_test_rec.yuv.old"
#define AAS_GCTX "/tmp/aas_rec_test_gctx"
#define AAS_REC_CAP (5u * (4u*2u*3u/2u + 32u))   /* 5 pictures of 4x2 */
#include "aa_screen.c"
#include <stdio.h>
#include <stdlib.h>
int rg_file_read(const char *p, char *b, unsigned c){(void)p;(void)b;(void)c;return 0;}
void rg_log_line(const char *s){(void)s;}
int rg_lower_priority(int m){(void)m;return 0;}
int aaw_route_active(void){return 1;}
int rgw_gear(void){return 0;}
static unsigned first_ms(const char *p){FILE*f=fopen(p,"rb");if(!f)return 0;char h[33]={0};fread(h,1,32,f);fclose(f);unsigned w,hh,ms;return sscanf(h,"AAS1 %u %u %u",&w,&hh,&ms)==3?ms:0;}
static long fsz(const char*p){FILE*f=fopen(p,"rb");if(!f)return -1;fseek(f,0,2);long n=ftell(f);fclose(f);return n;}
static void gctx(const char*t){FILE*f=fopen(AAS_GCTX,"w");fputs(t,f);fclose(f);}
int main(void){
  remove(AAS_REC);remove(AAS_REC_OLD);remove(AAS_GCTX);
  g_w=4;g_h=2; sc_u8 y[12]={0}; int fail=0;
  for(unsigned i=1;i<=12;i++) rec_put(y,i*1000,"probe");
  /* 12 pictures, 5 per file: rec 1-5, old 6-10, rec emptied for 11-12 */
  long pic=12+32;
  printf("rec %ld (first %u) old %ld (first %u)\n",fsz(AAS_REC),first_ms(AAS_REC),fsz(AAS_REC_OLD),first_ms(AAS_REC_OLD));
  if(fsz(AAS_REC)!=2*pic||first_ms(AAS_REC)!=11000||fsz(AAS_REC_OLD)!=5*pic||first_ms(AAS_REC_OLD)!=6000){puts("FAIL two files");fail=1;}
  /* restart: a new process appends to the smaller one (rec) */
  close(g_rec); g_rec=-1; g_recIdx=-1;
  rec_put(y,13000,"probe");
  if(fsz(AAS_REC)!=3*pic||fsz(AAS_REC_OLD)!=5*pic){puts("FAIL restart append");fail=1;}
  /* aa_visible */
  remove(AAS_GCTX); if(aa_visible()!=1){puts("FAIL no file");fail=1;}
  gctx("vc 3\n{}"); if(aa_visible()!=1){puts("FAIL before hold seen");fail=1;}
  gctx("vc 50002\n{}"); if(aa_visible()!=1){puts("FAIL hold");fail=1;}
  gctx("vc 3\n{}"); if(aa_visible()!=0){puts("FAIL iDrive menu");fail=1;}
  gctx("vc 508\n{}"); if(aa_visible()!=0){puts("FAIL call");fail=1;}
  gctx("vc 50002\n"); if(aa_visible()!=1){puts("FAIL back");fail=1;}
  gctx("garbage"); if(aa_visible()!=1){puts("FAIL garbage");fail=1;}
  /* 1.1.15: a half-size picture: 8x4 -> 4x2, each value the mean of its 2x2 block, its own size in its line */
  { remove(AAS_REC);remove(AAS_REC_OLD); close(g_rec); g_rec=-1; g_recIdx=-1;
    sc_u8 big[48]; for(int i=0;i<32;i++) big[i]=(sc_u8)((i%8)*10+(i/8)*100>255?255:(i%8)*10+(i/8)*100);   /* luma 8x4 */
    for(int i=0;i<8;i++){ big[32+i]=(sc_u8)(40+i*4); big[40+i]=(sc_u8)(200-i*4); }                        /* u, v 4x2 */
    g_half=(sc_u8*)malloc(64); rec_put_half(big,8,4,20000,"probe");
    FILE*f=fopen(AAS_REC,"rb"); char h[33]={0}; unsigned char d[12]; unsigned w=0,hh=0,ms=0; size_t n=0;
    if(f){fread(h,1,32,f); n=fread(d,1,12,f); fclose(f);} sscanf(h,"AAS1 %u %u %u",&w,&hh,&ms);
    int y00=(big[0]+big[1]+big[8]+big[9]+2)>>2, y31=(big[22]+big[23]+big[30]+big[31]+2)>>2, u0=(big[32]+big[33]+big[36]+big[37]+2)>>2, v1=(big[42]+big[43]+big[46]+big[47]+2)>>2;
    printf("half %ux%u ms %u bytes %zu: y %d %d u %d %d v %d %d\n",w,hh,ms,n,d[0],d[7],d[8],d[9],d[10],d[11]);
    if(w!=4||hh!=2||ms!=20000||n!=12||fsz(AAS_REC)!=32+12||d[0]!=y00||d[7]!=y31||d[8]!=u0||d[11]!=v1){puts("FAIL half picture");fail=1;} }
  puts(fail?"TEST FAIL":"TEST OK"); return fail;
}
