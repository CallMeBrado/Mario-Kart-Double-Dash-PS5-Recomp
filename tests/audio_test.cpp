#include "sound.h"
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <unistd.h>
extern void audio_push_dma(const int16_t *, uint32_t);
extern void audio_render(int16_t *, int);
uint32_t ai_stream_rate(){return 48000;}
uint32_t ai_volume_left(){return 255;}
uint32_t ai_volume_right(){return 255;}
void ai_stream_advance(unsigned){}
bool ai_stream_playing(){return false;}
bool iso_read(uint64_t, void *, uint32_t){return false;}

static void test_gain(){
   // Constant channel limits make any gain discontinuities measurable.
   constexpr unsigned n=AudioGain::frames;
   int16_t block[2*n];
   AudioGain gain;
   auto apply=[&](){
      for(unsigned i=0;i<n;i++){ block[2*i]=-32768; block[2*i+1]=32767; }
      gain.apply(block);
   };
   apply();
   for(unsigned i=0;i<n;i++)assert(block[2*i]==-32768 && block[2*i+1]==32767);
   audio_set_volume(0);
   apply();
   assert(block[0]==-32768 && block[1]==32767);
   for(unsigned i=2;i<2*n;i+=2){
      assert(block[i]>=block[i-2] && block[i]-block[i-2]<=129);
      assert(block[i+1]<=block[i-1] && block[i-1]-block[i+1]<=129);
   }
   assert(!block[2*n-2] && !block[2*n-1]);
   apply();
   for(auto s:block)assert(s==0);
   AudioGain startup_mute;
   block[0]=1234;
   startup_mute.apply(block);
   assert(block[0]==0);
   audio_set_volume(200);
   apply();
   assert(!block[0] && !block[1]);
   for(unsigned i=2;i<2*n;i+=2){
      assert(block[i]<=block[i-2] && block[i-2]-block[i]<=129);
      assert(block[i+1]>=block[i-1] && block[i+1]-block[i-1]<=129);
      assert(block[i]+block[i+1]>=-1 && block[i]+block[i+1]<=0);
   }
   assert(block[2*n-2]==-32768 && block[2*n-1]==32767);
   audio_set_volume(50);
   apply();
   apply();
   for(unsigned i=0;i<n;i++)assert(block[2*i]==-16384 && block[2*i+1]==16383);
   audio_set_volume(100);
}

int main(){
   test_gain();
   constexpr int n = 4800;
   int16_t dma[2*n];
   for(int i=0;i<n;i++){ dma[2*i] = (int16_t)__builtin_bswap16(16000); dma[2*i+1] = (int16_t)__builtin_bswap16(-18000);}
   audio_push_dma(dma,n);
   int16_t first[2]{};
   audio_render(first,1);
   assert(first[0] == -18000 && first[1] == 16000);
   assert(audio_open());
   unsigned peak = 0;
   for(int i=0;i<100 && !peak;i++){usleep(5000); peak = audio_peak();}
   assert(peak == 18000);
   audio_close();
   audio_close();
   audio_set_volume(50);
   audio_push_dma(dma,n);
   assert(audio_open());
   unsigned reduced=0;
   for(int i=0;i<100 && !reduced;i++){usleep(5000); reduced=audio_peak();}
   audio_close();
   assert(reduced==9000);
   audio_set_volume(100);
   printf("Audio passed, L=%d R=%d peak=%u half=%u\n", first[0],first[1],peak,reduced);
}
