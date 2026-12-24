/* Exercise the same boot flow as PS5 with a virtual pad and no network. */
#include "guest.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static uint32_t screen[1920*1080];

static uint64_t micros(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec*1000000ull+ts.tv_nsec/1000;
}

static void capture(const char *name) {
    char path[160];
    snprintf(path,sizeof path,"build/preview/%s.bgra",name);
    FILE *f=fopen(path,"wb");
    assert(f && fwrite(screen,1,sizeof screen,f)==sizeof screen);
    fclose(f);
}

int main(int argc, char **argv) {
    unsigned hz=argc>1 ? atoi(argv[1]) : 60;
    unsigned seconds=argc>2 ? atoi(argv[2]) : 14;
    unsigned ports=argc>3 ? atoi(argv[3]) : 1;
    assert(ports>=1 && ports<=4);
    assert(hz==60 || hz==120);
    // Give each smoke run an explicit configuration. Never touch PS5 settings.
    FILE *settings=fopen("build/preview/port-settings.ini","w");
    assert(settings);
    fprintf(settings,"frame_cap = %u\nrender_height = 448\n",hz);
    assert(fclose(settings)==0);
    AppPad pads[4]={{0,128,128,128,128,0,0,1}};
    for (unsigned i=1;i<ports;++i) pads[i]=pads[0];
    app_init("build/title/PPSA94042/game","build/preview",hz);
    assert(app_target_fps()==(int)hz);
    uint64_t start=micros();
    app_frame(screen,1920,start,pads);
    capture("ready");
    pads[0].buttons=0x100000;
    app_frame(screen,1920,start+1,pads);
    app_frame(screen,1920,start+1000001,pads);
    capture("settings");
    pads[0].buttons=0;
    app_frame(screen,1920,start+1010000,pads);
    pads[0].buttons=0x800; // R1 to System
    app_frame(screen,1920,start+1011000,pads);
    pads[0].buttons=0x40;  // Down to Debug info
    app_frame(screen,1920,start+1012000,pads);
    pads[0].buttons=0x4000; // Cross toggles it on
    app_frame(screen,1920,start+1013000,pads);
    assert(screen[24*1920+24]==0xff585858); // HUD border
    capture("system");
    pads[0].buttons=0x2000;
    app_frame(screen,1920,start+1020000,pads);
    pads[0].buttons=0;
    app_frame(screen,1920,start+1030000,pads);
    pads[0].buttons=0x4000;
    app_frame(screen,1920,micros(),pads);
    pads[0].buttons=0;
    start=micros();
    unsigned prev=0,vi=0,gx=0,frames=0,visible=0,players_at=0;
    uint64_t last=start;
    while (micros()-start < (uint64_t)seconds*1000000) {
        uint64_t now=micros();
        unsigned ms=(unsigned)((now-start)/1000);
        unsigned cycle=ms%1400;
        pads[0].ly=128;
        pads[0].buttons=(ms>8500 && cycle<240) ? 0x4000 : 0;
        // Recognize the yellow H and final question mark in HOW MANY PLAYERS?
        // before pressing Down. Wait until the menu can accept directional input.
        if (ports>1 && ms>10000 && !players_at) {
            unsigned count=0;
            for (int x=436;x<517;x+=3) for (int y=62;y<121;y+=3) {
                uint32_t p=screen[y*1920+x];
                if (((p>>16)&255)>225 && ((p>>8)&255)>185 && (p&255)<155) ++count;
            }
            uint32_t hud=screen[67*1920+465] & 0xffffff;
            uint32_t bg=screen[180*1920+1500] & 0xffffff;
            if (count>180 && (hud&0xf0f000)==0xf0f000 && (hud&255)<128 &&
                (bg>>16)<90 && (bg&255)>(bg>>16)+48) {
                players_at=ms;
                printf("player menu at %u ms\n",ms);
                capture("controllers");
            }
        }
        if (players_at && ms-players_at<3100) {
            unsigned t=ms-players_at;
            pads[0].buttons=0;
            if (t>=900 && (t-900)/650<ports-1 && (t-900)%650<140) pads[0].ly=255;
        }
        for (unsigned i=1;i<ports;++i)
            pads[i].buttons=ms>23200 && cycle>=350 && cycle<610 ? 0x4000 : 0;
        if (ms>42000) for (unsigned i=0;i<ports;++i) pads[i].buttons=0x4000;
        app_frame(screen,1920,now,pads);
        frames++;
        if (now-last>=1000000u) {
            unsigned retraces=guest_retraces(), shown=guest_presented();
            printf("%5ums   UI %3u   VI %3u   GX %3u   total %u\n",ms,frames-prev,retraces-vi,shown-gx,shown);
            fflush(stdout);
            prev=frames; vi=retraces; gx=shown; last=now;
            char tag[32]; snprintf(tag,sizeof tag,"game-%02u",ms/1000);
            capture(tag);
            for (int y=128;y<1000;y+=5) for (int x=260;x<1640;x+=5)
                if ((screen[1920*y+x]&0xffffff)!=(screen[1920*510+960]&0xffffff)) ++visible;
        }
        int wait=1000000/app_target_fps()-(int)(micros()-now);
        if (wait>0) usleep(wait);
    }
    capture("last");
    double elapsed=(last-start)/1000000.0;
    double rate=elapsed>0 ? vi/elapsed : 0;
    printf("Mean VI %.2f Hz, mean GX %.2f fps at %u Hz output target\n",
           rate,elapsed>0 ? gx/elapsed : 0,hz);
    int ok=gx>5 && vi>5 && visible>500 && rate>56 && rate<63 &&
           screen[24*1920+24]==0xff585858;
    if (ports>1 && seconds>=30 && !players_at) {
        fprintf(stderr,"Failed to recognize the player selection screen\n");
        ok=0;
    }
    // Also exercise the overlay with actual game pixels behind it.
    pads[0].buttons=0x100000;
    uint64_t touch=micros();
    for (;;) {
        uint64_t now=micros();
        app_frame(screen,1920,now,pads);
        if (now-touch>=1000000) break;
        int delay=1000000/app_target_fps()-(int)(micros()-now);
        if (delay>0) usleep(delay);
    }
    assert(screen[220*1920+500]==0xff263480);
    capture("in-game-settings");
    app_shutdown();
    printf("GX output %s, %u nonuniform samples\n",ok?"PASS":"FAILED",visible);
    fflush(NULL);
    _Exit(ok ? 0 : 1); /* detached guest workers live until process exit */
}
