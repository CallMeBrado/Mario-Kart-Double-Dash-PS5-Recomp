// SPDX-License-Identifier: GPL-3.0-or-later
#include "gl_hd.h"
#include "gl_gx.h"
#include "hd.h"
#include "hd_slice.h"
#include "gl_display.h"
#include <glad/gl.h>
#include <algorithm>
#include <cstring>
#include <deque>
#include <unordered_map>

namespace gl_hd {
namespace {
constexpr size_t KiB=1024, MiB=1024*KiB;
constexpr size_t limit=512*MiB, warm_limit=160*MiB;
constexpr size_t storage_target=1024*MiB;
struct Binding { uint32_t id; uint64_t hash; };
enum class State { Empty, Waiting, Reading, Staging, Ready, Failed };
struct Slot {
    State state=State::Empty;
    GLuint name=0;
    unsigned width=0,height=0,levels=0;
    size_t bytes=0,storage=0;
    uint64_t touched=0;
    std::vector<Binding> users;
};
struct Transfer {
    std::shared_ptr<gx::TexData> t;
    hd::Cursor cursor;
};
struct Cache {
    std::vector<Slot> slots;
    std::unordered_map<uint32_t,unsigned> ids;
    std::deque<unsigned> demand,warm;
    std::vector<unsigned> publish;
    std::vector<Transfer> active;
    uint64_t frame=0;
    unsigned reading=0;
    size_t storage=0;
    Stats stats;
} cache;

// Race models use non-mip CMPR body sheets. Prioritize these and the
// shared HUD before spending spare menu time on larger pack entries.
unsigned priority(const char *stem,unsigned group,unsigned bytes) {
    const char *shape=stem+5;
    const char *suffix=std::strrchr(stem,'_');
    bool cmpr=suffix && !std::strcmp(suffix,"_14") && !std::strstr(stem,"_m_");
    auto is=[&](const char *size){ return !std::strncmp(shape,size,std::strlen(size)); };
    if (cmpr && is("256x128_")) return 0;
    if (is("512x1024_") && !std::strcmp(suffix,"_1")) return 1;
    if (cmpr && (is("32x128_") || is("64x32_") || is("32x64_") || is("32x32_"))) return 2;
    if (group==TEXPACK_HUD || group==TEXPACK_EFFECT || group==TEXPACK_CHARACTER) return 3;
    if (cmpr && (is("64x64_") || is("128x128_") || is("64x128_") || is("128x64_"))) return 4;
    if (group==TEXPACK_COURSE || group==TEXPACK_UI) return 5;
    return bytes>=MiB ? 7 : 6;
}

void attach(Slot &s,Binding b) {
    gx::bind_hd(b.id,b.hash,s.name,s.width,s.height,s.levels);
    ++cache.stats.binds;
}

// Process only each original GX batch. bind_hd replaces or bypasses the
// native GL upload, and the cache retains ownership across ID retirement.
void sync(const gx::Batch &b) {
    ++cache.frame;
    for (auto id:b.dead_textures) {
        hd::take_key(id);
        auto pos=cache.ids.find(id);
        if (pos==cache.ids.end()) continue;
        auto &s=cache.slots[pos->second];
        s.touched=cache.frame;
        std::erase_if(s.users,[&](Binding u){return u.id==id;});
        cache.ids.erase(pos);
    }
    for (unsigned key:cache.publish) {
        auto &s=cache.slots[key];
        for (auto u:s.users) attach(s,u);
    }
    cache.publish.clear();
    for (const auto &t:b.new_textures) {
        unsigned key=hd::take_key(t->id);
        if (!key || !cache.ids.emplace(t->id,key).second) continue;
        auto &s=cache.slots[key];
        s.touched=cache.frame;
        s.users.push_back({t->id,t->hash});
        if (s.state==State::Ready) {
            attach(s,s.users.back());
            ++cache.stats.reused;
        } else if (s.state==State::Empty) {
            cache.demand.push_back(key);
            s.state=State::Waiting;
        }
    }
}

void queue_reads(bool race) {
    // Leave room for demand reads even if a race interrupts preloading.
    while (cache.reading+cache.active.size()<4) {
        unsigned key;
        if (!cache.demand.empty()) {
            key=cache.demand.front();
            cache.demand.pop_front();
            if (cache.slots[key].users.empty()) {
                cache.slots[key].state=State::Empty;
                continue;
            }
        } else {
            if (race || cache.warm.empty() || cache.stats.resident>=warm_limit ||
                cache.reading+cache.active.size()>=2) return;
            key=cache.warm.front();
            cache.warm.pop_front();
            if (cache.slots[key].state!=State::Empty) continue;
        }
        auto &s=cache.slots[key];
        if (hd::request(key)) {
            s.state=State::Reading;
            ++cache.reading;
        } else {
            s.state=State::Failed;
            ++cache.stats.failed;
        }
    }
}

void release(Slot &s) {
    if (s.name) glDeleteTextures(1,&s.name);
    cache.stats.resident-=s.bytes;
    cache.storage-=s.storage;
    s.name=0;
    s.bytes=s.storage=0;
    s.state=State::Empty;
}

bool evict_oldest() {
    Slot *old=nullptr;
    for (auto &s:cache.slots) {
        // GX retains dead IDs until the start of the following batch.
        if (s.state!=State::Ready || !s.users.empty() || s.touched+2>=cache.frame) continue;
        if (!old || s.touched<old->touched) old=&s;
    }
    if (!old) return false;
    release(*old);
    return true;
}

bool allocate(Slot &s,const gx::TexData &t,bool blocks) {
    size_t bytes=0;
    for (const auto &l:t.levels) bytes+=l.size()*4;
    size_t storage=bytes;
#ifdef __PROSPERO__
    storage=hd::ps5_storage(t.width,t.height,unsigned(t.levels.size()));
#endif
    if (!bytes || bytes>limit) return false;
    while (cache.stats.resident+bytes>limit)
        if (!evict_oldest()) return false;
    s.width=t.width;
    s.height=t.height;
    s.levels=unsigned(t.levels.size());
    s.bytes=bytes;
    s.storage=storage;
    cache.storage+=storage;
    cache.stats.resident+=bytes;
    glGenTextures(1,&s.name);
    glBindTexture(GL_TEXTURE_2D,s.name);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,s.levels-1);
    if (!gl_display_sample_storage(s.levels,t.width,t.height,blocks)) {
        if (blocks) return false;
        for (unsigned i=0;i<s.levels;++i)
            glTexImage2D(GL_TEXTURE_2D,i,GL_RGBA8,std::max(1u,t.width>>i),
                         std::max(1u,t.height>>i),0,GL_RGBA,GL_UNSIGNED_BYTE,nullptr);
    }
    return glGetError()==GL_NO_ERROR;
}

void fail(Slot &s) {
    release(s);
    s.state=State::Failed;
    ++cache.stats.failed;
}
}

void start() {
    auto *pack=hd::archive();
    if (!pack) return;
    const unsigned entries=texpack_entries(pack);
    cache.slots.resize(entries+1);
    std::vector<std::pair<unsigned,unsigned>> keys;
    for (unsigned i=0;i<entries;++i) {
        unsigned bytes,group;
        auto *stem=texpack_key(pack,i,&bytes,&group);
        if (!stem || group==TEXPACK_LOCALE) continue;
        keys.emplace_back(priority(stem,group,bytes),i+1);
    }
    std::sort(keys.begin(),keys.end());
    for (auto k:keys) cache.warm.push_back(k.second);
    queue_reads(false);
}

size_t pump(gx::Batch *batch,bool racing) {
    if (cache.slots.empty()) return 0;
    if (batch) {
        sync(*batch);
        // Spread reclamation over several frames. An active set can
        // exceed the target until the last GX user retires.
        for (unsigned i=0;i<4 && cache.storage>storage_target;++i)
            if (!evict_oldest()) break;
    }
    while (cache.reading) {
        auto t=hd::receive();
        if (!t) break;
        --cache.reading;
        auto &s=cache.slots[t->id];
        if (t->levels.empty()) { fail(s); continue; }
        s.state=State::Staging;
        cache.active.push_back({std::move(t),{}});
    }
    queue_reads(racing);
    if (cache.active.empty()) return 0;
    // Split both base levels and mip chains. No single image can exceed
    // the limit, even with a full-size (8 MiB) BC7 surface.
    const size_t budget=(racing ? 48 : 96)*KiB;
    size_t sent=0;
    unsigned calls=0;
    // OpenGL errors persist across frame boundaries. A pending error in a
    // previous draw does not mean the next allocation or upload failed.
    for (int i=0;i<8;++i) {
        const auto e=glGetError();
        if (!e) break;
        gl_render::error("GL before HD upload: 0x%x",e);
    }
    glActiveTexture(GL_TEXTURE0);
    glPixelStorei(GL_UNPACK_ALIGNMENT,4);
    glPixelStorei(GL_UNPACK_ROW_LENGTH,0);
    while (!cache.active.empty() && budget-sent>=16 && calls<12) {
        auto it=std::find_if(cache.active.begin(),cache.active.end(),[](const Transfer &x) {
            return !cache.slots[x.t->id].users.empty();
        });
        if (it==cache.active.end()) {
            if (racing && cache.demand.empty()) break;
            it=cache.active.begin();
        }
        const auto &t=*it->t;
        auto &s=cache.slots[t.id];
        // Don't hold up newly visible textures behind unused work.
        if (s.users.empty() && (racing || (!s.name && cache.stats.resident>=warm_limit))) {
            release(s);
            cache.active.erase(it);
            continue;
        }
        const bool blocks=hd::compressed(t);
        if (!s.name && !allocate(s,t,blocks)) {
            // Without room while everything is in use, try again the next
            // time the game loads this texture. A GL error is permanent.
            const bool full=!s.name;
            fail(s);
            if (full) s.state=State::Empty;
            cache.active.erase(it);
            continue;
        }
        glBindTexture(GL_TEXTURE_2D,s.name);
        hd::Slice slice;
        while (calls<12 && it->cursor.next(t,blocks,budget-sent,slice)) {
            auto *data=reinterpret_cast<const uint8_t *>(t.levels[slice.level].data())+slice.offset;
            if (blocks)
                glCompressedTexSubImage2D(GL_TEXTURE_2D,slice.level,slice.x,slice.y,
                    slice.w,slice.h,0x8e8c,GLsizei(slice.bytes),data);
            else
                glTexSubImage2D(GL_TEXTURE_2D,slice.level,slice.x,slice.y,
                    slice.w,slice.h,GL_RGBA,GL_UNSIGNED_BYTE,data);
            sent+=slice.bytes;
            ++calls;
        }
        if (glGetError()!=GL_NO_ERROR) fail(s);
        else if (!it->cursor.done(t)) break;
        else {
            s.state=State::Ready;
            s.touched=cache.frame;
            ++cache.stats.completed;
            if (s.users.empty()) ++cache.stats.preloaded;
            else cache.publish.push_back(t.id);
        }
        cache.active.erase(it);
    }
    queue_reads(racing);
    return sent;
}

Stats stats() { return cache.stats; }
void stop() {
    for (auto &s:cache.slots) if (s.name) glDeleteTextures(1,&s.name);
    cache=Cache{};
}
}
