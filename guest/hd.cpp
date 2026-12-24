// SPDX-License-Identifier: GPL-3.0-or-later
#include "hd.h"
#include "hd_image.h"
#include "texnames.h"
#include "player_icons.h"
#include "guest.h"
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <pthread.h>
#include <unordered_map>

namespace hd {
namespace {
constexpr size_t MiB=1024*1024;
constexpr size_t queue_limit=32*MiB, resident_limit=512*MiB;
struct Job {
    uint32_t id;
    uint64_t hash;
    char name[64];
};
struct Image {
    std::shared_ptr<gx::TexData> texture;
    size_t bytes;
};
struct Loader {
    TexPack *pack=nullptr;
    pthread_t thread{};
    std::mutex mutex;
    std::condition_variable changed;
    std::unordered_map<uint32_t,Job> matching;
    std::unordered_map<uint32_t,size_t> live;
    std::deque<Job> jobs;
    std::deque<Image> ready;
    size_t queued=0, resident=0;
    bool native_bc7=false, stream=false;
    std::atomic<bool> active{false};
    unsigned loaded=0, failed=0;
    char log[512]{};
} loader;

void *worker(void *) {
    auto &s=loader;
    unsigned next_report=1;
    std::unique_lock lock(s.mutex);
    while (s.active) {
        s.changed.wait(lock,[&]{ return !s.active || (!s.jobs.empty() && s.queued<queue_limit); });
        if (!s.active) break;
        Job job=s.jobs.front();
        s.jobs.pop_front();
        if (!s.stream && !s.live.count(job.id)) continue;
        const unsigned loaded=s.loaded, failed=s.failed;
        lock.unlock();
        // PS5 can close the title without a clean shutdown. Record just
        // three checkpoints locally, keeping file I/O off the render thread.
        if (loaded>=next_report && next_report) {
            next_report=next_report==1 ? 100 : next_report==100 ? 500 : 0;
            if (FILE *f=std::fopen(s.log,"a")) {
                std::fprintf(f,"HD textures: %u %s, %u fallbacks so far\n",loaded,
                             s.stream ? "decoded" : "replacements",failed);
                std::fclose(f);
            }
        }
        auto texture=std::make_shared<gx::TexData>();
        texture->id=job.id;
        texture->hash=job.hash;
        bool ok=read_image(s.pack,job.name,*texture,s.native_bc7);
        size_t bytes=0;
        for (const auto &level:texture->levels) bytes+=level.size()*4;
        lock.lock();
        if (s.stream) {
            // Return the key even on failure, so the display thread can
            // retire the request while leaving the original artwork live.
            if (!ok) { ++s.failed; texture->levels.clear(); bytes=0; }
            else ++s.loaded;
            s.queued+=bytes;
            s.ready.push_back({std::move(texture),bytes});
            continue;
        }
        if (!s.live.count(job.id)) continue;
        if (!ok || s.resident+bytes>resident_limit) {
            s.live.erase(job.id);
            ++s.failed;
            continue;
        }
        s.queued+=bytes;
        s.ready.push_back({std::move(texture),bytes});
    }
    return nullptr;
}
}

bool enabled() { return loader.active.load(std::memory_order_relaxed); }

// Run on the decoder thread only when the original GX cache misses. The
// original remains visible until the background reader finishes the image.
void replace(gx::TexData &t,const char *stem) {
    if (player_icons::reserved(t)) return;
    auto &s=loader;
    std::lock_guard lock(s.mutex);
    if (!s.active || s.matching.size()>=8192 || !texpack_contains(s.pack,stem)) return;
    // These two upscales discard intensity in zero-alpha texels. The
    // starting signal reads those channels independently for its lamps.
    // Keep the disc texture for the affected files, allowing revised packs.
    if (!std::strcmp(stem,"tex1_64x64_df50e2e540069e10_2")) {
        const unsigned crc=texpack_member_crc(s.pack,stem);
        if (crc==0xa3899cc0u || crc==0x5d842f3cu) return;
    }
    Job &job=s.matching[t.id];
    job.id=t.id;
    job.hash=t.hash;
    std::snprintf(job.name,sizeof job.name,"%s",stem);
}

const TexPack *archive() { return enabled() ? loader.pack : nullptr; }

unsigned take_key(uint32_t id) {
    auto &s=loader;
    std::lock_guard lock(s.mutex);
    auto i=s.matching.find(id);
    if (i==s.matching.end()) return 0;
    unsigned key=texpack_id(s.pack,i->second.name);
    s.matching.erase(i);
    return key;
}

bool request(unsigned key) {
    auto &s=loader;
    const char *name=key ? texpack_key(s.pack,key-1,nullptr,nullptr) : nullptr;
    if (!name) return false;
    Job job{key,0,{}};
    std::snprintf(job.name,sizeof job.name,"%s",name);
    std::lock_guard lock(s.mutex);
    if (!s.active || !s.stream || s.jobs.size()>=4096) return false;
    s.jobs.push_back(job);
    s.changed.notify_one();
    return true;
}

std::shared_ptr<gx::TexData> receive() {
    auto &s=loader;
    std::lock_guard lock(s.mutex);
    if (s.ready.empty()) return {};
    auto t=std::move(s.ready.front().texture);
    s.queued-=s.ready.front().bytes;
    s.ready.pop_front();
    s.changed.notify_one();
    return t;
}

void start(bool native_bc7,bool stream) {
    auto &s=loader;
    if (!s.pack) return;
    s.native_bc7=native_bc7;
    s.stream=stream;
    s.active=true;
    if (pthread_create(&s.thread,nullptr,worker,nullptr)) s.active=false;
    if (FILE *f=std::fopen(s.log,"a")) {
        std::fprintf(f,"HD textures: %u indexed, worker %s, DDS %s\n",texpack_count(s.pack),
                     s.active ? "started" : "unavailable",native_bc7 ? "BC7" : "RGBA");
        std::fclose(f);
    }
}

// On the display thread, after frame coalescing. Do not replace an ID before
// its initial upload or after it has been retired. Pace large uploads across
// frames and never hold a renderer or simulation lock while reading the ZIP.
size_t apply(gx::Batch &b,bool racing) {
    auto &s=loader;
    if (!s.active) return 0;
    std::lock_guard lock(s.mutex);
    for (auto id:b.dead_textures) {
        s.matching.erase(id);
        if (auto i=s.live.find(id);i!=s.live.end()) {
            s.resident-=i->second;
            s.live.erase(i);
        }
    }
    for (const auto &t:b.new_textures) {
        auto i=s.matching.find(t->id);
        if (i==s.matching.end()) continue;
        if (s.jobs.size()<4096) {
            s.jobs.push_back(i->second);
            s.live.emplace(t->id,0);
        }
        s.matching.erase(i);
    }
    const bool notify=!s.ready.empty() || !b.new_textures.empty();
    size_t sent=0;
    // Keep large bursts in loading screens. During a race send at most
    // two textures per game update, letting a large image go through alone.
    const size_t budget=racing ? MiB/2 : 2*MiB;
    for (int n=0;n<(racing ? 2 : 12) && !s.ready.empty();++n) {
        Image &image=s.ready.front();
        if (sent && sent+image.bytes>budget) break;
        if (auto i=s.live.find(image.texture->id);i!=s.live.end()) {
            if (s.resident+image.bytes<=resident_limit) {
                i->second=image.bytes;
                s.resident+=image.bytes;
                sent+=image.bytes;
                b.new_textures.push_back(std::move(image.texture));
                ++s.loaded;
            } else {
                s.live.erase(i);
                ++s.failed;
            }
        }
        s.queued-=image.bytes;
        s.ready.pop_front();
    }
    if (notify) s.changed.notify_one();
    return sent;
}

void stop() {
    auto &s=loader;
    bool running;
    {
        std::lock_guard lock(s.mutex);
        running=s.active.exchange(false);
        s.changed.notify_one();
    }
    if (running) pthread_join(s.thread,nullptr);
    if (running) if (FILE *f=std::fopen(s.log,"a")) {
        std::fprintf(f,"HD textures: %u %s, %u fallbacks\n",s.loaded,
                     s.stream ? "decoded" : "replacements",s.failed);
        std::fclose(f);
    }
    texpack_close(s.pack);
    s.pack=nullptr;
    s.matching.clear();
    s.jobs.clear();
    s.live.clear();
    s.ready.clear();
    s.queued=s.resident=s.loaded=s.failed=0;
}
}

unsigned guest_texture_pack(const char *data_dir,int enabled) {
    auto &s=hd::loader;
    char path[512];
    if (std::snprintf(path,sizeof path,"%s/textures.zip",data_dir)>=int(sizeof path)) return 0;
    std::snprintf(s.log,sizeof s.log,"%s/platform.log",data_dir);
    s.pack=texpack_open(path);
    unsigned count=texpack_count(s.pack);
    if (!enabled) hd::stop();
    return count;
}
