/* Times the parts of the library on this machine: encoder, decoder, transmit, receive, search.
 *   cc -O3 -ffast-math -std=c99 -o ../build/speed_test speed_test.c escher.c -lm
 *   ../build/speed_test WEIGHTS.bin CN0_DB_HZ [SECONDS] */
#include "escher.h"
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <time.h>
static double now(void){return (double)clock()/CLOCKS_PER_SEC;}
static float gauss(void){float u=(rand()+1.0f)/(RAND_MAX+2.0f),v=(rand()+1.0f)/(RAND_MAX+2.0f);return sqrtf(-2*logf(u))*cosf(6.2831853f*v);}
int main(int argc,char**argv){
  escher_t*e=escher_open(argv[1]); float cn0=atof(argv[2]); int secs=argc>3?atoi(argv[3]):30, n=secs*16000;
  float*x=malloc(4*n); for(int i=0;i<n;i++){float t=i/16000.0f; x[i]=0.1f*sinf(6.2831853f*(120+30*sinf(t))*t)*(0.5f+0.5f*sinf(3*t))+0.01f*gauss();}
  float v[88],csi[44],o[480*4]; for(int i=0;i<44;i++)csi[i]=1;
  double t=now(); for(int i=0;i+480<=n;i+=480) escher_encode_frame(e,x+i,v); double te=now()-t;
  t=now(); for(int i=0;i+480<=n;i+=480) escher_decode_frame(e,v,csi,o); double td=now()-t;
  float*d=malloc(4*(n*3/2+20000)); t=now(); int k=escher_tx(e,x,n,d); k+=escher_tx_end(e,d+k); double ttx=now()-t;
  float*iq=malloc(8*k); double ph=0; escher_fm(d,k,&ph,iq); float s=sqrtf(24000.0f/powf(10,cn0/10)/2);
  for(int i=0;i<2*k;i++) iq[i]+=s*gauss();
  static float y[2*1440+24000]; int tot=0; escher_status_t st; t=now();
  for(int i=0;i+1440<=k;i+=1440) tot+=escher_rx(e,iq+2*i,1440,y); double trx=now()-t; escher_rx_status(e,&st);
  /* noise only: searching */
  for(int i=0;i<2*k;i++) iq[i]=s*gauss(); escher_rx_reset(e); t=now();
  for(int i=0;i+1440<=k;i+=1440) escher_rx(e,iq+2*i,1440,y); double tn=now()-t;
  printf("%d s. encoder %.1fx, decoder %.1fx, tx %.1fx, rx locked %.1fx (out %d, cn0 %.1f), rx searching noise %.1fx\n",secs,secs/te,secs/td,secs/ttx,secs/trx,tot,st.cn0_db,secs/tn);
  printf("ms per second of signal: encoder %.1f decoder %.1f rx %.1f (rx minus decoder %.1f) search %.1f\n",1000*te/secs,1000*td/secs,1000*trx/secs,1000*(trx-td)/secs,1000*tn/secs);
}
