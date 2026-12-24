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
int main(){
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
   printf("Audio passed, L=%d R=%d peak=%u\n", first[0],first[1],peak);
}
