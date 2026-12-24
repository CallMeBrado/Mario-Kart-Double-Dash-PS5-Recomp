#include <time.h>
#include <stdio.h>
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
static uint64_t elapsed;
static int fake_clock(int id,struct timespec *ts) { ts->tv_sec=elapsed/1000000;ts->tv_nsec=(elapsed%1000000)*1000;return 0;}
static FILE *fake_open(const char *path,const char *mode){return NULL;}
#define clock_gettime fake_clock
#define fopen fake_open
#define main ps5_main
#include "ps5.c"
#undef main
static int supported=1, restore, period=8342, userids[4]={1,2,3,4}, foreground=1;
int sceVideoOutIsOutputSupported(int32_t h,uint32_t m,const void*a,const void*b,const void*c){return supported;}
int sceVideoOutConfigureOutput(int32_t h,uint32_t m,const void*a,const void*b,const void*c){if(m==1)++restore;return 0;}
int sceVideoOutWaitVblank(int32_t h){elapsed+=period;return 0;}
int32_t sceUserServiceGetLoginUserIdList(int32_t users[4]){memcpy(users,userids,16);return 0;}
int32_t sceUserServiceGetForegroundUser(int32_t *u){*u=foreground;return 0;}
int32_t sceUserServiceGetInitialUser(int32_t *u){return -1;}
int32_t scePadOpen(int32_t userID,int32_t type,int32_t index,void *param){return userID;}
int32_t scePadClose(int32_t h){return 0;}
int32_t scePadReadState(int32_t h,OrbisPadData*d){d->connected=1;d->buttons=(1u<<h);d->leftStick.x=h;d->analogButtons.l2=255;return 0;}
int main(void){
 assert(configure_refresh(1)==120);
 period=16683;assert(configure_refresh(1)==60 && restore==1);
 supported=0;period=8342;assert(configure_refresh(1)==60 && restore==1);
 AppPad p[4];read_pads(1,p);
 for(int i=0;i<4;i++){assert(p[i].connected && p[i].buttons==(1u<<(i+1)) && p[i].lx==i+1 && p[i].l2==255);}
 foreground=4;userids[1]=3;userids[2]=4;userids[3]=-1;read_pads(510000,p);
 assert(p[0].buttons==2 && !p[1].connected && p[1].lx==128 && p[1].l2==0 && p[2].buttons==8 && p[3].buttons==16);
 userids[3]=5;read_pads(1020000,p); assert(p[0].buttons==2 && p[1].buttons==32 && p[2].buttons==8 && p[3].buttons==16);
 puts("Mocked display mode checks and four-pad add/remove/reorder mapping passed");
}
