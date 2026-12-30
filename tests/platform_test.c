#include <time.h>
#include <stdio.h>
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <errno.h>
static int fail_create;
static int start_thread(pthread_t *t, const pthread_attr_t *a, void *(*run)(void *), void *arg)
{
    return fail_create ? EAGAIN : pthread_create(t,a,run,arg);
}
static uint64_t elapsed;
static int fake_clock(int id,struct timespec *ts) { ts->tv_sec=elapsed/1000000;ts->tv_nsec=(elapsed%1000000)*1000;return 0;}
static FILE *fake_open(const char *path,const char *mode){return NULL;}
#define clock_gettime fake_clock
#define fopen fake_open
#define pthread_create start_thread
#define main ps5_main
#define MKDD_GUEST 1
#include "ps5.c"
#undef main
#undef pthread_create
static int supported=1, restore, period=8342, userids[4]={1,2,3,4}, foreground=1;
static int initial=-1, list_error, registered_error;
static int name_error;
int32_t sceUserServiceGetUserName(int32_t user,char *name,size_t size){
    assert(user==4 && size>=17);
    if (name_error) return -1;
    snprintf(name,size,"Local Player-4");
    return 0;
}
int sceVideoOutIsOutputSupported(int32_t h,uint32_t m,const void*a,const void*b,const void*c){return supported;}
int sceVideoOutConfigureOutput(int32_t h,uint32_t m,const void*a,const void*b,const void*c){if(m==1)++restore;return 0;}
int sceVideoOutWaitVblank(int32_t h){elapsed+=period;return 0;}
static int pending;
int sceVideoOutIsFlipPending(int32_t h) {
    if (pending<=0) return pending;
    --pending;
    return 1;
}
static void test_overlap(void) {
    assert(!can_overlap(60,16682) && can_overlap(60,16683));
    assert(!can_overlap(30,20000) && !can_overlap(120,21000));
    uint64_t start=elapsed;
    pending=2;
    assert(finish_flip(1)==0 && elapsed==start+2*period);
    assert(finish_flip(1)==0 && elapsed==start+2*period);
    pending=-5;
    assert(finish_flip(1)==-5 && elapsed==start+2*period);
    pending=0;
}
int32_t sceUserServiceGetLoginUserIdList(int32_t users[4]){memcpy(users,userids,16);return list_error;}
int32_t sceUserServiceGetForegroundUser(int32_t *u){*u=foreground;return foreground==-1 ? -1 : 0;}
int32_t sceUserServiceGetInitialUser(int32_t *u){*u=initial;return initial==-1 ? -1 : 0;}
int32_t sceUserServiceGetRegisteredUserIdList(int32_t users[16]){
    memset(users,-1,16*sizeof(*users));
    users[0]=1; users[1]=2; users[15]=4;
    return registered_error;
}
static void test_owner(void) {
    for(int i=0;i<4;++i) close_pad(i);
    foreground=1;
    assert(launch_user()==1);
    list_error=-1; assert(launch_user()==-1); list_error=0;
    registered_error=-1; assert(launch_user()==-1); registered_error=0;
    foreground=2; assert(launch_user()==-1); // registered but signed out
    initial=1;
    foreground=3; assert(launch_user()==-1); // guest
    foreground=-1; assert(launch_user()==-1); // ambiguous
    userids[1]=userids[2]=userids[3]=-1;
    assert(launch_user()==1);
    userids[1]=4;
    foreground=4;
    save_owner=launch_user();
    assert(save_owner==4);
    char name[64];
    assert(online_user(4,name) && !strcmp(name,"Local Player-4"));
    name_error=1;
    assert(online_user(4,name) && !*name);
    name_error=0;
    foreground=1;
    refresh_users();
    assert(slots[0].user==4 && slots[1].user==1);
    assert(!online_user(4,NULL) && !online_user(4,name) && !online_user(1,name));
    userids[1]=3;
    refresh_users();
    assert(slots[0].handle==-1 && slots[1].user==1 && slots[2].user==3);
    userids[2]=4;
    foreground=4;
    refresh_users();
    assert(slots[0].user==4 && save_owner==4);
    assert(online_user(4,NULL) && online_user(4,name));
}
int32_t scePadOpen(int32_t userID,int32_t type,int32_t index,void *param){return userID;}
int32_t scePadClose(int32_t h){return 0;}
static unsigned vibe_calls[8],modes[8],levels[8];
int32_t scePadSetVibrationMode(int32_t handle,int32_t mode) {
    assert(handle>=0 && handle<8 && mode==2);
    modes[handle]++;
    return 0;
}
int32_t scePadSetVibration(int32_t handle,const OrbisPadVibeParam *param) {
    assert(handle>=0 && handle<8 && param->lgMotor==param->smMotor);
    assert(modes[handle]);
    vibe_calls[handle]++;
    levels[handle]=param->lgMotor;
    return 0;
}
static uint32_t extra;
int32_t scePadReadState(int32_t h,OrbisPadData*d){d->connected=1;d->buttons=(1u<<h)|extra;d->leftStick.x=h;d->analogButtons.l2=255;return 0;}
static AppPad sent[4];
static int player_menu;
int net_at_menu(void) { return player_menu; }
unsigned guest_retraces(void) { return 300; }
unsigned guest_submitted(void) { return 299; }
unsigned guest_presented(void) { return 100; }
unsigned guest_interpolated(void) { return 98; }
GuestWork guest_work(void) { return (GuestWork){1700,32123,1,1,1,300,23500,2300,1000,901,1020,16384,62,7,2,16,1,123,45,1,15}; }
static void test_timing(void)
{
    static uint32_t pixels[FRAME_W*FRAME_H];
    FrameTiming t={0};
    for (unsigned i=0;i<3000;++i) {
        uint64_t start=1000000ull+50000ull*i;
        int running=timing_sample(&t,pixels,start,start+20,start+40000,start+42000,start+50000);
        assert(running==(i<2999));
        if (i==98) {
            assert(t.frames==99 && t.slow==99 && t.menu==0 && t.over_budget==99);
            assert(t.draw==99*39980 && t.submit==99*2000 && t.wait==99*8000);
            assert(!t.queue_us && !t.render_us && !t.present_us && !t.results && !t.compact);
        }
        if (i%100==99) {
            assert(!t.frames && !t.slow && t.longest==0);
            assert(t.vi==300 && t.sent==299 && t.gx==100 && t.mid==98);
        }
    }
    t=(FrameTiming){.detail=1};
    for (unsigned i=0;i<6000;++i) {
        uint64_t start=1000000ull+50000ull*i;
        int running=timing_sample(&t,pixels,start,start+20,start+40000,start+42000,start+50000);
        assert(running==(i<5999) && t.detail);
        assert(t.frames==(i+1)%20 && t.wide==t.frames);
        assert(t.commands==1700*t.frames && t.triangles==32123*t.frames);
        assert(t.over12==t.frames && t.eligible==1020*t.frames);
        assert(t.matched==1000*t.frames && t.moved==901*t.frames);
        assert(t.results==t.frames && t.compact==t.frames);
        assert(t.queue_us==300*t.frames && t.render_us==23500*t.frames && t.present_us==2300*t.frames);
        if (t.frames) {
            assert(t.peak_us==39980 && t.peak_cmds==1700 && t.peak_tri==32123);
            assert(t.hd_bytes==16384*t.frames && t.peak_hd==16384 && t.upload_peak_us==39980);
            assert(t.hd_us==62 && t.peak_hd_us==62 && t.hd_frame_bytes==16384);
            assert(t.hd_warm==7 && t.hd_reuse==2 && t.hd_binds==16 && t.hd_failed==1);
            assert(t.peak_render==23500 && t.peak_queue==300 && t.peak_present==2300);
        }
    }
    AppPad pads[4]={{.connected=1,.lx=160,.ly=114,.l2=9,.buttons=ORBIS_PAD_BUTTON_L2}};
    pads[3].buttons=ORBIS_PAD_BUTTON_CROSS;
    assert(!pad_activity(pads));
    pads[3].connected=1;
    assert(pad_activity(pads)==1);
    t=(FrameTiming){.detail=2,.pad_active=pad_activity(pads)};
    for (unsigned i=0;i<1800;++i) {
        uint64_t start=1000000ull+500000ull*i;
        int running=timing_sample(&t,pixels,start,start+20,start+40000,start+42000,start+500000);
        assert(running==(i<1799) && t.detail==2);
        assert(t.frames==(i+1)%2 && t.wide==t.frames);
        assert(t.gl_draws==123*t.frames && t.gl_culled==45*t.frames);
        assert(t.gl_pairs==t.frames && t.gl_shadows==15*t.frames);
        assert(t.pad_active==(i==0));
    }
}
static _Atomic unsigned samples;
void guest_set_pads(const AppPad pads[4])
{
    memcpy(sent,pads,sizeof sent);
    ++samples;
}
int sceKernelUsleep(uint32_t us)
{
    struct timespec delay = {0,us*1000L};
    return nanosleep(&delay,NULL);
}

static void test_poller(void)
{
    assert(!samples);
    fail_create=1;
    assert(!ps5_capture_pad(0) && !ps5_capture_pad(1) && !samples);
    fail_create=0;
    poller.attempted=0;
    assert(ps5_capture_pad(0));
    // Simulate a slow display frame. No calls to the main pad reader.
    for (int i=0; i<200 && samples<4; ++i) sceKernelUsleep(1000);
    stop_pad_poller();
    assert(samples>=4 && sent[0].connected && sent[0].buttons==2);

    // A touch seen first on the main thread must block a concurrent press.
    AppPad ui[4];
    extra=ORBIS_PAD_BUTTON_TOUCH_PAD;
    read_pads(1030000,ui);
    extra=0;
    ui[0].buttons=ORBIS_PAD_BUTTON_CROSS;
    publish_pads(ui,5000);
    assert(!sent[0].buttons && sent[1].buttons);

    // Drop state from the previously attached simulated controllers.
    for (int i=0;i<4;++i) close_pad(i);
    AppPad p[4]={{.connected=1},{.connected=1},{.connected=1},{.connected=1}};
    p[0].buttons=ORBIS_PAD_BUTTON_CROSS;
    publish_pads(p,10000);
    p[0].buttons=0;
    publish_pads(p,14000);
    assert(sent[0].buttons==ORBIS_PAD_BUTTON_CROSS);
    p[0].buttons=0;
    publish_pads(p,27000);
    assert(!sent[0].buttons);
    p[0].buttons=ORBIS_PAD_BUTTON_UP;
    publish_pads(p,28000);
    p[0].buttons=ORBIS_PAD_BUTTON_DOWN;
    publish_pads(p,29000);
    assert(sent[0].buttons==ORBIS_PAD_BUTTON_DOWN);

    p[0].buttons=ORBIS_PAD_BUTTON_TOUCH_PAD|ORBIS_PAD_BUTTON_CROSS;
    p[0].lx=255;
    p[1].buttons=ORBIS_PAD_BUTTON_CROSS;
    publish_pads(p,30000);
    assert(!sent[0].buttons && sent[0].lx==128 && sent[0].connected);
    assert(sent[1].buttons==ORBIS_PAD_BUTTON_CROSS);
    p[0].buttons=ORBIS_PAD_BUTTON_CROSS;
    publish_pads(p,34000);
    assert(!sent[0].buttons);
    ps5_capture_pad(1);
    publish_pads(p,38000);
    p[0].buttons=ORBIS_PAD_BUTTON_CIRCLE;
    publish_pads(p,42000);
    assert(!sent[0].buttons && (poller.ui_edges & ORBIS_PAD_BUTTON_CIRCLE));
    assert(sent[1].buttons==ORBIS_PAD_BUTTON_CROSS);
    publish_pads(p,46000);
    read_pads(2040000,ui);
    assert(ui[0].buttons & ORBIS_PAD_BUTTON_CIRCLE);
    read_pads(2050000,ui);
    assert(!(ui[0].buttons & ORBIS_PAD_BUTTON_CIRCLE));
    p[0].buttons=ORBIS_PAD_BUTTON_CROSS;
    publish_pads(p,47000);
    ps5_capture_pad(0);
    p[0].buttons=ORBIS_PAD_BUTTON_CROSS;
    publish_pads(p,48000);
    assert(!sent[0].buttons && !poller.ui_edges);
    p[1].connected=0;
    publish_pads(p,49000);
    assert(!sent[1].buttons && !sent[1].connected);
    p[0].buttons=ORBIS_PAD_BUTTON_CROSS;
    publish_pads(p,50000);
    assert(sent[0].buttons==ORBIS_PAD_BUTTON_CROSS);

    // A four-millisecond Triangle press on the player screen belongs
    // to the UI once, even if capture is still off for this frame.
    player_menu=1;
    p[0].buttons=ORBIS_PAD_BUTTON_TRIANGLE;
    publish_pads(p,70000);
    assert(!sent[0].buttons);
    p[0].buttons=0;
    publish_pads(p,74000);
    ps5_capture_pad(0);
    read_pads(2060000,ui);
    assert(ui[0].buttons & ORBIS_PAD_BUTTON_TRIANGLE);
    read_pads(2070000,ui);
    assert(!(ui[0].buttons & ORBIS_PAD_BUTTON_TRIANGLE));
    p[0].buttons=ORBIS_PAD_BUTTON_SQUARE;
    publish_pads(p,80000);
    assert(sent[0].buttons==ORBIS_PAD_BUTTON_SQUARE && !poller.ui_edges);
    player_menu=0;
    p[0].buttons=ORBIS_PAD_BUTTON_TRIANGLE;
    publish_pads(p,100000);
    assert(sent[0].buttons==ORBIS_PAD_BUTTON_TRIANGLE && !poller.ui_edges);
}
int main(void){
 assert(configure_refresh(1)==120);
 period=16683;assert(configure_refresh(1)==60 && restore==1);
 supported=0;period=8342;assert(configure_refresh(1)==60 && restore==1);
 AppPad p[4];read_pads(1,p);
 for(int i=0;i<4;i++){assert(p[i].connected && p[i].buttons==(1u<<(i+1)) && p[i].lx==i+1 && p[i].l2==255);}
 uint8_t rumble[4]={45,120,0,255};
 drive_motors(rumble,2);
 drive_motors(rumble,20000);
 assert(levels[1]==45 && levels[2]==120 && !levels[3] && levels[4]==255);
 assert(vibe_calls[1]==1 && vibe_calls[2]==1 && !vibe_calls[3] && vibe_calls[4]==1);
 drive_motors(rumble,110000);
 assert(vibe_calls[2]==2 && modes[2]==1);
 foreground=4;userids[1]=3;userids[2]=4;userids[3]=-1;read_pads(510000,p);
 assert(p[0].buttons==2 && !p[1].connected && p[1].lx==128 && p[1].l2==0 && p[2].buttons==8 && p[3].buttons==16);
 assert(levels[2]==0 && vibe_calls[2]==3);
 drive_motors((uint8_t[4]){0},520000);
 assert(!levels[1] && !levels[4] && !vibe_calls[3]);
 userids[3]=5;read_pads(1020000,p); assert(p[0].buttons==2 && p[1].buttons==32 && p[2].buttons==8 && p[3].buttons==16);
 test_poller();
 test_owner();
 test_overlap();
 test_timing();
 puts("Mocked display, four-pad mapping, asynchronous input, tap and menu capture checks passed");
}
