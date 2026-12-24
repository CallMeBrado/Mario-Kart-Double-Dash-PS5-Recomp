// SPDX-License-Identifier: GPL-3.0-or-later
#include "guest.h"
#include "pads.h"
#include "runtime.h"
#include "raster.h"
#ifdef MKDD_OPENGL
#include "gl_display.h"
#include "gl_render.h"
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
static std::atomic<unsigned> frames;
static GuestWork last_work;
static uint64_t (*trace_clock)();
void guest_measure_frames(uint64_t (*clock_us)()) { trace_clock=clock_us; }
GuestWork guest_work() { return last_work; }
static bool wide_camera;
static bool gpu;

// GM4E01 KartCam calls J3DUClipper::calcViewFrustum to decide which
// karts and scenery to submit. Expand its horizontal planes by the same
// ratio as the rasterizer. Restore the aspect before the camera uses it
// again so the world projection and the vertical FOV stay unchanged.
extern "C" void __real_fn_8000A260(CPU *cpu);
extern "C" void __wrap_fn_8000A260(CPU *cpu) {
    if (!wide_camera) return __real_fn_8000A260(cpu);
    const uint32_t aspect=cpu->r[3]+0x50;
    const uint32_t saved=LD32(aspect);
    STF32(aspect,LDF32(aspect)*(4.0/3.0));
    __real_fn_8000A260(cpu);
    ST32(aspect,saved);
}

namespace gx {
uint32_t present_count() { return frames.load(); }
}
// The GX queue has a one-frame bound. Drain it independently of the
// software renderer, retaining only the most recent set of geometry and
// coalescing texture creation/deletion by id. A slow frame must never
// hold up the guest's DVD, audio or 59.94 Hz retraces.
static struct {
    std::mutex mutex;
    std::condition_variable ready,consumed;
    std::unique_ptr<gx::Batch> pending;
    // Rotate private scratch, pending and rendered lists with their batches.
    // The receiver never touches a list still in use by the render workers.
    std::shared_ptr<raster::Prepared> pending_plan,render_plan;
    std::unordered_map<uint32_t,std::shared_ptr<gx::TexData>> changes;
    std::atomic<bool> stopping{false};
    pthread_t thread;
    bool started;
} feed;

static void *receive(void *) {
    std::shared_ptr<raster::Prepared> scratch;
    while (!feed.stopping.load()) {
        auto b=gx::take_batch(5);
        if (!b) continue;
        if (!gpu) raster::prepare(*b,scratch);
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
        feed.pending=std::move(b);
        feed.pending_plan.swap(scratch);
        feed.ready.notify_one();
    }
    return nullptr;
}

static std::unique_ptr<gx::Batch> latest() {
    if (!feed.started) return gx::take_batch(0);
    std::unique_lock lock(feed.mutex);
    // The display and guest have independent clocks. If this tick starts
    // just before GX publishes a frame, wait briefly for it. The GPU
    // leaves room for a half-tick wait, the CPU needs more time to draw.
    if (!feed.pending && frames.load() && app_target_fps()==60)
        feed.ready.wait_for(lock,std::chrono::microseconds(gpu ? 8200 : 4100),[]{
            return feed.pending!=nullptr;
        });
    if (feed.pending) {
        // TexData IDs are monotonic. Earlier creations remain valid through
        // this draw, then the renderer releases all dead IDs in submit().
        for (auto &[id,t]:feed.changes) {
            if (t) feed.pending->new_textures.push_back(std::move(t));
            else feed.pending->dead_textures.push_back(id);
        }
        feed.changes.clear();
        feed.render_plan.swap(feed.pending_plan);
    }
    auto batch=std::move(feed.pending);
    if (gpu && batch) feed.consumed.notify_one();
    return batch;
}

int guest_boot(const char *image, const char *data_dir, int height, int widescreen) {
    g_save_dir = data_dir;
    for (auto &flag : g_log_enabled) flag = false;
    mem_init();
    wide_camera=widescreen;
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
    if (entry != 0x80003154 || !recomp_is_function(entry)) {
#ifdef MKDD_OPENGL
        if (gpu) gl_render::shutdown();
#endif
        if (!gpu) raster::shutdown();
        return -1;
    }
    feed.started=pthread_create(&feed.thread,nullptr,receive,nullptr)==0;
    bool sound = audio_open();
    threads_start_boot(entry);
    return sound ? 1 : 0;
}

unsigned guest_retraces() { return g_vi_retrace_count.load(); }
unsigned guest_submitted() { return gx::g_frames_submitted.load(); }
unsigned guest_presented() { return frames.load(); }
unsigned guest_peak() { return audio_peak(); }

void guest_set_pads(const AppPad pads[4]) {
    for (int i = 0; i < 4; ++i) pad_set_state(i, game_pad(pads[i]));
}

FrameLayout guest_update(const AppPad pads[4], uint32_t *pixels, int stride, int aa, int sharpness) {
    if (pads) guest_set_pads(pads);
    const auto now=trace_clock;
    const auto start=now ? now() : 0;
    auto batch=latest();
    const auto ready=now ? now() : 0;
    bool submitted=false;
#ifdef MKDD_OPENGL
    if (gpu) submitted=batch && gl_render::submit(*batch);
    else
#endif
    if (batch) submitted=raster::submit(*batch,true,feed.render_plan.get());
    if (submitted) {
        ++frames;
        last_work.commands=unsigned(batch->cmds.size());
        last_work.triangles=unsigned(batch->indices.size()/3);
    }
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
    if (!last_work.wide) return FRAME_STANDARD;
    return last_work.results ? FRAME_WIDE_RESULTS : FRAME_WIDE;
}
void guest_shutdown() {
    feed.stopping.store(true);
    feed.consumed.notify_one();
    if (feed.started) pthread_join(feed.thread,nullptr);
#ifdef MKDD_OPENGL
    if (gpu) gl_render::shutdown();
#endif
    if (!gpu) raster::shutdown();
    audio_close();
    threads_request_quit();
}
