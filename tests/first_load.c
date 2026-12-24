/* Exercise the same boot flow as PS5 with a virtual pad and no network. */
#include "guest.h"
#include "player_menu.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static uint32_t screen[1920*1080];
static unsigned trace_reads;
static uint64_t test_clock(void) { return 10u * ++trace_reads; }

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

static int earlier(const void *a, const void *b) {
    uint64_t x=*(const uint64_t*)a, y=*(const uint64_t*)b;
    return (x>y)-(x<y);
}

// Host-only directional inputs. Times end at app_frame return, excluding
// scanout and controller hardware. No capture files in the measured loop.
static int menu_test(AppPad pads[4], unsigned seconds, unsigned ports) {
    uint64_t start=micros(),deadline=start+(uint64_t)seconds*1000000;
    uint64_t arrived=0,measure=0,press=0,done=0,last_gx=0;
    uint64_t latency[64],intervals[4096];
    unsigned events=0,seen=0,shown=0,vi=0,last_vi=0,samples=0;
    int direction=1,selected=0,expected=0;
    for (;;) {
        uint64_t now=micros();
        if (now>=deadline) break;
        unsigned ms=(unsigned)((now-start)/1000);
        pads[0].buttons=(!arrived && ms>8500 && ms%1400<240) ? 0x4000 : 0;
        if (arrived && !measure && now-arrived>=900000) {
            shown=guest_presented();
            vi=guest_retraces();
            measure=now;
        }
        if (measure && !expected && (!press || now-press>=600000) &&
            deadline-now>500000 && events<sizeof latency/sizeof *latency) {
            if (selected==1) direction=1;
            if (selected==(int)ports) direction=-1;
            expected=selected+direction;
            press=now;
        }
        pads[0].ly=press && now-press<100000 ? (direction>0 ? 255 : 0) : 128;
        app_frame(screen,1920,now,pads);
        done=micros();
        unsigned gx=guest_presented();
        last_vi=guest_retraces();
        if (ms>10000 && gx!=seen) {
            if (measure) {
                if (last_gx && samples<sizeof intervals/sizeof *intervals)
                    intervals[samples++]=done-last_gx;
                last_gx=done;
            }
            int row=selected_player(screen,1920);
            if (!arrived && row==1) {
                arrived=done;
                selected=row;
                printf("player menu at %u ms\n",ms);
                capture("controllers");
            } else if (measure && expected && row==expected) {
                latency[events++]=done-press;
                selected=row;
                expected=0;
            } else if (measure && row && row!=selected) {
                fprintf(stderr,"Unexpected highlight %d, previously %d\n",row,selected);
                return 0;
            }
        }
        seen=gx;
        if (expected && done-press>500000) {
            fprintf(stderr,"No response from row %d to %d after 500 ms\n",selected,expected);
            return 0;
        }
        int wait=1000000/app_target_fps()-(int)(micros()-now);
        if (wait>0) usleep(wait);
    }
    if (!events || !measure || !samples || !selected_player(screen,1920)) {
        fprintf(stderr,"Could not measure player selection. Run at least 27 seconds with 2-4 pads.\n");
        return 0;
    }
    double elapsed=(done-measure)/1e6;
    double rate=(last_vi-vi)/elapsed;
    qsort(intervals,samples,sizeof *intervals,earlier);
    qsort(latency,events,sizeof *latency,earlier);
    printf("Player menu %.2fs, %.2f GX fps, %.2f VI Hz, frame time p95 %.1f ms\n",
           elapsed,(seen-shown)/elapsed,rate,intervals[samples-1-samples/20]/1000.);
    printf("%u moves, input to highlight median %.1f ms, p95 %.1f ms, max %.1f ms\n",
           events,
           (latency[events/2]+latency[(events-1)/2])/2000.,
           latency[events-1-events/20]/1000.,latency[events-1]/1000.);
    return !expected && events>=6 && rate>56 && rate<63;
}

int main(int argc, char **argv) {
    unsigned hz=argc>1 ? atoi(argv[1]) : 60;
    unsigned seconds=argc>2 ? atoi(argv[2]) : 14;
    unsigned ports=argc>3 ? atoi(argv[3]) : 1;
    unsigned height=argc>4 ? atoi(argv[4]) : 448;
    assert(ports>=1 && ports<=4);
    assert(hz==60 || hz==120);
    // Give each smoke run an explicit configuration. Never touch PS5 settings.
    FILE *settings=fopen("build/preview/port-settings.ini","w");
    assert(settings);
    fprintf(settings,"frame_cap = %u\nrender_height = %u\ndebug_info = 1\n",hz,height);
    assert(fclose(settings)==0);
    AppPad pads[4]={{0,128,128,128,128,0,0,1}};
    for (unsigned i=1;i<ports;++i) pads[i]=pads[0];
    int probe=argc>5 && !strcmp(argv[5],"probe2") ? 2 : argc>5 && !strcmp(argv[5],"probe");
    int grid=argc>5 && !strcmp(argv[5],"grid");
    int filters=argc>5 && !strcmp(argv[5],"filters");
    int race=grid || filters || (argc>5 && !strcmp(argv[5],"race"));
    const char *path=race ? "build/preview/race-test.once" : "build/preview/menu-test.once";
    if (probe || race) {
        FILE *marker=fopen(path,"w");
        assert(marker);
        if (grid) fputc('g',marker);
        else if (filters) fputc('f',marker);
        else if (probe==2) fputc('2',marker);
        else if (!race) memset(pads,0,sizeof pads);
        assert(!fclose(marker));
    }
    app_init("build/title/PPSA94042/game","build/preview",hz);
    assert(app_target_fps()==(int)hz);
    if (probe || race) {
        assert(access(path,F_OK)<0);
        FILE *log=race ? fopen("build/preview/boot.log","r") : NULL;
        if (race) assert(log && !fseek(log,0,SEEK_END));
        uint64_t end=micros()+seconds*1000000ull;
        while (micros()<end) {
            uint64_t now=micros();
            app_frame(screen,1920,now,pads);
            int wait=1000000/app_target_fps()-(int)(micros()-now);
            if (wait>0) usleep(wait);
        }
        capture(race ? "race-end" : "probe-end");
        int ok=selected_player(screen,1920)==probe;
        if (race) {
            char line[256];
            ok=0;
            while (fgets(line,sizeof line,log)) {
                if (strstr(line,"speedometer active ")) fputs(line,stdout);
                if (!strstr(line,grid ? "Grid start " : "Single-player race ")) continue;
                fputs(line,stdout);
                const char *counts=strstr(line," GX=");
                unsigned gx,interp,rendered,slow,longest;
                assert(counts && sscanf(counts," GX=%u over21ms=%*u longest_us=%*u"
                    " interp=%u rendered=%u over12500us=%u image_max_us=%u",
                    &gx,&interp,&rendered,&slow,&longest)==5);
                assert(gx && rendered==gx+interp && slow<=rendered && longest);
                ok=1;
            }
            fclose(log);
        }
        app_shutdown();
        printf("%s one-shot %s\n",race?"Race":"Player menu",ok?"PASS":"FAILED");
        fflush(NULL);
        _Exit(ok ? 0 : 1);
    }
    if (argc>5 && !strcmp(argv[5],"menu")) {
        assert(ports>=2);
        int ok=menu_test(pads,seconds,ports);
        capture("menu-end");
        app_shutdown();
        printf("Player menu %s\n",ok?"PASS":"FAILED");
        fflush(NULL);
        _Exit(ok ? 0 : 1);
    }
    uint64_t start=micros();
    // Do not send Cross during startup. A valid image must boot by itself.
    unsigned prev=0,vi=0,gx=0,interp=0,frames=0,visible=0,players_at=0;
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
            if (!prev) assert(guest_retraces()>0);
            unsigned retraces=guest_retraces(), shown=guest_presented(), generated=guest_interpolated();
            printf("%5ums   UI %3u   VI %3u   GX %3u   total %u   interp %3u   rendered %3u\n",
                   ms,frames-prev,retraces-vi,shown-gx,shown,generated-interp,shown-gx+generated-interp);
            fflush(stdout);
            prev=frames; vi=retraces; gx=shown; interp=generated; last=now;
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
    printf("Mean VI %.2f Hz, mean GX %.2f fps at %u Hz output target, "
           "mean interpolated %.2f fps, mean rendered %.2f fps\n",
           rate,elapsed>0 ? gx/elapsed : 0,hz,elapsed>0 ? interp/elapsed : 0,elapsed>0 ? (gx+interp)/elapsed : 0);
    int ok=gx>5 && vi>5 && visible>500 && rate>56 && rate<63 &&
           (screen[24*1920+24]==0xff585858 || screen[24*1920+340]==0xff585858 ||
            screen[24*1920+12]==0xff585858);
    if (ports>1 && seconds>=30 && !players_at) {
        fprintf(stderr,"Failed to recognize the player selection screen\n");
        ok=0;
    }
    // Trace exactly one frame, then leave the timing clock disabled.
    guest_measure_frames(test_clock);
    app_frame(screen,1920,micros(),pads);
    GuestWork trace=guest_work();
    assert(trace_reads==4 && trace.queue_us==10 && trace.render_us==10 && trace.present_us==10);
    guest_measure_frames(NULL);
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
    assert(trace_reads==4);
    capture("in-game-settings");
    pads[0].buttons=0;
    app_frame(screen,1920,micros(),pads);
    pads[0].buttons=0x800;
    app_frame(screen,1920,micros(),pads);
    capture("system");
    app_shutdown();
    printf("GX output %s, %u nonuniform samples\n",ok?"PASS":"FAILED",visible);
    fflush(NULL);
    _Exit(ok ? 0 : 1); /* detached guest workers live until process exit */
}
