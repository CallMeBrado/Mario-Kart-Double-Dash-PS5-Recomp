// SPDX-License-Identifier: GPL-3.0-or-later
#include "guest.h"
#include "mods.h"
#include "netplay.h"
#include "hd.h"
#include "pads.h"
#include "tuning_runtime.h"
#include "player_icons.h"
#include "menu_layout.h"
#include "prompts.h"
#include "runtime.h"
#include "raster.h"
#include "save_card.h"
#ifdef MKDD_OPENGL
#include "gl_display.h"
#include "gl_render.h"
#include "gl_hd.h"
#include "gl_particles.h"
#include <cstdlib>
#include <glad/gl.h>
#include "interpolate.h"
#include <cstdio>
#endif
#include "sound.h"
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <pthread.h>
#include <unordered_map>

uint32_t boot_load(const char *);
extern std::atomic<uint32_t> g_vi_retrace_count;
static std::atomic<unsigned> frames,interpolated;
static GuestWork last_work;
static uint64_t (*trace_clock)();
void guest_measure_frames(uint64_t (*clock_us)()) { trace_clock=clock_us; }
GuestWork guest_work() { return last_work; }
static bool wide_camera;
static std::atomic<bool> wide_menus{true};
static bool gpu;
static int render_height;

// GM4E01 KartCam calls J3DUClipper::calcViewFrustum to decide which
// karts and scenery to submit. Expand its horizontal planes by the same
// ratio as the rasterizer. Restore the aspect before the camera uses it
// again so the world projection and the vertical FOV stay unchanged.
extern "C" void __real_fn_8000A260(CPU *cpu);
extern "C" void __wrap_fn_8000A260(CPU *cpu) {
    const uint32_t aspect=cpu->r[3]+0x50;
    const uint32_t saved=LD32(aspect);
    const uint32_t angle=LD32(aspect-4);
    if (wide_camera) STF32(aspect,LDF32(aspect)*(4.0/3.0));
    STF32(aspect-4,tuning::fov(LDF32(aspect-4)));
    __real_fn_8000A260(cpu);
    ST32(aspect-4,angle);
    ST32(aspect,saved);
}

extern "C" void __real_fn_801A77E8(CPU *);
extern "C" void __wrap_fn_801A77E8(CPU *cpu) {
    if (cpu->lr==0x802b338c || cpu->lr==0x8026720c)
        cpu->f[1].d=tuning::fov(cpu->f[1].d);
    __real_fn_801A77E8(cpu);
}

extern "C" void __real_fn_800A9D6C(CPU *);
extern "C" void __wrap_fn_800A9D6C(CPU *c) {
    const unsigned distance=tuning::camera.load(std::memory_order_relaxed)>>8;
    // Move the eye relative to its target only while producing the
    // KartCam view matrix. Restore the simulated camera for the next tick.
    if (distance==100 || !tuning::driving.load(std::memory_order_relaxed) ||
        c->lr<0x802b6000 || c->lr>0x802b8600 || c->r[3]!=c->r[31]+128)
        return __real_fn_800A9D6C(c);
    const unsigned eye=c->r[4],target=c->r[6];
    unsigned old[3];
    for (int i=0;i<3;i++) {
        old[i]=LD32(eye+4*i);
        double ref=LDF32(target+4*i);
        STF32(eye+4*i,ref+(LDF32(eye+4*i)-ref)*distance/100.0);
    }
    __real_fn_800A9D6C(c);
    for (int i=0;i<3;i++) ST32(eye+4*i,old[i]);
}

namespace gx {
uint32_t present_count() { return frames.load(); }
}
// Keep projected positions with the batch through coalescing, repeats and
// midpoint replay. Only the game thread may read the live camera.
struct TagFrame {
    unsigned seed;
    NetTag points[8];
};
static std::mutex tag_mutex;
static TagFrame current_tags,display_tags;
void net_tags(unsigned seed,const NetTag *tags) {
    std::lock_guard guard(tag_mutex);
    current_tags.seed=seed;
    for (int i=0;i<8;i++) current_tags.points[i]=tags[i];
}
static TagFrame read_tags() {
    if (!net_ports()) return {};
    std::lock_guard guard(tag_mutex);
    return current_tags;
}
const NetTag *net_display_tags(unsigned seed) {
    return seed && display_tags.seed==seed ? display_tags.points : nullptr;
}

// Compute the label and its depth probe before the matching GX submission.
// Repeated images retain both the previous positions and visibility.
static TagFrame for_display(TagFrame next,bool midpoint) {
    if (midpoint && next.seed && next.seed==display_tags.seed) {
        for (int i=0;i<8;i++) {
            const auto &a=display_tags.points[i];
            auto &b=next.points[i];
            float dx=b.x-a.x,dy=b.y-a.y;
            // Never sweep an old label across a camera cut or respawn.
            if (a.depth>0 && b.depth>0 && dx*dx+dy*dy<200*200) {
                b.x=(a.x+b.x)*.5f;
                b.y=(a.y+b.y)*.5f;
                b.depth=(a.depth+b.depth)*.5f;
                auto blend=[](NetProbe old,NetProbe &now) {
                    if (old.limit<=0 || now.limit<=0) return;
                    now.x=(old.x+now.x)*.5f;
                    now.y=(old.y+now.y)*.5f;
                    now.limit=(old.limit+now.limit)*.5f;
                    now.radius=(old.radius+now.radius)*.5f;
                };
                blend(a.body,b.body);
                blend(a.head,b.head);
            }
        }
    }
    return next;
}

// The GX queue has a one-frame bound. Drain it independently of the
// software renderer, retaining only the most recent set of geometry and
// coalescing texture creation/deletion by id. A slow frame must never
// hold up the guest's DVD, audio or 59.94 Hz retraces.
static struct {
    std::mutex mutex;
    std::condition_variable ready,consumed;
    std::shared_ptr<gx::Batch> pending;
    bool pending_menu=false,draw_menu=false,shown_menu=false;
    TagFrame pending_tags,draw_tags;
#ifdef MKDD_OPENGL
    std::atomic<bool> smooth{false};
    // Only the display thread holds an endpoint. The receiver reads the
    // last batch's immutable geometry while assembling the next midpoint.
    std::shared_ptr<gx::Batch> endpoint;
    interp::Midpoint pending_mid,draw_mid;
    std::chrono::steady_clock::time_point received;
    bool has_mid=false;
#endif
    // Rotate private scratch, pending and rendered lists with their batches.
    // The receiver never touches a list still in use by the render workers.
    std::shared_ptr<raster::Prepared> pending_plan,render_plan;
    std::unordered_map<uint32_t,std::shared_ptr<gx::TexData>> changes;
    std::atomic<bool> stopping{false};
    pthread_t thread;
    bool started;
} feed;

static bool prepare_art(gx::Batch &batch) {
    static menus::Layout menus;
    const bool expanded=menus.apply(batch,wide_camera && wide_menus.load(std::memory_order_relaxed));
    player_icons::apply(batch,render_height);
#ifdef MKDD_OPENGL
    static const bool filters=std::getenv("GCN_DRAWLOG") || std::getenv("GCN_DRAW_SKIP") ||
                              std::getenv("GCN_PIXEL");
    if (gpu && !filters) gl_render::prepare_particles(batch);
#endif
    return expanded;
}

static void *receive(void *) {
    std::shared_ptr<raster::Prepared> scratch;
#ifdef MKDD_OPENGL
    std::shared_ptr<gx::Batch> previous;
    std::chrono::steady_clock::time_point last;
    interp::Midpoint mid;
#endif
    while (!feed.stopping.load()) {
        std::shared_ptr<gx::Batch> b=gx::take_batch(5);
        if (!b) continue;
        const auto labels=read_tags();
        bool menu=prepare_art(*b);
        if (!gpu) raster::prepare(*b,scratch);
#ifdef MKDD_OPENGL
        const auto arrival=std::chrono::steady_clock::now();
        const bool eligible=feed.smooth.load() && gl_render::replayable(*b);
        const bool blended=eligible && previous && arrival-last<std::chrono::milliseconds(30) &&
                           interp::prepare(*previous,*b,mid);
        previous=eligible ? b : nullptr;
        last=arrival;
#endif
        std::unique_lock lock(feed.mutex);
        // On the GPU a small difference in arrival times can put two
        // frames on the same side of a vblank. Give the display thread
        // a chance to take the previous frame before coalescing it.
        if (gpu && feed.pending)
            feed.consumed.wait_for(lock,std::chrono::milliseconds(6),[]{
                return !feed.pending || feed.stopping.load();
            });
        if (feed.pending) {
            for (auto &t:feed.pending->new_textures) feed.changes[t->id]=t;
            for (auto id:feed.pending->dead_textures) feed.changes[id].reset();
        }
#ifdef MKDD_OPENGL
        // Never blend out of a dropped batch. The next original frame
        // still includes all coalesced texture changes.
        feed.has_mid=blended && !feed.pending;
        if (feed.has_mid) {
            feed.received=arrival;
            std::swap(mid,feed.pending_mid);
        }
#endif
        feed.pending=std::move(b);
        feed.pending_menu=menu;
        feed.pending_tags=labels;
        feed.pending_plan.swap(scratch);
        feed.ready.notify_one();
    }
    return nullptr;
}

static std::shared_ptr<gx::Batch> latest(bool &midpoint) {
    if (!feed.started) {
        auto b=gx::take_batch(0);
        if (b) {
            feed.draw_tags=read_tags();
            feed.draw_menu=prepare_art(*b);
        }
        return b;
    }
    std::unique_lock lock(feed.mutex);
    // The display and guest have independent clocks. If this tick starts
    // just before GX publishes a frame, wait briefly for it. The GPU
    // leaves room for a half-tick wait, the CPU needs more time to draw.
    int budget=app_target_fps()==60 ? (gpu ? 8200 : 4100) : 0;
#ifdef MKDD_OPENGL
    // Large split-screen batches can finish matching a little later.
    // Give them another 2.5 ms before repeating the last image. A ready
    // batch never waits, and the late-midpoint cutoff is unchanged.
    if (feed.smooth.load())
        budget=last_work.wide && last_work.commands>3000 ? 5500 : 3000;
#endif
    if (!feed.pending && frames.load() && budget)
        feed.ready.wait_for(lock,std::chrono::microseconds(budget),[]{
            return feed.pending!=nullptr;
        });
    if (feed.pending) {
        // TexData IDs are monotonic. Earlier creations remain valid through
        // this draw, then the renderer releases all dead IDs in submit().
        // A binding change can replace an existing prompt without retiring
        // its ID. Never upload an older, coalesced version over the new one.
        if (!feed.changes.empty())
            for (const auto &t:feed.pending->new_textures) feed.changes.erase(t->id);
        for (auto &[id,t]:feed.changes) {
            if (t) feed.pending->new_textures.push_back(std::move(t));
            else feed.pending->dead_textures.push_back(id);
        }
        feed.changes.clear();
        feed.draw_tags=feed.pending_tags;
        feed.draw_menu=feed.pending_menu;
        feed.render_plan.swap(feed.pending_plan);
#ifdef MKDD_OPENGL
        // After a late swap, prioritize the real view before the next
        // arrives. Replaying a stale pair adds input latency and can
        // eventually force the receiver to drop a real GX batch.
        midpoint=feed.has_mid && feed.smooth.load() &&
                 std::chrono::steady_clock::now()-feed.received<std::chrono::milliseconds(14);
        if (midpoint) std::swap(feed.draw_mid,feed.pending_mid);
#endif
    }
    auto batch=std::move(feed.pending);
    if (gpu && batch) feed.consumed.notify_one();
    return batch;
}

int guest_boot(const char *image, const char *data_dir, int height, int widescreen, int32_t user) {
    g_save_dir = data_dir;
    g_memcard_path = save_card::select_profile(data_dir,user);
    if (!g_memcard_path) return GUEST_SAVE_FAILED;
    for (auto &flag : g_log_enabled) flag = false;
    mem_init();
    wide_camera=widescreen;
    render_height=height;
#ifdef MKDD_OPENGL
    if (gl_display_active()) {
        char path[512];
        snprintf(path,sizeof path,"%s/gl-shaders.bin",data_dir);
        gpu=gl_render::configure(height,widescreen,path);
        snprintf(path,sizeof path,"%s/platform.log",data_dir);
        if (auto *f=fopen(path,"a")) {
            fprintf(f,"GX renderer %s height=%d wide=%d\n",gpu ? "OpenGL" : "software",height,widescreen);
            fclose(f);
        }
    }
#endif
    if (!gpu) raster::configure(height,widescreen);
    timing_init();
    clock_set_scale(1.0);
    uint32_t entry = boot_load(image);
    if (entry != 0x80003154 || !recomp_is_function(entry) || !save_card::ready()) {
#ifdef MKDD_OPENGL
        if (gpu) gl_render::shutdown();
#endif
        if (!gpu) raster::shutdown();
        return entry==0x80003154 && !save_card::ready() ? GUEST_SAVE_FAILED : -1;
    }
    mods_sync(mem_ptr(mem_r32(0x80000038)));
    prompts::patch_messages(mem_ptr(prompts::message_base));
    bool native_bc7=false;
#ifdef MKDD_OPENGL
    if (gpu && glCompressedTexImage2D) {
        GLint major=0,minor=0;
        glGetIntegerv(GL_MAJOR_VERSION,&major);
        glGetIntegerv(GL_MINOR_VERSION,&minor);
        native_bc7=major>4 || (major==4 && minor>=2);
    }
#endif
    hd::start(native_bc7,gpu);
#ifdef MKDD_OPENGL
    if (gpu) gl_hd::start();
#endif
    feed.started=pthread_create(&feed.thread,nullptr,receive,nullptr)==0;
    bool sound = audio_open();
    threads_start_boot(entry);
    return sound ? 1 : 0;
}

unsigned guest_retraces() { return g_vi_retrace_count.load(); }
unsigned guest_submitted() { return gx::g_frames_submitted.load(); }
unsigned guest_presented() { return frames.load(); }
unsigned guest_interpolated() { return interpolated.load(); }
unsigned guest_peak() { return audio_peak(); }

static std::atomic<unsigned> controls{(100u<<8)|15};
#ifdef MKDD_OPENGL
static bool interpolation_enabled=true;
#endif
int guest_options(int volume,int dead_zone,int sensitivity,int interpolate,int anisotropy) {
    audio_set_volume(volume);
    controls.store((unsigned(sensitivity)<<8)|unsigned(dead_zone),std::memory_order_relaxed);
#ifdef MKDD_OPENGL
    interpolation_enabled=interpolate!=0;
    if (gpu) {
        gl_render::set_anisotropy(anisotropy);
        return gl_render::anisotropy_limit();
    }
#else
    (void)interpolate;
    (void)anisotropy;
#endif
    return 0;
}

void guest_tuning(const Tuning *t) {
    wide_menus.store(t->wide_menus!=0,std::memory_order_relaxed);
    for (int i=0;i<4;i++)
        tuning::bindings[i].store(control_word(&t->pad[i]),std::memory_order_relaxed);
    tuning::glyphs.store(t->glyphs,std::memory_order_relaxed);
    tuning::sound.store(t->music|(t->engine<<8)|(t->effects<<16),std::memory_order_relaxed);
    tuning::camera.store(t->fov|(t->distance<<8),std::memory_order_relaxed);
    tuning::hud.store(t->hud_scale|(t->hud_x<<8)|(t->hud_y<<16),std::memory_order_relaxed);
}

int guest_pause_guide(void) {
    return tuning::in_pause_menu() ?
           1+(int)tuning::guide_player.load(std::memory_order_relaxed) : 0;
}

unsigned guest_motor_mask(void) {
    unsigned mask=tuning::read_motors();
    return tuning::driving.load(std::memory_order_relaxed) && !guest_pause_guide() ? mask : 0;
}

void guest_set_pads(const AppPad pads[4]) {
    const unsigned ports=net_ports();
    const unsigned tuning=controls.load(std::memory_order_relaxed);
    // The player-count screen reserves Triangle for Online Play. Keep
    // navigation available even when a driving action uses that button.
    PadState states[4];
    const bool paused=::tuning::in_pause_menu();
    const bool racing=::tuning::driving.load(std::memory_order_relaxed);
    for (unsigned i = 0; i < 4; ++i) {
        const uint64_t mapping=::tuning::current_bindings(i,racing,paused);
        auto &p=states[i];
        p=game_pad(pads[i],tuning&255,tuning>>8,mapping);
        if (ports) {
            if (i) p=PadState{};
            p.connected=i<ports;
            p.buttons&=~PAD_START;
        }
    }
    // Keep forwarding the pausing player's standard menu controls to P1.
    if (!ports && (racing || paused)) {
        const auto owner=shared_pause(states,::tuning::local_players.load(std::memory_order_relaxed),
            ::tuning::guide_player.load(std::memory_order_relaxed),
            paused);
        ::tuning::guide_player.store(owner,std::memory_order_relaxed);
    }
    for (unsigned i=0;i<4;i++) pad_set_state(i,states[i]);
}

FrameLayout guest_update(const AppPad pads[4], uint32_t *pixels, int stride, int aa, int sharpness) {
    if (pads) guest_set_pads(pads);
    const auto now=trace_clock;
    const auto start=now ? now() : 0;
    bool midpoint=false;
#ifdef MKDD_OPENGL
    feed.smooth.store(gpu && interpolation_enabled && gl_display_refresh()>=120 && app_target_fps()==120);
    // Finish a pair even if the player just changed the cap. At most
    // one extra refresh is buffered and no guest update is generated.
    const bool endpoint=bool(feed.endpoint);
    auto batch=endpoint ? std::move(feed.endpoint) : latest(midpoint);
#else
    auto batch=latest(midpoint);
#endif
    const auto ready=now ? now() : 0;
    last_work.hd_bytes=0;
    bool submitted=false;
    TagFrame labels=for_display(feed.draw_tags,midpoint);
    NetTag *points=labels.seed ? labels.points : nullptr;
#ifdef MKDD_OPENGL
    if (gpu) {
        // Drip new blocks on each display refresh. The endpoint samples
        // exactly the same completed images as its midpoint.
        last_work.hd_bytes=unsigned(gl_hd::pump(endpoint ? nullptr : batch.get(),
                                                last_work.wide || midpoint));
        if (now) {
            auto stats=gl_hd::stats();
            last_work.hd_warm=stats.preloaded;
            last_work.hd_reuse=stats.reused;
            last_work.hd_binds=stats.binds;
            last_work.hd_failed=stats.failed;
            last_work.hd_us=unsigned(now()-ready);
        }
        submitted=batch && gl_render::submit(*batch,midpoint ? feed.draw_mid.packed.data() : nullptr,endpoint,points);
        if (now) {
            auto stats=batch ? gl_render::stats() : gl_render::FrameStats{};
            last_work.gl_draws=stats.draws;
            last_work.gl_culled=stats.culled;
            last_work.gl_pairs=stats.pairs;
            last_work.gl_shadows=stats.shadows;
        }
        if (midpoint) feed.endpoint=batch;
        last_work.matched=midpoint ? feed.draw_mid.matched : 0;
        last_work.moved=midpoint ? feed.draw_mid.moved : 0;
        last_work.eligible=midpoint ? feed.draw_mid.total : 0;
    }
    else
#endif
    if (batch) {
        last_work.hd_bytes=unsigned(hd::apply(*batch,last_work.wide));
        submitted=raster::submit(*batch,true,feed.render_plan.get(),points);
    }
    if (submitted) {
        feed.shown_menu=feed.draw_menu;
        display_tags=labels;
        if (midpoint) ++interpolated;
        else ++frames;
        last_work.commands=unsigned(batch->cmds.size());
        last_work.triangles=unsigned(batch->indices.size()/3);
    } else last_work.commands=last_work.triangles=0;
    const auto drawn=now ? now() : 0;
#ifdef MKDD_OPENGL
    if (gpu) {
        if (frames.load()) gl_display_game(gl_render::texture(),wide_camera,aa,sharpness);
        last_work.wide=gl_render::wide_visible();
        last_work.results=gl_render::results_visible();
        last_work.compact=0;
    } else
#endif
    {
        last_work.wide=frames.load() && raster::present(pixels,stride,{aa,sharpness});
        last_work.compact=raster::compact_visible();
        last_work.results=raster::results_visible();
    }
    if (now) {
        last_work.queue_us=unsigned(ready-start);
        last_work.render_us=unsigned(drawn-ready);
        last_work.present_us=unsigned(now()-drawn);
    }
    if (!last_work.wide) return feed.shown_menu ? FRAME_WIDE : FRAME_STANDARD;
    return last_work.results ? FRAME_WIDE_RESULTS : FRAME_WIDE;
}
void guest_shutdown() {
    feed.stopping.store(true);
    feed.consumed.notify_one();
    if (feed.started) pthread_join(feed.thread,nullptr);
    feed.pending.reset();
#ifdef MKDD_OPENGL
    feed.endpoint.reset();
    if (gpu) {
        gl_hd::stop();
        gl_render::shutdown();
    }
#endif
    if (!gpu) raster::shutdown();
    audio_close();
    threads_request_quit();
    hd::stop();
}
