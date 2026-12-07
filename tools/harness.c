#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#define DECL(n) extern void n##_orig(void); extern void n##_core(void);
DECL(rw_xform_points) DECL(rw_xform_vectors) DECL(rw_xform_point) DECL(rw_xform_vector) DECL(rw_matmul_a) DECL(rw_matmul_b)
static void call(void (*f)(void), void *rax, void *rbx, long rcx, void *rdx){
  __asm__ volatile("call *%4" : "+a"(rax), "+b"(rbx), "+c"(rcx), "+d"(rdx) : "r"(f)
    : "memory","cc","rsi","rdi","r8","r9","r10","r11","xmm0","xmm1","xmm2","xmm3","xmm4","xmm5","xmm6","xmm7","st","st(1)","st(2)","st(3)","st(4)","st(5)","st(6)","st(7)");
}
static float rf(void){ /* varied magnitudes and signs */
  float m = (float)rand()/RAND_MAX*2-1; int e = rand()%24-12; return m*(float)(1<<12)*__builtin_ldexpf(1.0f,e)/4096.0f; }
#define N 64
int main(int argc,char**argv){
  unsigned short cw = (unsigned short)strtol(argv[1],0,16); __asm__ volatile("fldcw %0"::"m"(cw));
  srand(1234); long bad[6]={0}, tot[6]={0}; float maxrel=0;
  for(int it=0; it<200000; it++){
    float m[16], in[N*4], o1[N*4], o2[N*4];
    for(int i=0;i<16;i++) m[i]=rf(); for(int i=0;i<N*4;i++) in[i]=rf();
    struct { void (*a)(void),(*b)(void); int kind; } F[6]={
      {rw_xform_points_orig,rw_xform_points_core,0},{rw_xform_vectors_orig,rw_xform_vectors_core,0},
      {rw_xform_point_orig,rw_xform_point_core,1},{rw_xform_vector_orig,rw_xform_vector_core,1},
      {rw_matmul_a_orig,rw_matmul_a_core,2},{rw_matmul_b_orig,rw_matmul_b_core,3}};
    for(int f=0; f<6; f++){
      memset(o1,0x55,sizeof o1); memset(o2,0x55,sizeof o2); int cnt=1+rand()%(N/2); /* points: stride 12 bytes */
      for(int pass=0; pass<2; pass++){ void (*fn)(void)= pass?F[f].b:F[f].a; float *o= pass?o2:o1;
        switch(F[f].kind){
          case 0: call(fn,in,m,cnt,o); break;            /* eax=in ebx=m ecx=count edx=out */
          case 1: call(fn,in,m,0,o); break;              /* eax=in ebx=m edx=out */
          case 2: call(fn,o,m,3,in); break;              /* eax=out edx=in ebx=m ecx=3 */
          case 3: call(fn,in,m,(long)o,0); break;        /* eax=in ebx=m ecx=out */
        }}
      tot[f]++;
      if(memcmp(o1,o2,sizeof o1)){ bad[f]++;
        for(int i=0;i<N*4;i++) if(o1[i]!=o2[i]){ float r=__builtin_fabsf((o1[i]-o2[i])/(o1[i]?o1[i]:1)); if(r>maxrel)maxrel=r; } }
    }
  }
  const char*nm[6]={"xform_points","xform_vectors","xform_point","xform_vector","matmul_a","matmul_b"};
  for(int f=0;f<6;f++) printf("  %-14s %ld/%ld calls differ\n",nm[f],bad[f],tot[f]);
  printf("  max relative difference: %g\n",maxrel);
}
