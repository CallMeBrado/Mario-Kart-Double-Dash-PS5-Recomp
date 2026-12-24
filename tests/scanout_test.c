#include "scanout.h"
#include <stdlib.h>
#include <stdio.h>
#include <assert.h>
#include <string.h>
static unsigned offset(unsigned x, unsigned y) {
  unsigned mix = ((y << 4) & 0x70u) ^ ((y << 5) & 0xf00u) ^ ((y << 9) & 0x1000u) ^
                 ((y << 8) & 0x4000u) ^ ((x << 2) & 0xcu) ^ ((x << 5) & 0x380u) ^
                 ((x << 4) & 0x400u) ^ ((x << 6) & 0x800u) ^ ((x << 9) & 0xa000u);
  return (((y >> 7) * 15 + (x >> 7)) << 16) | mix;
}
int main(void) {
  uint32_t *src=malloc(FRAME_W*FRAME_H*4);
  uint8_t *dst=aligned_alloc(64, FRAME_SLOT);
  memset(dst,0,FRAME_SLOT);
  for (int n=0;n<FRAME_W*FRAME_H;n++) src[n]=n+1;
  scanout_copy(dst,src);
  for (int y=0;y<FRAME_H;++y) for (int x=0;x<FRAME_W;++x)
      assert(*(uint32_t*)(dst+offset(x,y))==src[y*FRAME_W+x]);
  puts("all visible 1920x1080 pixels round-trip correctly");
  free(src);
  free(dst);
  return 0;
}
