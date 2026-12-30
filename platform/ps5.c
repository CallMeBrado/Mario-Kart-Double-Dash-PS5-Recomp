/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "app.h"
#include "guest.h"
#include "scanout.h"
#ifdef MKDD_OPENGL
#include "gl_display.h"
#include "ui.h"
#endif
#ifdef MKDD_GUEST
#include "player_menu.h"
#include "net_client.h"
#endif

#include <orbis/Pad.h>
#include <orbis/UserService.h>
#include <ps5platform/kernel.h>
#include <ps5platform/videoout.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

extern int32_t sceUserServiceGetLoginUserIdList(int32_t users[4]);
extern int32_t sceUserServiceGetRegisteredUserIdList(int32_t users[16]);
extern int sceSystemServiceHideSplashScreen(void);
extern int sceKernelUsleep(uint32_t us);

#define DATA_DIR "/data/mkdd"
#define GAME_DIR "/app0/game"

static uint64_t time_us(void)
{
    struct timespec t = {0};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u;
}

/* Close each entry so the first failed bring-up step survives a forced exit.
 * Keep these diagnostics local, with no account IDs. */
static void record(const char *stage, int rc)
{
    FILE *f = fopen(DATA_DIR "/platform.log", "a");
    if (f) {
        fprintf(f, "%llu %s %d (0x%08x)\n", (unsigned long long)time_us(), stage,
                rc, (unsigned)rc);
        fclose(f);
    }
}

#ifdef MKDD_GUEST
// Optional local test for slowdowns that start after the boot captures.
// Mode 2 also distinguishes manual play from demos using one bit per second.
typedef struct {
    uint64_t start, mark, input, draw, submit, wait, longest;
    unsigned frames, menu, slow, vi, gx, mid, sent, over_budget, over12;
    uint64_t matched, moved, eligible;
    unsigned detail, wide, results, compact, peak_us, peak_tri, peak_cmds;
    uint64_t triangles, commands, queue_us, render_us, present_us, hd_bytes;
    unsigned peak_hd, peak_queue, peak_render, peak_present, upload_peak_us;
    unsigned hd_us,peak_hd_us,hd_frame_bytes,hd_warm,hd_reuse,hd_binds,hd_failed;
    unsigned pad_active;
    uint64_t gl_draws, gl_culled, gl_pairs, gl_shadows;
} FrameTiming;

// Sample physical buttons before app_frame can supply scripted inputs.
// Ignore analog axes and triggers to avoid reporting drift as player input.
static unsigned pad_activity(const AppPad pads[4])
{
    const uint32_t mask=ORBIS_PAD_BUTTON_OPTIONS | ORBIS_PAD_BUTTON_R1 |
        ORBIS_PAD_BUTTON_UP | ORBIS_PAD_BUTTON_DOWN | ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT |
        ORBIS_PAD_BUTTON_CROSS | ORBIS_PAD_BUTTON_CIRCLE | ORBIS_PAD_BUTTON_SQUARE | ORBIS_PAD_BUTTON_TRIANGLE;
    for (int i=0;i<4;++i)
        if (pads[i].connected && (pads[i].buttons & mask)) return 1;
    return 0;
}

static int timing_sample(FrameTiming *t, const uint32_t *pixels, uint64_t start,
                         uint64_t input, uint64_t draw, uint64_t submit, uint64_t end)
{
    if (!t->start) t->start=t->mark=start;
    t->input+=input-start;
    t->draw+=draw-input;
    t->submit+=submit-draw;
    t->wait+=end-submit;
    if (submit-start>16683) ++t->over_budget;
    if (end-start>t->longest) t->longest=end-start;
    if (end-start>21000) ++t->slow;
    if (end-start>12500) ++t->over12;
    if (t->detail) {
        GuestWork w=guest_work();
        t->wide+=w.wide;
        t->results+=w.results;
        t->compact+=w.compact;
        t->queue_us+=w.queue_us;
        t->render_us+=w.render_us;
        t->present_us+=w.present_us;
        t->triangles+=w.triangles;
        t->commands+=w.commands;
        t->matched+=w.matched;
        t->moved+=w.moved;
        t->eligible+=w.eligible;
        t->hd_bytes+=w.hd_bytes;
        if (w.hd_us>t->hd_us) t->hd_us=w.hd_us;
        if (w.hd_bytes>t->hd_frame_bytes) t->hd_frame_bytes=w.hd_bytes;
        t->hd_warm=w.hd_warm;
        t->hd_reuse=w.hd_reuse;
        t->hd_binds=w.hd_binds;
        t->hd_failed=w.hd_failed;
        t->gl_draws+=w.gl_draws;
        t->gl_culled+=w.gl_culled;
        t->gl_pairs+=w.gl_pairs;
        t->gl_shadows+=w.gl_shadows;
        if (w.hd_bytes && draw-input>t->upload_peak_us) t->upload_peak_us=(unsigned)(draw-input);
        if (draw-input>t->peak_us) {
            t->peak_us=(unsigned)(draw-input);
            t->peak_hd=w.hd_bytes;
            t->peak_hd_us=w.hd_us;
            t->peak_queue=w.queue_us;
            t->peak_render=w.render_us;
            t->peak_present=w.present_us;
            t->peak_tri=w.triangles;
            t->peak_cmds=w.commands;
        }
    }
    int row=selected_player(pixels,FRAME_W);
    t->menu+=(row!=0);
    ++t->frames;
    uint64_t interval=end-t->mark;
    if (interval<(t->detail ? 1000000 : 5000000)) return 1;
    unsigned n=t->frames, vi=guest_retraces(), gx=guest_presented();
    unsigned sent=guest_submitted();
    unsigned mid=guest_interpolated(), rendered=(gx-t->gx)+(mid-t->mid);
    unsigned elapsed=(unsigned)((end-t->start)/1000);
    FILE *f=fopen(DATA_DIR "/timing.log","a");
    if (f) {
        fprintf(f,"t=%u ms=%u out=%u vi=%u sent=%u gx=%u menu=%u row=%d "
                "pad_us=%u app_us=%u flip_us=%u wait_us=%u max_us=%u slow=%u over_budget=%u",
                elapsed,(unsigned)(interval/1000),n,vi-t->vi,sent-t->sent,gx-t->gx,t->menu,row,
                (unsigned)(t->input/n),(unsigned)(t->draw/n),(unsigned)(t->submit/n),
                (unsigned)(t->wait/n),(unsigned)t->longest,t->slow,t->over_budget);
        fprintf(f," mid=%u rendered=%u repeats=%u over12500=%u",
                mid-t->mid,rendered,n>rendered ? n-rendered : 0,t->over12);
        if (t->detail) {
            fprintf(f," matched=%u moved=%u eligible=%u",
                    (unsigned)t->matched,(unsigned)t->moved,(unsigned)t->eligible);
            fprintf(f," hd_peak_us=%u peak_hd_us=%u hd_frame_bytes=%u hd_preloaded=%u"
                      " hd_reused=%u hd_binds=%u hd_failed=%u",
                    t->hd_us,t->peak_hd_us,t->hd_frame_bytes,t->hd_warm,t->hd_reuse,
                    t->hd_binds,t->hd_failed);
            fprintf(f," hd_bytes=%llu peak_hd_bytes=%u hd_max_us=%u"
                      " peak_queue_us=%u peak_render_us=%u peak_present_us=%u",
                    (unsigned long long)t->hd_bytes,t->peak_hd,t->upload_peak_us,
                    t->peak_queue,t->peak_render,t->peak_present);
            fprintf(f," wide=%u cmds=%u tris=%u peak_app_us=%u peak_cmds=%u peak_tris=%u"
                      " results=%u compact=%u queue_us=%u render_us=%u present_us=%u",
                    t->wide,(unsigned)(t->commands/n),(unsigned)(t->triangles/n),
                    t->peak_us,t->peak_cmds,t->peak_tri,t->results,t->compact,
                    (unsigned)(t->queue_us/n),(unsigned)(t->render_us/n),(unsigned)(t->present_us/n));
            if (t->detail==2)
                fprintf(f," pad_active=%u gl_draws=%u gl_culled=%u gl_pairs=%u gl_shadows=%u",
                        t->pad_active,(unsigned)t->gl_draws,(unsigned)t->gl_culled,
                        (unsigned)t->gl_pairs,(unsigned)t->gl_shadows);
        }
        fputc('\n',f);
        fclose(f);
    }
    *t=(FrameTiming){.start=t->start,.mark=end,.vi=vi,.gx=gx,.mid=mid,.sent=sent,.detail=t->detail};
    if (t->detail==2) return elapsed<900000u;
    return elapsed<(t->detail ? 300000u : 150000u);
}
#endif

static _Noreturn void stop(const char *stage, int rc)
{
    record(stage, rc);
    /* Returning from this CRT's main is unreliable on the homebrew launcher.
     * Leave the title closeable through the system UI. */
    for (;;) sceKernelUsleep(1000000);
}

typedef struct {
    int32_t user, handle;
    uint32_t previous, taps;
    uint64_t until[16];
    uint64_t motor_refresh, motor_stop;
    uint8_t motor, vibration_mode;
} Slot;
#define EMPTY_SLOT { .user = -1, .handle = -1 }
static Slot slots[4] = {EMPTY_SLOT, EMPTY_SLOT, EMPTY_SLOT, EMPTY_SLOT};

/* The main thread owns user discovery, all opens/closes, and the UI.
 * A worker samples those same handles between frames. Serialize access
 * including the handoff to SI, never the render or the sleep. */
static struct {
    pthread_mutex_t lock;
    pthread_t thread;
    int attempted, active, stop, capture, touch_guard;
    uint32_t ui_buttons, ui_edges;
} poller = { .lock = PTHREAD_MUTEX_INITIALIZER };

/* Only touch a handle under the same lock as the input poller. DualSense
 * needs the compatible vibration mode already used in the Pokopia port. */
static void set_motor(Slot *s,uint8_t level,uint64_t now)
{
    if (s->handle<0) return;
    if (level) s->motor_stop=now+300000;
    if (level==s->motor && (!level || now<s->motor_refresh)) return;
    if (level && !s->vibration_mode) {
        scePadSetVibrationMode(s->handle,2);
        s->vibration_mode=1;
    }
    OrbisPadVibeParam v={level,level};
    scePadSetVibration(s->handle,&v);
    s->motor=level;
    s->motor_refresh=now+100000;
}

static void drive_motors(const uint8_t levels[4],uint64_t now)
{
    pthread_mutex_lock(&poller.lock);
    for (int i=0;i<4;i++) set_motor(&slots[i],levels[i],now);
    pthread_mutex_unlock(&poller.lock);
}

static void close_pad(int i)
{
    set_motor(&slots[i],0,0);
    scePadClose(slots[i].handle);
    slots[i] = (Slot)EMPTY_SLOT;
    if (!i) poller.ui_buttons = poller.ui_edges = poller.touch_guard = 0;
}

static int has_id(const int32_t users[4], int32_t id)
{
    for (int i = 0; i < 4; ++i)
        if (users[i] == id) return 1;
    return 0;
}

// A card belongs to the local profile that starts the title. A transient
// guest ID can be reused, so never give one a persistent card.
static int32_t save_owner = -1;
static int owner_changed;
static int32_t launch_user(void)
{
    int32_t user = -1, logged_in[4], registered[16];
    memset(logged_in, -1, sizeof logged_in);
    memset(registered, -1, sizeof registered);
    if (sceUserServiceGetLoginUserIdList(logged_in) < 0) return -1;
    if (sceUserServiceGetForegroundUser(&user) < 0) {
        // The initial user can be someone else on a shared console.
        if (sceUserServiceGetInitialUser(&user) < 0) return -1;
        for (int i=0;i<4;++i)
            if (logged_in[i]!=-1 && logged_in[i]!=user) return -1;
    }
    if (user < 0 || user == 0xff || !has_id(logged_in,user) ||
        sceUserServiceGetRegisteredUserIdList(registered) < 0) return -1;
    for (int i=0;i<16;++i)
        if (registered[i]==user) return user;
    return -1;
}

#ifdef MKDD_GUEST
static int online_user(int32_t owner,char *name)
{
    if (owner<0 || owner!=save_owner || owner==0xff) return 0;
    if (!name) return !owner_changed;
    // Revalidate on entry and again before a join. Never use another
    // foreground player's name with the memory card already in use.
    if (launch_user()!=owner) return 0;
    owner_changed=0;
    memset(name,0,64);
    if (sceUserServiceGetUserName(owner,name,63)<0) name[0]=0;
    return 1;
}
#endif

/* Keep logged-in players in the same port even if the foreground user
 * changes or another controller is unplugged. Retry failed opens. */
static void refresh_users(void)
{
    int32_t users[4] = {-1,-1,-1,-1}, first = -1;
    int list_ok = sceUserServiceGetLoginUserIdList(users) == 0;
    int foreground_ok=sceUserServiceGetForegroundUser(&first)>=0;
    if (!foreground_ok)
        sceUserServiceGetInitialUser(&first);
    if (list_ok && save_owner>=0)
        owner_changed=!has_id(users,save_owner) ||
                      (foreground_ok && first>=0 && first!=save_owner);
    for (int i = 0; i < 4; ++i) {
        if (list_ok && slots[i].handle >= 0 && !has_id(users, slots[i].user))
            close_pad(i);
    }
    for (int i = -1; i < 4; ++i) {
        int32_t id = i == -1 ? first : users[i];
        if (id == -1) continue;
        int free_slot = -1, assigned = 0;
        for (int j = 0; j < 4; ++j) {
            if (slots[j].user == id) assigned = 1;
            // Reserve P1 across sign-outs and controller reconnects.
            if (save_owner >= 0 && ((j == 0) != (id == save_owner))) continue;
            if (slots[j].handle < 0 && free_slot == -1) free_slot = j;
        }
        if (assigned || free_slot == -1) continue;
        int handle = scePadOpen(id, ORBIS_PAD_PORT_TYPE_STANDARD, 0, NULL);
        if (handle >= 0)
            slots[free_slot] = (Slot){.user = id, .handle = handle};
    }
}

static void sample_pads(AppPad pads[4], int owner)
{
    for (int i = 0; i < 4; ++i) {
        pads[i] = (AppPad){.lx = 128, .ly = 128, .rx = 128, .ry = 128};
        if (slots[i].handle < 0) continue;
        OrbisPadData d = {0};
        if (scePadReadState(slots[i].handle, &d) < 0) {
            if (owner) close_pad(i);
        } else if (d.connected) {
            pads[i] = (AppPad){d.buttons, d.leftStick.x, d.leftStick.y,
                d.rightStick.x, d.rightStick.y, d.analogButtons.l2, d.analogButtons.r2, 1};
        }
        if (!pads[i].connected) {
            set_motor(&slots[i],0,0);
            slots[i].vibration_mode=0;
        }
    }
}

static void read_pads(uint64_t now, AppPad pads[4])
{
    static uint64_t next_poll;
    pthread_mutex_lock(&poller.lock);
    if (now >= next_poll) {
        refresh_users();
        next_poll = now + 500000;
    }
    sample_pads(pads, 1);
    poller.ui_buttons = pads[0].buttons;
    /* The UI may see a touch before the next worker sample. Block guest
     * input immediately, including a second button held past release. */
    if (poller.ui_buttons & ORBIS_PAD_BUTTON_TOUCH_PAD) poller.touch_guard = 1;
    if (pads[0].connected) pads[0].buttons |= poller.ui_edges;
    poller.ui_edges = 0;
    pthread_mutex_unlock(&poller.lock);
}

#ifdef MKDD_GUEST
/* Preserve brief press/release pairs for one NTSC input interval. Sticks
 * and triggers always use the latest sample. Never extend a direction
 * across an opposite press, or a button across a capture/disconnect. */
static void latch_taps(Slot *s, AppPad *pad, uint64_t now)
{
    uint32_t held = pad->buttons;
    uint32_t new_taps = (held & ~s->previous) & 0xffff;
    s->previous = held;
    s->taps |= new_taps;
    for (uint32_t bits = s->taps; bits; bits &= bits - 1) {
        unsigned i = __builtin_ctz(bits);
        uint32_t bit = 1u << i;
        if (new_taps & bit) s->until[i] = now + 16684;
        if (now >= s->until[i] || ((bit & 0xf0) && (held & (1u << (i ^ 2)))))
            s->taps &= ~bit;
    }
    pad->buttons |= s->taps;
}

static void publish_pads(AppPad pads[4], uint64_t now)
{
    uint32_t buttons = pads[0].buttons;
    // The online shortcut opens a panel before it owns the pad. Preserve
    // even a tap that starts and ends between two display updates.
    uint32_t shortcut = net_at_menu() ? ORBIS_PAD_BUTTON_TRIANGLE : 0;
    if (!pads[0].connected) poller.ui_edges = 0;
    else poller.ui_edges |= (poller.capture ? buttons : buttons & shortcut) & ~poller.ui_buttons;
    poller.ui_buttons = buttons;
    pads[0].buttons &= ~shortcut;
    if (poller.capture || (buttons & ORBIS_PAD_BUTTON_TOUCH_PAD)) poller.touch_guard = 1;
    if (!buttons) poller.touch_guard = 0;
    for (int i = 0; i < 4; ++i) {
        if (slots[i].motor && now>=slots[i].motor_stop) set_motor(&slots[i],0,now);
        if (!pads[i].connected || (poller.capture&(1<<i)) || (!i && poller.touch_guard)) {
            slots[i].taps = slots[i].previous = 0;
            pads[i] = (AppPad){0, 128, 128, 128, 128, 0, 0, pads[i].connected};
        } else {
            latch_taps(&slots[i], &pads[i], now);
        }
    }
    guest_set_pads(pads);
}

static void *poll_pads(void *unused)
{
    (void)unused;
    for (;;) {
        pthread_mutex_lock(&poller.lock);
        if (poller.stop) {
            pthread_mutex_unlock(&poller.lock);
            return NULL;
        }
        AppPad pads[4];
        sample_pads(pads, 0);
        publish_pads(pads, time_us());
        pthread_mutex_unlock(&poller.lock);
        sceKernelUsleep(4000);
    }
}

int ps5_capture_pad(int captured)
{
    /* The first call is after guest_boot(). If thread creation fails the
     * original frame-sampled path remains the sole writer for this run. */
    pthread_mutex_lock(&poller.lock);
    poller.capture = captured;
    if (!captured) poller.ui_edges &= net_at_menu() ? ORBIS_PAD_BUTTON_TRIANGLE : 0;
    pthread_mutex_unlock(&poller.lock);
    if (!poller.attempted) {
        poller.attempted = 1;
        int rc = pthread_create(&poller.thread, NULL, poll_pads, NULL);
        poller.active = rc == 0;
        record("pad poller", rc);
    }
    return poller.active;
}
#endif

static void stop_pad_poller(void)
{
    if (!poller.active) return;
    pthread_mutex_lock(&poller.lock);
    poller.stop = 1;
    pthread_mutex_unlock(&poller.lock);
    pthread_join(poller.thread, NULL);
    poller.active = 0;
}

static struct ps5_video_out_buffer frames[2];

static void register_scanout(int video)
{
    enum { align = 2 << 20, size = FRAME_SLOT * 2, wc_garlic = 3 };
    int64_t physical = 0;
    int rc = sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(),
                                           size, align, wc_garlic, &physical);
    if (rc < 0) stop("scanout allocation", rc);
    void *base = NULL;
    rc = sceKernelMapDirectMemory(&base, size, PS5_KERNEL_PROT_CPU_READ | PS5_KERNEL_PROT_CPU_WRITE |
                                 PS5_KERNEL_PROT_GPU_READ | PS5_KERNEL_PROT_GPU_WRITE, 0, physical, align);
    if (rc < 0) stop("scanout mapping", rc);
    memset(base, 0, size);
    for (size_t off = 0; off < size; off += 64)
        _mm_clflush((uint8_t *)base + off);
    _mm_mfence();
    frames[0].data = base;
    frames[1].data = (uint8_t *)base + FRAME_SLOT;
    uint64_t attrs[PS5_VIDEO_OUT_ATTRIBUTE_BYTES / 8] = {0};
    sceVideoOutSetBufferAttribute2(attrs, PS5_VIDEO_OUT_PIXEL_FORMAT_B8G8R8A8_SDR,
                                  PS5_VIDEO_OUT_TILING_64KB_R_X, FRAME_W, FRAME_H, 0, 0, 0);
    rc = sceVideoOutRegisterBuffers2(video, 0, 0, frames, 2, attrs, 0, NULL);
    if (rc < 0) stop("buffer registration", rc);
}

/* PS5_Mesa wsi_common_videoout.c documents displays which accept high
 * frame rate but continue scanning at 59.94 Hz. Check five intervals after
 * finding the vblank phase. A slow first or last wait won't skew the vote. */
static int high_rate_active(int video)
{
    if (sceVideoOutWaitVblank(video) != 0) return 0;
    uint64_t previous = time_us();
    int fast = 0;
    for (int i = 0; i < 5; ++i) {
        if (sceVideoOutWaitVblank(video) != 0) return 0;
        uint64_t now = time_us(), delta = now - previous;
        if (delta >= 4000 && delta <= 12500) ++fast;
        previous = now;
    }
    record("120 Hz intervals out of five", fast);
    return fast >= 3;
}

static unsigned configure_refresh(int video)
{
    const unsigned hfr = PS5_VIDEO_OUT_MODE_HIGH_FRAME_RATE;
    int rc = sceVideoOutIsOutputSupported(video, hfr, NULL, NULL, NULL);
    record("120 Hz support", rc);
    if (rc <= 0) return 60;
    rc = sceVideoOutConfigureOutput(video, hfr, NULL, NULL, NULL);
    record("configure 120 Hz", rc);
    if (rc != 0) return 60;
    if (high_rate_active(video)) return 120;
    record("restore 60 Hz",
           sceVideoOutConfigureOutput(video, PS5_VIDEO_OUT_MODE_RESTORE, NULL, NULL, NULL));
    return 60;
}

/* A late frame has already spent a whole NTSC tick on the CPU. Start
 * drawing the next frame into the independent linear staging buffer.
 * Fence the outstanding flip before touching either scanout buffer. */
static int can_overlap(int cap,uint64_t elapsed)
{
    return cap==60 && elapsed>=16683;
}

static int finish_flip(int video)
{
    int rc;
    while ((rc=sceVideoOutIsFlipPending(video))>0) {
        rc=sceVideoOutWaitVblank(video);
        if (rc<0) break;
    }
    return rc;
}

int main(void)
{
    mkdir(DATA_DIR, 0755);
    record("start", 0);
    record("user service", sceUserServiceInitialize(NULL));
    record("pad service", scePadInit());
    for (int try_user=0;try_user<10 && save_owner<0;++try_user) {
        save_owner=launch_user();
        if (save_owner<0) sceKernelUsleep(50000);
    }
    uint32_t *pixels = calloc(FRAME_W * FRAME_H, sizeof(*pixels));
    if (!pixels) stop("staging allocation", -1);
    unsigned hz=0;
    int video=-1,rc=0;
#ifdef MKDD_OPENGL
    Ui saved;
    ui_init(&saved,DATA_DIR "/port-settings.ini");
    int test_height=0;
    FILE *test=fopen(DATA_DIR "/resolution-test.once","rb");
    if (test) {
        int n=0;
        if (fscanf(test,"%d",&n)==1 && (n==1440 || n==2160)) test_height=n;
        fclose(test);
        if (remove(DATA_DIR "/resolution-test.once")) test_height=0;
    }
    if (remove(DATA_DIR "/software.once")!=0) {
        /* The native driver's optional disk cache does synchronous file
         * I/O on first draw. Prime GX programs in memory during boot. */
        /* The output size is fixed before the player can be asked. The next
         * start matches the output to the resolution they picked. */
        hz=gl_display_init(test_height ? test_height : saved.choose_resolution ? RECOMMENDED_HEIGHT :
                           saved.render_height,saved.target_fps,record);
    }
#endif
    if (!hz) {
        video=sceVideoOutOpen(PS5_VIDEO_OUT_USER_SYSTEM,0,0,NULL);
        if (video<0) stop("video open",video);
        hz=configure_refresh(video);
        rc=sceVideoOutSetFlipRate(video,0);
        if (rc<0) stop("flip rate",rc);
        register_scanout(video);
    }
    record("display Hz",(int)hz);
    app_init(GAME_DIR, DATA_DIR, hz);
    app_save_user(save_owner);
#ifdef MKDD_GUEST
    online_user_reader(online_user);
#endif
#ifdef MKDD_OPENGL
    if (test_height) app_test_height(test_height);
#endif
    record("initialized", 0);
#ifdef MKDD_GUEST
    FrameTiming timing={0};
    FILE *marker=fopen(DATA_DIR "/timing-test.once","rb");
    if (marker) {
        int mode=fgetc(marker);
        timing.detail=mode=='2' ? 2 : mode=='1';
        fclose(marker);
    }
    int measure=remove(DATA_DIR "/timing-test.once")==0;
    if (measure && timing.detail) guest_measure_frames(time_us);
    if (measure) record("local frame timing armed", 0);
#endif

    int outstanding=0, splash_visible=1;
    for (int64_t frame = 1; ; ++frame) {
        uint64_t now = time_us();
        AppPad pads[4];
        read_pads(now, pads);
#ifdef MKDD_GUEST
        if (measure && timing.detail==2 && !timing.pad_active)
            timing.pad_active=pad_activity(pads);
        uint64_t input=measure ? time_us() : 0;
#endif
        app_frame(pixels, FRAME_W, now, pads);
        uint8_t motors[4];
        app_rumble(now,motors);
        drive_motors(motors,time_us());
#ifdef MKDD_GUEST
        uint64_t drawn=measure ? time_us() : 0;
#endif
        uint64_t submitted;
        int cap=app_target_fps();
#ifdef MKDD_OPENGL
        if (gl_display_active()) {
            submitted=time_us();
            rc=gl_display_swap(pixels);
            if (rc<0) break;
            if (cap>0 && cap<(int)hz) {
                uint64_t elapsed=time_us()-now, target=1000000u/(unsigned)cap;
                if (elapsed+500<target) sceKernelUsleep((uint32_t)(target-elapsed-500));
            }
        } else
#endif
        {
            if (outstanding && (rc=finish_flip(video))<0) break;
            int index = (int)((frame - 1) & 1);
            scanout_copy(frames[index].data, pixels);
            rc = sceVideoOutSubmitFlip(video, index, PS5_VIDEO_OUT_FLIP_VSYNC, frame);
            if (rc < 0) break;
            submitted=time_us();
            /* Limit presentation only. Guest retraces have their own time base.
             * Never reuse a scanout buffer before its replacement has flipped. */
            /* Count the rendering time towards the limit. Wait for the target
             * vblank with half a refresh period of scheduling tolerance. */
            uint64_t minimum = cap > 0 && cap < (int)hz ? 1000000u / (unsigned)cap - 500000u / hz : 0;
            outstanding=can_overlap(cap,submitted-now);
            if (!outstanding) {
                do {
                    rc = sceVideoOutWaitVblank(video);
                    if (rc < 0) break;
                } while (time_us() - now < minimum);
                if (rc<0 || (rc=finish_flip(video))<0) break;
            }
        }
        /* A successful swap during loading can still be an empty frame.
         * Hand off once, as soon as the game, setup or error is visible. */
        if (splash_visible && app_launch_ready()) {
            record("first content frame, hide splash",sceSystemServiceHideSplashScreen());
            splash_visible=0;
        }
#ifdef MKDD_GUEST
        if (measure && !timing_sample(&timing,pixels,now,input,drawn,submitted,time_us())) {
            measure=0;
            guest_measure_frames(NULL);
        }
#endif
    }

    record("video error", rc);
    stop_pad_poller();
    app_shutdown();
    for (int i = 0; i < 4; ++i)
        if (slots[i].handle >= 0) close_pad(i);
#ifdef MKDD_OPENGL
    if (gl_display_active()) gl_display_shutdown();
#endif
    if (video>=0 && hz == 120)
        sceVideoOutConfigureOutput(video, PS5_VIDEO_OUT_MODE_RESTORE, NULL, NULL, NULL);
    free(pixels);
    stop("stopped", rc);
}
