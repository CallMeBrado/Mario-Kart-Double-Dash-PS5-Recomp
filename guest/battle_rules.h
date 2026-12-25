// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "runtime.h"
#include <cstdint>

namespace battle {

// All inputs are derived from the same simulation tick on every peer.
// Never sample a camera, display clock, controller owner or host RNG.
struct Rules {
    static constexpr unsigned Balloon=4, Bomb=6, Shine=7;
    struct Kart {
        int x,z,forward_x,forward_z;
        unsigned stalled,backing;
        bool out;
    } karts[4]{};
    unsigned scores[4]{}, target=0;
    bool shine=false;
    int owner=-1, shine_x=0, shine_z=0;
    unsigned tick=0;

    static bool valid(uint32_t addr) {
        return !(addr&3) && addr>=0x80000000u && addr<0x817ff000u;
    }
    static int coord(uint32_t addr,float scale=1) {
        float value=LDF32(addr)*scale;
        return value>=-1000000 && value<=1000000 ? int(value) : 0;
    }

    // Called before RaceDirector::calc. Mirror its native end tests
    // (801A0860 / 801A08B4 / 801A090C), including the two-player star
    // target and each player's own remaining Shine time. RaceMgr has
    // already broken ties when it ranked the preceding simulation step.
    // -2 = invalid state, -1 = keep playing, otherwise the winning seat.
    int update(CPU *c,unsigned mgr,unsigned mode,unsigned count,unsigned departed,unsigned &check) {
        if (!valid(mgr) || count<2 || count>4 ||
            (mode!=Balloon && mode!=Bomb && mode!=Shine)) return -2;
        if (mode==Bomb) {
            const int stars=int16_t(mem_r16(c->r[13]-31094));
            if (stars<=0) return -2;
            target=unsigned(stars);
        } else if (mode==Balloon) target=3;
        auto add=[&](unsigned v){ check=check*16777619u ^ v; };
        add(mode); add(departed); add(target);
        shine=mode==Shine;
        owner=-1;
        if (shine) {
            const auto supervisor=mem_r32(c->r[13]-23356);
            const auto mark=valid(supervisor) ? mem_r32(supervisor+0x3c) : 0;
            if (!valid(mark)) return -2;
            owner=int16_t(mem_r16(mark+0x1ae));
            if (owner>=int(count) || owner<0) owner=-1;
            shine_x=coord(mark+4);
            shine_z=coord(mark+12);
            add(owner); add(shine_x); add(shine_z);
        }
        int leader=-1, winner=-1;
        unsigned candidates=0;
        for (unsigned i=0;i<count;i++) {
            const auto p=mem_r32(mgr+0x48+4*i);
            const auto model=mem_r32(mgr+0x68+4*i);
            if (!valid(p) || !valid(model)) return -2;
            const auto rank=mem_r32(p+0x88);
            if (rank==1) leader=i;
            const unsigned offset=mode==Balloon ? 0x90 : mode==Bomb ? 0xa6 : 0xa8;
            const int score=int16_t(mem_r16(p+offset));
            // The native Shine countdown runs at 60 simulation ticks
            // per second. Show zero only once the clock has expired.
            scores[i]=score<=0 ? 0u : shine ? unsigned(score+59)/60 : unsigned(score);
            if (shine && scores[i]>target) target=scores[i];
            add(mem_r32(p+0x5c)); add(mem_r32(p+0x60)); add(mem_r32(p+0x64));
            add(rank); add(score);
            auto &k=karts[i];
            const int x=coord(p+0x5c),z=coord(p+0x64);
            const int dx=x-k.x,dz=z-k.z;
            if (k.backing) --k.backing;
            else if (tick<240 || dx< -5 || dx>5 || dz< -5 || dz>5) k.stalled=0;
            else if (++k.stalled>=75) { k.stalled=0; k.backing=48; }
            k.x=x; k.z=z;
            k.forward_x=coord(model+0x48,1024);
            k.forward_z=coord(model+0x68,1024);
            k.out=mode==Balloon && score<=0;
            if (mode==Balloon ? score>0 : mode==Bomb ? score>=int(target) : score<=0) {
                if (!candidates || rank==1) winner=i;
                ++candidates;
            }
        }
        ++tick;
        if (mode==Balloon) {
            if (candidates>1) return -1;
            if (!candidates) return leader<0 ? -2 : leader;
        }
        return winner;
    }

    // VS RivalKart needs a track centerline, which arenas don't have.
    // Feed ordinary packed controls instead. Chase the Shine, or the
    // nearest surviving rival. A carrier steers away from its pursuer.
    void drive(unsigned count,unsigned departed,uint16_t *inputs) const {
        for (unsigned i=0;i<count;i++) if (departed&(1u<<i)) {
            const auto &k=karts[i];
            inputs[i]=0;
            if (k.out) continue;
            int dx=0,dz=0;
            int64_t best=INT64_MAX;
            for (unsigned j=0;j<count;j++) if (i!=j && !karts[j].out) {
                const int x=karts[j].x-k.x,z=karts[j].z-k.z;
                const int64_t d=int64_t(x)*x+int64_t(z)*z;
                if (d<best) { best=d; dx=x; dz=z; }
            }
            if (owner==int(i)) { dx=-dx; dz=-dz; }
            else if (shine) { dx=shine_x-k.x; dz=shine_z-k.z; }
            const int64_t ahead=int64_t(k.forward_x)*dx+int64_t(k.forward_z)*dz;
            const int64_t side=int64_t(k.forward_x)*dz-int64_t(k.forward_z)*dx;
            const unsigned phase=tick+41*i;
            const int axis=ahead<=0 ? (side<0 ? -15 : 15) :
                           side>ahead/2 ? 15 : side< -ahead/2 ? -15 : int(side*30/ahead);
            const bool reverse=k.backing>0;
            const int steer=reverse ? (i&1 ? 15 : -15) : axis;
            const unsigned item=phase%80<6 ? 4 : 0;
            inputs[i]=uint16_t(((unsigned(steer)&31)<<11) | item | (reverse ? 2 : 1));
        }
    }
};

} // namespace battle
