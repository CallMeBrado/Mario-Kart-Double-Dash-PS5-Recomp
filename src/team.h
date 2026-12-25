/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/* Native GM4E01 IDs. Drivers start at one. Red Fire is kart zero. */
typedef struct { unsigned front, rear, kart; } RaceTeam;
enum { DRIVER_COUNT=20, KART_COUNT=21, PARADE_KART=20 };

static inline unsigned driver_weight(unsigned id)
{
    static const unsigned char weights[DRIVER_COUNT]={0,0,0,0,1,1,1,1,2,1,1,1,2,0,2,0,0,0,2,2};
    return id && id<=DRIVER_COUNT ? weights[id-1] : 255;
}

static inline unsigned kart_weight(unsigned id)
{
    static const unsigned char weights[KART_COUNT]={1,2,1,0,1,0,2,2,1,0,1,0,1,0,1,0,0,0,2,2,2};
    return id<KART_COUNT ? weights[id] : 255;
}

static inline unsigned team_weight(RaceTeam t)
{
    unsigned a=driver_weight(t.front), b=driver_weight(t.rear);
    return a>b ? a : b;
}

static inline int valid_team(RaceTeam t)
{
    return t.front!=t.rear && team_weight(t)<=2 && t.kart<KART_COUNT &&
           (t.kart==PARADE_KART || kart_weight(t.kart)==team_weight(t));
}

static inline int same_team(RaceTeam a,RaceTeam b)
{
    return a.front==b.front && a.rear==b.rear && a.kart==b.kart;
}

static inline unsigned driver_at(unsigned cursor)
{
    static const unsigned char order[DRIVER_COUNT]={
        7,8,5,6, 11,12,1,2, 17,18,4,3, 13,14,15,16, 9,10,20,19
    };
    return cursor<DRIVER_COUNT ? order[cursor] : 0;
}

static inline unsigned driver_index(unsigned id)
{
    for (unsigned i=0;i<DRIVER_COUNT;i++) if (driver_at(i)==id) return i;
    return 0;
}

/* Keep locked karts in the list so their status is visible. */
static inline unsigned team_karts(RaceTeam t,unsigned ids[KART_COUNT])
{
    unsigned n=0;
    static const unsigned char order[KART_COUNT]={5,13,3,11,9,15,16,17,0,8,4,12,2,10,14,6,1,7,19,18,20};
    for (unsigned i=0;i<KART_COUNT;i++) {
        t.kart=order[i];
        if (valid_team(t)) ids[n++]=t.kart;
    }
    return n;
}
