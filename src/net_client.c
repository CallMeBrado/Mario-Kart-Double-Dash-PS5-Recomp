/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "net_client.h"
#include "netplay.h"
#include "secure_ws.h"
#include "setup.h"
#include "mods.h"
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

/* One TCP worker per match. Keep enough ordered history for recovery
 * after a short transport stall, independent of the normal input delay. */
enum { HISTORY=96, MAX_RESERVE=3 };
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static _Atomic unsigned ports,at_menu,cpus;
static _Atomic bool cancelled;
static _Atomic bool leaving;
static pthread_t thread;
static bool started;
#if defined(MKDD_GUEST) && defined(MKDD_WSS)
static const char *disc_path;
void net_disc(const char *path) { disc_path=path; }
#endif
static struct {
    OnlineView view;
    RaceTeam selected;
    struct sockaddr_in address;
    char hostname[128];
    char sends[1024];
    unsigned length,received,consumed,sent,public_size;
    Career pending[8];
    unsigned records;
    RoomSeries series;
    unsigned rule_count,mask,displayed_revision;
    Lobby lobby;
    unsigned lobby_count;
    RaceTeam requested;
    bool changing_team;
    unsigned reserve,last_starved,trim_us;
    int x,z;
    unsigned rank;
    bool reviewed,sampled,stats_only,board_only,board_header;
    bool times_only;
    unsigned people;
    TrialGhost ghost;
    bool room_confirmed,jumping;
    char invite[32];
    uint16_t frames[HISTORY][8];
    unsigned cpu_tick[8];
    bool ready,finished;
} linkup;

static uint64_t millis(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return (uint64_t)t.tv_sec*1000 + t.tv_nsec/1000000;
}

void net_menu(int here) { at_menu=here; }
int net_at_menu(void) { return at_menu!=0; }

int net_returning(void) {
    pthread_mutex_lock(&lock);
    const OnlineView *v=&linkup.view;
    int yes=(v->phase==NET_ERROR && v->retry) || (v->phase==NET_CONNECT && v->resuming);
    pthread_mutex_unlock(&lock);
    return yes;
}

unsigned net_ports(void) { return ports; }
unsigned net_cpus(void) { return cpus; }

unsigned net_ticks(void) {
    pthread_mutex_lock(&lock);
    unsigned n=linkup.consumed;
    pthread_mutex_unlock(&lock);
    return n;
}

static bool live(void) {
    unsigned p=linkup.view.phase;
    return (p>=NET_SEARCH && p<=NET_RACE) || p==NET_CONNECT ||
           (p==NET_RESULTS && (linkup.view.room || linkup.public_size));
}

static void fail(const char *reason) {
    if (!live()) return;
    ports=0;
    linkup.view.phase=NET_ERROR;
    snprintf(linkup.view.error,sizeof linkup.view.error,"%s",reason);
}

void net_fail(const char *reason) {
    pthread_mutex_lock(&lock);
    fail(reason);
    pthread_mutex_unlock(&lock);
}

static void interrupted(const char *reason) {
    pthread_mutex_lock(&lock);
    // Leaving also closes the link. Only a dropped one is worth retrying.
    if (leaving) reason="You left the match. No XP awarded.";
    else if (live() && (linkup.room_confirmed || linkup.view.resuming)) linkup.view.retry=1;
    fail(reason);
    leaving=false;
    pthread_mutex_unlock(&lock);
}

static void enqueue(const char *fmt,unsigned a,unsigned b) {
    size_t room=sizeof linkup.sends-linkup.length;
    int n=snprintf(linkup.sends+linkup.length,room,fmt,a,b);
    if (n<0 || (size_t)n>=room) fail("Server stopped reading. Race ended.");
    else linkup.length+=n;
}

// Hex preserves spaces in the relay's space-delimited protocol. Only the
// name shown on Quick Match is encoded here. Identity remains the random key.
static const char hex_digits[]="0123456789abcdef";
static bool valid_code(const char *s) {
    return strnlen(s,ROOM_DIGITS+1)==ROOM_DIGITS && strspn(s,"0123456789")==ROOM_DIGITS;
}
static bool decode_name(const char *token,char dst[RACER_NAME_MAX+1]) {
    size_t len=strlen(token);
    if (!len || len%2 || len>2*RACER_NAME_MAX) return false;
    for (size_t i=0;i<len;i+=2) {
        const char *hi=strchr(hex_digits,token[i]), *lo=strchr(hex_digits,token[i+1]);
        if (!hi || !lo) return false;
        unsigned ch=(unsigned)(hi-hex_digits)*16+(unsigned)(lo-hex_digits);
        if (ch<32 || ch>126) return false;
        dst[i/2]=(char)ch;
    }
    dst[len/2]=0;
    return net_valid_name(dst);
}

static bool number(const char *s,unsigned limit,unsigned *value) {
    uint64_t n=0;
    if (!s || !*s) return false;
    for (;*s;s++) {
        if (*s<'0'||*s>'9') return false;
        n=n*10+(*s-'0');
        if (n>limit) return false;
    }
    *value=(unsigned)n;
    return true;
}

static bool cup_record(RoomSeries *a,char **v,unsigned seats) {
    RoomRules *r=&a->rules;
    if (r->mode!=MODE_VS || !number(v[0],CUP_CUSTOM,&r->cup) || !r->cup ||
        r->rounds<2 || strlen(v[1])!=r->rounds ||
        (r->cup<=CUP_SPECIAL && r->rounds!=4) || (r->cup==CUP_ALL && r->rounds!=16))
        return false;
    unsigned seen=0;
    for (unsigned i=0;i<r->rounds;i++) {
        const char *digit=strchr(hex_digits,v[1][i]);
        if (!digit) return false;
        unsigned id=1+(unsigned)(digit-hex_digits);
        if ((seen&(1u<<id)) || (r->cup<=CUP_SPECIAL && id!=4*(r->cup-1)+i+1) ||
            (r->cup==CUP_ALL && (i==0 || i==15) && id!=i+1)) return false;
        seen|=1u<<id;
        r->tracks[i]=id;
    }
    bool results=strcmp(v[2],"-")!=0;
    if (results && strlen(v[2])!=seats) return false;
    seen=0;
    for (unsigned i=0;i<seats;i++) {
        if (!number(v[3+i],10*(a->round-1+results),&a->points[i])) return false;
        if (results) {
            unsigned place=v[2][i]-'0';
            if (!place || place>seats || (seen&(1u<<place))) return false;
            seen|=1u<<place;
            a->places[i]=place;
        }
    }
    return true;
}

/* Validate a complete line, including count and seat, before publishing it.
 * All server strings except the restricted display names stay off the UI. */
static bool trial_message(OnlineView *s,unsigned n,char **v) {
    TrialView *t=&s->trial;
    if (linkup.times_only) {
        if (!linkup.board_header) {
            if (n!=7 || strcmp(v[0],"TIMES") || !number(v[1],t->page,&t->page) ||
                !number(v[2],8000008,&t->total) || !number(v[3],t->total,&t->rank) ||
                !number(v[4],UINT32_MAX,&t->personal) || !number(v[5],300000,&t->best) ||
                !number(v[6],t->best,&t->lap) || !!t->rank!=!!t->personal ||
                (t->page && t->page*8>=t->total)) return false;
            linkup.board_header=true;
            return true;
        }
        if (n==1 && !strcmp(v[0],"END")) {
            unsigned left=t->total-t->page*8;
            if (t->count!=(left<8 ? left : 8)) return false;
            t->ready=1;
            s->phase=NET_TIMES;
            return true;
        }
        unsigned i=t->count;
        if (n!=6 || strcmp(v[0],"TIME") || i>=8 ||
            !number(v[1],t->total,&t->rows[i].rank) || !t->rows[i].rank ||
            !number(v[2],UINT32_MAX,&t->rows[i].id) || !t->rows[i].id ||
            !decode_name(v[3],t->rows[i].name) || !number(v[4],300000,&t->rows[i].total) ||
            !number(v[5],t->rows[i].total,&t->rows[i].lap) || !t->rows[i].lap) return false;
        t->count++;
        return true;
    }
    if (n==1 && !strcmp(v[0],"KEEP")) return true;
    if (s->phase==NET_CONNECT) {
        TrialGhost *g=&linkup.ghost;
        if (n==7 && !strcmp(v[0],"GHOST") && t->target && !g->frames) {
            if (!decode_name(v[1],t->ghost) || !number(v[2],DRIVER_COUNT,&g->team.front) ||
                !number(v[3],DRIVER_COUNT,&g->team.rear) || !number(v[4],KART_COUNT-1,&g->team.kart) ||
                !valid_team(g->team) || !number(v[5],300000,&g->time_ms) || !g->time_ms ||
                !number(v[6],TRIAL_FRAMES,&g->frames) || !g->frames) return false;
            t->ghost_time=g->time_ms;
            t->ghost_frames=g->frames;
            return true;
        }
        if (n==3 && !strcmp(v[0],"PADS")) {
            unsigned offset,len=strlen(v[2]);
            if (!len || len%4 || !number(v[1],sizeof g->pads,&offset) || offset!=2*t->downloaded ||
                offset+len/2>g->frames*2) return false;
            for (unsigned j=0;j<len;j+=2) {
                const char *a=strchr(hex_digits,v[2][j]),*b=strchr(hex_digits,v[2][j+1]);
                if (!a || !b) return false;
                g->pads[offset++]=(a-hex_digits)*16+(b-hex_digits);
            }
            t->downloaded+=len/4;
            return true;
        }
        if (n==1 && !strcmp(v[0],"MORE") && t->downloaded<g->frames) {
            enqueue("MORE\n",0,0);
            return true;
        }
        if (n==1 && !strcmp(v[0],"TRIAL") && !!t->target==!!g->frames && t->downloaded==g->frames) {
            s->phase=NET_LOAD;
            s->size=s->count=1;
            s->track=t->course;
            s->seed=(unsigned)millis()|1;
            s->mode=MODE_TRIAL;
            ports=1;
            return true;
        }
    }
    if (n==1 && !strcmp(v[0],"GO") && s->phase==NET_LOAD && linkup.ready) {
        s->phase=NET_RACE;
        return true;
    }
    if (s->phase!=NET_RACE) return false;
    if (n==2 && !strcmp(v[0],"DELTA")) {
        unsigned value;
        int negative=*v[1]=='-';
        if (!number(v[1]+negative,300000,&value)) return false;
        t->delta=negative ? -(int)value : (int)value;
        t->has_delta=1;
        return true;
    }
    if (n==3+t->laps && !strcmp(v[0],"RESULT") && linkup.finished &&
        number(v[1],1,&t->record) && number(v[2],1,&t->fastest)) {
        unsigned prev=0;
        for (unsigned i=0;i<t->laps;i++) {
            unsigned split;
            if (!number(v[3+i],300000,&split) || split<=prev) return false;
            t->lap_times[i]=split-prev;
            prev=split;
        }
        if (prev!=t->elapsed) return false;
        s->phase=NET_RESULTS;
        ports=0;
        return true;
    }
    return false;
}

static bool read_style(char **v,Style *s) {
    return number(v[0],COLORS-1,&s->color) && number(v[1],AWARDS,&s->badge) &&
        number(v[2],AWARDS,&s->title) && number(v[3],99,&s->prestige) &&
        number(v[4],(1u<<(AWARDS+1))-1,&s->earned) &&
        (s->earned & (1u<<s->badge)) && (s->earned & (1u<<s->title));
}

static bool message(char *line) {
    char *v[68];
    unsigned n=0;
    for (;;) {
        if (n==68 || !*line) return false;
        v[n++]=line;
        line=strchr(line,' ');
        if (!line) break;
        *line++=0;
    }
    OnlineView *old=&linkup.view;
    if (linkup.people) {
        Friends *f=&old->friends;
        if (linkup.people==2) {
            if (n!=1 || strcmp(v[0],"HERE")) return false;
            old->phase=NET_OFF;
            return true;
        }
        if (!linkup.board_header) {
            if (n!=7 || strcmp(v[0],"PEOPLE") || !number(v[1],99999999,&f->code) || f->code<10000000 ||
                !number(v[2],FRIEND_TABS-1,&f->tab) || !number(v[3],1000000,&f->page) ||
                !number(v[4],8000008,&f->total) || !number(v[5],UINT32_MAX,&f->inbox) ||
                !number(v[6],1,&f->ok) || (f->page && f->page*8>=f->total)) return false;
            linkup.board_header=true;
            return true;
        }
        if (n==1 && !strcmp(v[0],"END")) {
            unsigned left=f->total-f->page*8;
            if (f->count!=(left<8 ? left : 8)) return false;
            f->ready=1;
            old->phase=NET_FRIENDS;
            return true;
        }
        if (n!=7 || strcmp(v[0],"PERSON") || f->count>=8) return false;
        Contact *c=&f->rows[f->count++];
        if (!number(v[1],99999999,&c->code) || c->code<10000000 || !decode_name(v[2],c->name) ||
            !number(v[3],BLOCKED,&c->relation) || !number(v[4],NET_RESULTS,&c->phase) ||
            !number(v[5],MODE_SHINE,&c->mode)) return false;
        if (strcmp(v[6],"-")) {
            if (!valid_code(v[6]) || c->relation!=FRIENDS || c->phase!=NET_VOTE) return false;
            strcpy(c->room,v[6]);
        }
        return true;
    }
    if (linkup.board_only) {
        Leaderboard *b=&old->board;
        if (!linkup.board_header) {
            if (n!=5 || strcmp(v[0],"BOARD") || !number(v[1],b->page,&b->page) ||
                !number(v[2],8000008,&b->total) || !number(v[3],b->total,&b->rank) ||
                !number(v[4],UINT32_MAX,&b->score) || !!b->score!=!!b->rank ||
                (b->page && b->page*BOARD_ROWS>=b->total)) return false;
            linkup.board_header=true;
            return true;
        }
        if (n==1 && !strcmp(v[0],"END")) {
            unsigned left=b->total-b->page*BOARD_ROWS;
            if (b->count!=(left<BOARD_ROWS ? left : BOARD_ROWS)) return false;
            b->ready=1;
            old->phase=NET_BOARD;
            return true;
        }
        unsigned i=b->count;
        if (n!=5 || strcmp(v[0],"ROW") || i>=BOARD_ROWS ||
            !number(v[1],b->total,&b->rows[i].rank) || !b->rows[i].rank ||
            !number(v[2],UINT32_MAX,&b->rows[i].score) || !b->rows[i].score ||
            !number(v[3],1,&b->rows[i].self) || !decode_name(v[4],b->rows[i].name) ||
            (i && b->rows[i].score>b->rows[i-1].score) ||
            (b->rows[i].self && (b->rows[i].rank!=b->rank || b->rows[i].score!=b->score))) return false;
        b->count++;
        return true;
    }
    // The relay sends the complete set before a roster change or result.
    // Publish it atomically with STATE so the stats cannot move to a
    // different player when a seat is vacated.
    if (linkup.stats_only || !strcmp(v[0],"CAREER")) {
        unsigned i=0,xp=0;
        if (linkup.stats_only) {
            ProfileView *a=&old->profile;
            if (!strcmp(v[0],"PROFILE") && n==12 && !linkup.records) {
                if (!read_style(v+1,&linkup.pending[0].style)) return false;
                for (int j=0;j<3;j++)
                    if (!number(v[6+2*j],j==2 ? 16 : 20,&a->favorites[j]) ||
                        !number(v[7+2*j],UINT32_MAX,&a->uses[j])) return false;
                linkup.records=1;
                return true;
            }
            if (!strcmp(v[0],"HISTORY") && n==7 && linkup.records && a->count<8) {
                unsigned j=a->count++;
                return number(v[1],7,&a->history[j].mode) && number(v[2],16,&a->history[j].track) &&
                    number(v[3],1,&a->history[j].won) && number(v[4],50,&a->history[j].xp) &&
                    number(v[5],8,&a->history[j].size) && number(v[6],CUP_CUSTOM,&a->history[j].cup);
            }
            if (n!=14 || !linkup.records || strcmp(v[0],"MY_STATS") || !number(v[1],9999,&xp)) return false;
        } else if (n!=20 || !number(v[1],7,&i) || i!=linkup.records ||
                   !read_style(v+14,&linkup.pending[i].style) ||
                   !number(v[19],linkup.pending[i].style.earned,&linkup.pending[i].style.unlocked)) return false;
        Career *record=&linkup.pending[i];
        unsigned wins=0;
        for (int m=0;m<4;m++) {
            if (!number(v[2+m*2],100000000,&record->played[m]) ||
                !number(v[3+m*2],record->played[m],&record->wins[m])) return false;
            wins+=record->wins[m];
        }
        if (!number(v[10],UINT32_MAX,&record->miles100) ||
            !number(v[11],UINT32_MAX,&record->seconds) ||
            !number(v[13],wins,&record->best) ||
            !number(v[12],record->best,&record->streak)) return false;
        if (linkup.stats_only) {
            old->careers[0]=*record;
            old->players[0].xp=xp;
            old->players[0].level=1+xp/100;
            old->phase=NET_MY_STATS;
        } else linkup.records++;
        return true;
    }
    if (n==2 && !strcmp(v[0],"ERROR")) {
        if (old->resuming && (!strcmp(v[1],"WAIT") || !strcmp(v[1],"DUPLICATE")))
            old->retry=2;
        fail(!strcmp(v[1],"DESYNC") ? "Race went out of sync. No XP awarded." :
             !strcmp(v[1],"TRIAL_INVALID") ? "Run not ranked. The server could not verify your time." :
             !strcmp(v[1],"GHOST") ? "Ghost unavailable. Refresh the course rankings." :
             !strcmp(v[1],"KICKED") ? "The host removed you from this room." :
             !strcmp(v[1],"EXPIRED") ? "Your reserved seat expired. Rejoin with the room code." :
             !strcmp(v[1],"WAIT") ? "Waiting for the next round." :
             !strcmp(v[1],"CODE") ? "Code not found. Check the digits or ask if the match has started." :
             !strcmp(v[1],"FULL") ? "This private room is full." :
             !strcmp(v[1],"SLOW") ? "Too many attempts. Wait 30 seconds before trying another code." :
             !strcmp(v[1],"BUSY") ? "The server is full. Try again later." :
             !strcmp(v[1],"TEAM") ? "Choose another team and kart." :
             !strcmp(v[1],"DUPLICATE") ? "This profile is already connected." :
             !strcmp(v[1],"UPDATE") ? "Update the game to join this server." :
             !strcmp(v[1],"INTEGRITY") ? "Online play requires an unmodified GM4E01 game image." :
             !strcmp(v[1],"BANNED") ? "This online profile is banned from this server." :
             !strcmp(v[1],"INSTALL") ? "This game installation is banned from this server." :
             !strcmp(v[1],"TIMEOUT") ? "Match timed out. Please try again." :
             "Server ended the match.");
        return true;
    }
    if (old->trial.course) return trial_message(old,n,v);
    if (!strcmp(v[0],"QUEUE")) {
        unsigned track,players,position;
        if (n!=4 || !linkup.public_size || old->phase!=NET_CONNECT || linkup.records ||
            !number(v[1],battle_mode(old->mode) ? 6 : 16,&track) || !track ||
            !number(v[2],linkup.public_size,&players) ||
            !number(v[3],linkup.public_size,&position) || !position ||
            players+position>linkup.public_size) return false;
        old->waiting_track=track;
        old->waiting_players=players;
        old->queue_position=position;
        return true;
    }
    if (!strcmp(v[0],"PROBE")) {
        unsigned stamp;
        if (!linkup.room_confirmed || n!=2 || !number(v[1],UINT32_MAX,&stamp)) return false;
        enqueue("ECHO %u\n",stamp,0);
        return true;
    }
    if (!strcmp(v[0],"LOBBY")) {
        if (!linkup.room_confirmed || n<4 || n>18 || n%2 || linkup.lobby_count) return false;
        unsigned count=(n-2)/2;
        Lobby a={0};
        if (!number(v[1],(1u<<count)-1,&a.ready) || !(a.ready&1)) return false;
        for (unsigned i=0;i<count;i++) {
            if (!number(v[2+i*2],UINT32_MAX,&a.member[i]) || !a.member[i] ||
                !number(v[3+i*2],9999,&a.ping[i])) return false;
            for (unsigned j=0;j<i;j++) if (a.member[i]==a.member[j]) return false;
        }
        linkup.lobby=a;
        linkup.lobby_count=count;
        return true;
    }
    if (!strcmp(v[0],"RULES_BUSY") && n==1 && old->room && old->phase==NET_VOTE) {
        old->rule_error=1;
        return true;
    }
    if (!strcmp(v[0],"RULES")) {
        // The following STATE commits the rules, teams and scores together.
        RoomSeries a={0};
        RoomRules *r=&a.rules;
        unsigned fields=n;
        for (unsigned i=11;i<n;i++) if (!strcmp(v[i],"CUP")) { n=i; break; }
        if (!linkup.room_confirmed || linkup.rule_count || n<11 || n>18 ||
            !number(v[1],UINT32_MAX,&a.revision) || !a.revision ||
            !number(v[2],MODE_SHINE,&r->mode) || (r->mode!=MODE_VS && !battle_mode(r->mode)) ||
            !number(v[3],3,&r->engine) || !number(v[4],3,&r->items) ||
            (battle_mode(r->mode) && (r->engine!=1 || r->items)) ||
            !number(v[5],battle_mode(r->mode) ? 3 : 7,&r->cpus) ||
            !number(v[6],MAX_ROUNDS,&r->rounds) || !r->rounds ||
            !number(v[7],r->rounds,&a.round) || !a.round ||
            !number(v[8],(1u<<(n-10))-1,&linkup.mask) || !number(v[9],1,&a.practice)) return false;
        for (unsigned i=0;i<n-10;i++) if (!number(v[10+i],a.round,&a.wins[i])) return false;
        if (fields!=n && (fields!=n+4+(n-10) || !cup_record(&a,v+n+1,n-10))) return false;
        linkup.series=a;
        linkup.rule_count=n-10;
        return true;
    }
    if (!strcmp(v[0],"ROOM")) {
        unsigned mode;
        if (n!=3 || old->phase!=NET_CONNECT || !old->room || linkup.room_confirmed ||
            !valid_code(v[1]) || !number(v[2],MODE_SHINE,&mode) ||
            (mode!=MODE_VS && !battle_mode(mode)) ||
            // A friend may have opened a new room since the list loaded.
            (old->room==ROOM_JOIN && !linkup.jumping && strcmp(v[1],old->code)) ||
            (old->room==ROOM_CREATE && old->mode!=mode)) return false;
        strcpy(old->code,v[1]);
        old->mode=mode;
        old->size=battle_mode(mode) ? 4 : 8;
        linkup.room_confirmed=true;
        return true;
    }
    if (!strcmp(v[0],"BOT")) {
        unsigned tick,seat;
        if (n!=3 || (old->phase!=NET_LOAD && old->phase!=NET_RACE) ||
            !number(v[1],UINT32_MAX,&tick) || tick!=linkup.received ||
            !number(v[2],old->size-1,&seat) || seat==old->seat ||
            (old->cpu_mask & (1u<<seat))) return false;
        // This marker precedes the first affected FRAME on every socket.
        // Each guest switches at that tick, independent of queued inputs.
        linkup.cpu_tick[seat]=tick;
        old->cpu_mask|=1u<<seat;
        return true;
    }
    if (!strcmp(v[0],"FRAME")) {
        unsigned tick;
        if (old->phase!=NET_RACE || n!=old->size+2 || !number(v[1],UINT32_MAX,&tick) ||
            tick!=linkup.received) return false;
        if (!linkup.finished && tick-linkup.consumed>=HISTORY) {
            fail("This console fell too far behind the race.");
            return true;
        }
        for (unsigned i=0;i<old->size;i++) {
            unsigned packed;
            if (!number(v[2+i],65535,&packed)) return false;
            if (!linkup.finished) linkup.frames[tick%HISTORY][i]=(uint16_t)(packed & 0xff7f);
        }
        linkup.received++;
        return true;
    }
    if (old->room && !linkup.room_confirmed) return false;
    OnlineView s={.mode=old->mode,.room=old->room};
    if (s.room) {
        if (!linkup.rule_count) return false;
        memcpy(s.code,old->code,sizeof s.code);
        s.series=linkup.series;
        s.mode=s.series.rules.mode;
        s.cpu_mask=linkup.mask;
    }
    const unsigned battle=battle_mode(s.mode);
    const unsigned maps=battle ? 6 : 16;
    if (strcmp(v[0],"STATE") || n<19 || !number(v[1],5,&s.phase) || !s.phase ||
        !number(v[2],121,&s.seconds) || !number(v[3],7,&s.seat) ||
        !number(v[4],8,&s.size) || s.size<2 || !number(v[5],s.size,&s.count) ||
        s.seat>=s.count || n!=12+7*s.count+battle || !number(v[6],maps,&s.track) ||
        !number(v[7],UINT32_MAX,&s.seed)) return false;
    if (battle) {
        unsigned mode;
        if (!number(v[n-1],MODE_SHINE,&mode) || mode!=s.mode) return false;
    }
    const bool returning=(old->room || linkup.public_size) && old->phase==NET_RESULTS && s.phase==NET_VOTE;
    const bool edited=s.room && old->phase==NET_VOTE && s.phase==NET_VOTE &&
                      s.series.revision>old->series.revision;
    const bool changing=edited && old->mode!=s.mode;
    const bool schedule=edited && (s.series.rules.cup || old->series.rules.cup);
    const bool launching=s.room && old->phase==NET_VOTE && s.phase==NET_LOAD;
    if (s.room) {
        const unsigned capacity=battle ? 4 : 8;
        if (s.phase==NET_VOTE) {
            if (linkup.lobby_count!=s.count) return false;
            s.lobby=linkup.lobby;
            linkup.lobby_count=0;
        } else if (linkup.lobby_count) return false;
        const RoomRules *rules=&s.series.rules;
        if (!edited && old->phase!=NET_CONNECT &&
            (rules->cup!=old->series.rules.cup ||
             (rules->cup && (!returning || s.series.round>1) &&
              memcmp(rules->tracks,old->series.rules.tracks,sizeof rules->tracks)))) return false;
        if (rules->cup) {
            unsigned next=rules->tracks[s.series.round-1];
            if ((s.phase==NET_RESULTS)!=(s.series.places[0]!=0) ||
                (s.phase==NET_RESULTS && (old->winner>=s.count || s.series.places[old->winner]!=1)) ||
                (s.phase>=NET_LOAD && s.track!=next)) return false;
        }
        if (linkup.rule_count!=s.count || s.size>capacity || (s.cpu_mask&(1u<<s.seat)) ||
            (s.phase==NET_VOTE && (s.size!=capacity || s.cpu_mask || s.series.practice)) ||
            (!changing && s.mode!=old->mode) ||
            (!returning && !edited && old->phase!=NET_CONNECT &&
             (s.series.revision!=old->series.revision ||
              s.series.rules.engine!=old->series.rules.engine || s.series.rules.items!=old->series.rules.items ||
              s.series.rules.cpus!=old->series.rules.cpus || s.series.rules.rounds!=old->series.rules.rounds ||
              s.series.round!=old->series.round)) ||
            (!returning && !launching && s.cpu_mask!=old->cpu_mask)) return false;
        if (launching) {
            unsigned total=old->count+s.series.rules.cpus;
            if (total>capacity) total=capacity;
            if (s.count!=total || s.cpu_mask!=((1u<<total)-(1u<<old->count)) ||
                s.series.practice!=(old->count==1) || s.seat!=old->seat) return false;
        }
        if (!edited && s.phase==NET_VOTE) s.rule_error=old->rule_error;
        linkup.rule_count=0;
    }
    if (linkup.records) {
        if (linkup.records!=s.count || (!launching && s.phase!=NET_VOTE && s.phase!=NET_RESULTS)) return false;
        memcpy(s.careers,linkup.pending,sizeof(Career)*s.count);
        linkup.records=0;
    } else {
        if (s.count!=old->count || returning ||
            (s.phase==NET_RESULTS && old->phase!=NET_RESULTS)) return false;
        memcpy(s.careers,old->careers,sizeof s.careers);
    }
    if (returning && (s.size!=(s.room ? (battle ? 4u : 8u) : linkup.public_size) ||
                      s.seconds>(s.room || s.count<2 ? 0u : 60u))) return false;
    unsigned ballot=0;
    for (unsigned i=0;i<4;i++) {
        if (!number(v[8+i],maps,&s.choices[i]) || !s.choices[i]) return false;
        if (s.series.rules.cup) {
            if (s.choices[i]!=s.series.rules.tracks[s.series.round-1]) return false;
        } else if ((ballot&(1u<<s.choices[i])) ||
            (!schedule && (returning ? old->track==s.choices[i] :
             !changing && old->phase!=NET_CONNECT && old->choices[i]!=s.choices[i]))) return false;
        ballot|=1u<<s.choices[i];
    }
    if (s.phase==NET_VOTE ? s.track || s.seed : !(ballot&(1u<<s.track))) return false;
    if (s.phase<NET_VOTE || (s.phase!=NET_VOTE && s.count!=s.size) ||
        (!returning && !changing && !launching && s.size!=old->size && !(old->phase==NET_VOTE && s.phase==NET_LOAD &&
                                s.size==old->count && s.size<old->size)) ||
        (s.phase>=NET_LOAD && (!s.track || !s.seed)) ||
        (!returning && (old->phase==NET_CONNECT ? s.phase>NET_VOTE :
         s.phase<old->phase || s.phase>old->phase+1)) ||
        (old->phase>=NET_VOTE && old->phase<=NET_RACE && s.phase!=NET_VOTE &&
         old->seat!=s.seat) ||
        (old->phase>=NET_LOAD && old->phase<=NET_RACE &&
         (old->track!=s.track || old->seed!=s.seed)) ||
        (s.phase==NET_RACE && !linkup.ready) ||
        (s.phase==NET_RESULTS && !linkup.finished)) return false;
    for (unsigned i=0;i<s.count;i++) {
        Racer *p=s.players+i;
        char **r=v+12+7*i;
        if (!decode_name(r[0],p->name) || !number(r[1],100,&p->level) ||
            !number(r[2],9999,&p->xp) || p->level!=1+p->xp/100 ||
            !number(r[3],4,&p->vote) ||
            !number(r[4],DRIVER_COUNT,&p->team.front) ||
            !number(r[5],DRIVER_COUNT,&p->team.rear) ||
            !number(r[6],KART_COUNT-1,&p->team.kart) || !valid_team(p->team)) return false;
        // Seats can move during voting. Once locked, even a CPU replacement
        // must keep that kart and its drivers on every console.
        // Two quick changes are answered in turn, so follow each reply.
        if (i==s.seat && linkup.changing_team && s.phase==NET_VOTE) {
            linkup.selected=p->team;
            if (same_team(p->team,linkup.requested)) linkup.changing_team=false;
        }
        if ((i==s.seat && !same_team(p->team,linkup.selected)) ||
            (old->phase>=NET_LOAD && old->phase<=NET_RACE &&
             !same_team(p->team,old->players[i].team))) return false;
        if (i==s.seat && strcmp(p->name,old->players[old->seat].name)) return false;
        if ((returning || changing || s.series.rules.cup) && p->vote) return false;
    }
    if (returning) {
        // Only the transport, confirmed room and selected team survive.
        // The new game starts with frame zero and a fresh CPU handoff map.
        linkup.ready=linkup.finished=false;
        linkup.sent=linkup.received=linkup.consumed=linkup.length=0;
        linkup.reserve=linkup.last_starved=linkup.trim_us=0;
        linkup.x=linkup.z=linkup.rank=0;
        linkup.sampled=false;
        memset(linkup.cpu_tick,0,sizeof linkup.cpu_tick);
        memset(linkup.frames,0,sizeof linkup.frames);
        cpus=0;
    } else {
        s.winner=old->winner;
        if (!s.room) s.cpu_mask=old->cpu_mask;
    }
    if (s.phase==NET_RACE) s.finish_seconds=old->finish_seconds;
    if (s.phase==NET_RACE || s.phase==NET_RESULTS) {
        memcpy(s.scores,old->scores,sizeof s.scores);
        s.scores_ready=old->scores_ready;
        s.holder=old->holder;
        s.target=old->target;
    }
    *old=s;
    ports=(s.phase==NET_LOAD || s.phase==NET_RACE) ? s.size : 0;
    return true;
}

static int dial(const struct sockaddr_in *address,const _Atomic bool *stop) {
    int fd=-1;
#ifdef SOCK_NONBLOCK
    fd=socket(AF_INET,SOCK_STREAM|SOCK_NONBLOCK,0);
#endif
    if (fd<0) {
        fd=socket(AF_INET,SOCK_STREAM,0);
        if (fd<0) return -1;
        struct timeval t={.tv_sec=3};
        if (setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&t,sizeof t) ||
            setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&t,sizeof t)) goto bad;
    }
    int yes=1;
    setsockopt(fd,IPPROTO_TCP,TCP_NODELAY,&yes,sizeof yes);
    if (connect(fd,(const struct sockaddr *)address,sizeof *address)) {
        struct pollfd p={fd,POLLOUT,0};
        int err=0;
        socklen_t len=sizeof err;
        if (errno!=EINPROGRESS) goto bad;
        uint64_t deadline=millis()+3500;
        while (!*stop && millis()<deadline) {
            int n=poll(&p,1,50);
            if (n>0) break;
            if (n<0 && errno!=EINTR) goto bad;
        }
        if (*stop || !(p.revents&POLLOUT) ||
            getsockopt(fd,SOL_SOCKET,SO_ERROR,&err,&len) || err) goto bad;
    }
    return fd;
bad:
    close(fd);
    return -1;
}

/* Menu-only lookup. A separate socket avoids reserving a place in a lobby
 * or stalling controller input while waiting for DNS and TLS. */
static struct {
    pthread_t thread;
    _Atomic bool stop,done;
    bool active;
    unsigned port,secure,last_lobby;
    char host[128];
    int value,result;
    uint64_t next;
} count_query;

static bool lan_count(char *reply,size_t capacity) {
    struct sockaddr_in addr={.sin_family=AF_INET,.sin_port=htons(count_query.port)};
    if (inet_pton(AF_INET,count_query.host,&addr.sin_addr)!=1) return false;
    int fd=dial(&addr,&count_query.stop);
    if (fd<0) return false;
    bool ok=false;
    size_t used=0;
    uint64_t deadline=millis()+2500;
    if (send(fd,"COUNT\n",6,MSG_NOSIGNAL)==6) {
        while (!count_query.stop && millis()<deadline && used<capacity-1) {
            struct pollfd p={fd,POLLIN,0};
            int rc=poll(&p,1,50);
            if (!rc || (rc<0 && errno==EINTR)) continue;
            if (rc<0 || !(p.revents&POLLIN)) break;
            ssize_t n=recv(fd,reply+used,capacity-1-used,0);
            if (n<=0) break;
            used+=(size_t)n;
            if (reply[used-1]=='\n') { reply[used]=0; ok=true; break; }
        }
    }
    close(fd);
    return ok;
}

static void *count_worker(void *unused) {
    (void)unused;
    char reply[32]={0};
    bool ok=false;
#ifdef MKDD_WSS
    if (count_query.secure)
        ok=https_population(count_query.host,count_query.port,reply,sizeof reply,&count_query.stop);
#endif
    if (!count_query.secure) ok=lan_count(reply,sizeof reply);
    count_query.result=-2;
    if (ok && !strncmp(reply,"ONLINE ",7)) {
        char *end=strchr(reply+7,'\n');
        unsigned value;
        if (end && !end[1]) {
            *end=0;
            if (number(reply+7,128,&value)) count_query.result=(int)value;
        }
    }
    count_query.done=true;
    return NULL;
}

int net_population(const NetProfile *profile,uint64_t now,unsigned lobby_size) {
    if (count_query.active && count_query.done) {
        pthread_join(count_query.thread,NULL);
        count_query.active=false;
        count_query.value=count_query.result;
    }
    // Coalesce near-simultaneous joins, but don't leave the server total
    // stale for a full polling interval after the room changes size.
    if (lobby_size && lobby_size!=count_query.last_lobby)
        count_query.next=now+200000;
    count_query.last_lobby=lobby_size;
    if (!count_query.active && now>=count_query.next) {
        if (!count_query.next) count_query.value=-1;
        count_query.next=now+8000000;
        count_query.port=profile->port;
        count_query.secure=profile->secure;
        snprintf(count_query.host,sizeof count_query.host,"%s",profile->host);
        count_query.stop=count_query.done=false;
        count_query.active=pthread_create(&count_query.thread,NULL,count_worker,NULL)==0;
        if (!count_query.active) count_query.value=-2;
    }
    if (count_query.value>=0 && count_query.value<(int)lobby_size) return -1;
    return count_query.value;
}

void net_population_stop(void) {
    if (count_query.active) {
        count_query.stop=true;
        pthread_join(count_query.thread,NULL);
        count_query.active=false;
    }
    count_query.next=count_query.last_lobby=0;
    count_query.value=-1;
}

static void *worker(void *unused) {
    (void)unused;
#ifdef MKDD_WSS
    RaceWS *ws=NULL;
#ifdef MKDD_GUEST
    if (linkup.reviewed) {
        char digest[65];
        if (!disc_path || !online_manifest(disc_path,digest,&cancelled)) {
            net_fail("Could not verify the game data. Check your disc image.");
            return NULL;
        }
        // The worker owns the greeting until the first send. No game
        // files or paths leave the console.
        size_t space=sizeof linkup.sends-linkup.length;
        int n=snprintf(linkup.sends+linkup.length,space,"DATA %s%s%s\n",digest,linkup.invite,
                       linkup.view.trial.course ? "" : *linkup.invite ? " STATS RULES CUPS L A" : " STATS A NEXT");
        if (n<0 || (size_t)n>=space) { net_fail("Could not verify the game data."); return NULL; }
        linkup.length+=(unsigned)n;
    }
#endif
    if (*linkup.hostname && !race_resolve(linkup.hostname,&linkup.address.sin_addr,&cancelled)) {
        interrupted("Race server name could not be resolved.");
        return NULL;
    }
#endif
    int fd=dial(&linkup.address,&cancelled);
    if (fd<0) {
        interrupted("Cannot reach the race server. Check your connection.");
        return NULL;
    }
#ifdef MKDD_WSS
    if (*linkup.hostname) {
        const char *error=NULL;
        ws=ws_open(fd,linkup.hostname,ntohs(linkup.address.sin_port),&cancelled,&error);
        if (!ws) {
            close(fd);
            interrupted(error);
            return NULL;
        }
    }
#endif
    uint64_t last=millis(),ping=last;
    char input[512],output[1024];
    unsigned used=0,pos=0,end=0;
    bool sending_leave=false;
    for (;;) {
        uint64_t now=millis();
        if (now-last>6000) break;
        pthread_mutex_lock(&lock);
        bool active=live(),race=linkup.view.phase==NET_RACE;
        if (active && pos==end) {
            if (sending_leave) active=false;
            else if (leaving) {
                enqueue("LEAVE\n",0,0);
                sending_leave=true;
            }
            if (!linkup.length && now-ping>=2000) enqueue("PING\n",0,0);
            if (linkup.length) {
                memcpy(output,linkup.sends,linkup.length);
                end=linkup.length;
                pos=linkup.length=0;
                ping=now;
            }
        }
        pthread_mutex_unlock(&lock);
        if (!active) break;
        bool buffered=false;
#ifdef MKDD_WSS
        if (ws && pos<end) {
            if (!ws_send(ws,output+pos,end-pos)) break;
            pos=end;
        }
        buffered=ws && ws_pending(ws);
#endif
        struct pollfd p={fd,POLLIN|(end>pos ? POLLOUT : 0),buffered ? POLLIN : 0};
        int rc=buffered ? 1 : poll(&p,1,race ? 2 : 15);
        if (!rc || (rc<0 && errno==EINTR)) continue;
        if (rc<0 || (p.revents&(POLLERR|POLLNVAL))) break;
        if (p.revents&POLLOUT) {
            ssize_t n=send(fd,output+pos,end-pos,MSG_NOSIGNAL);
            if (n>0) pos+=(unsigned)n;
            else if (!n || (errno!=EAGAIN && errno!=EINTR)) break;
        }
        if (p.revents&(POLLIN|POLLHUP)) {
            char buf[1024];
            ssize_t n;
#ifdef MKDD_WSS
            if (ws) {
                n=ws_read(ws,buf,sizeof buf);
                if (!n) continue;
            } else
#endif
            {
                n=recv(fd,buf,sizeof buf,0);
                if (n<0 && (errno==EAGAIN || errno==EINTR)) continue;
            }
            if (n<=0) break;
            pthread_mutex_lock(&lock);
            for (ssize_t i=0;i<n && live();i++) {
                if (buf[i]=='\n') {
                    input[used]=0;
                    if (!message(input)) fail("Invalid server message. Match ended.");
                    used=0;
                    last=millis();
                } else if (buf[i]<32 || buf[i]>126 || used==sizeof input-1) {
                    fail("Invalid server message. Match ended.");
                } else input[used++]=buf[i];
            }
            pthread_mutex_unlock(&lock);
        }
    }
#ifdef MKDD_WSS
    ws_free(ws);
#endif
    close(fd);
    interrupted("Lost the race server. Match ended.");
    return NULL;
}

void net_close(void) {
    cancelled=true;
    pthread_mutex_lock(&lock);
    linkup.view.phase=NET_OFF;
    ports=0;
    cpus=0;
    pthread_mutex_unlock(&lock);
    if (started) pthread_join(thread,NULL);
    leaving=false;
    started=false;
}

static int open_connection(const NetProfile *p,unsigned size,bool stats_only,const Leaderboard *board,
                           const TrialView *times) {
    net_close();
#ifdef MKDD_GUEST
    if (!mods_online_safe()) return 0;
#endif
    const unsigned mode=p->mode ? p->mode : MODE_VS;
    if (!p->port || p->port>65535 || strlen(p->key)!=32 || strspn(p->key,hex_digits)!=32) return 0;
    if (!stats_only) {
        if (p->course && (p->course>16 || p->room || mode!=MODE_VS)) return 0;
        if (p->room>ROOM_JOIN || (p->room==ROOM_JOIN && !valid_code(p->code))) return 0;
        if (p->room && size!=(battle_mode(mode) ? 4u : 8u)) return 0;
        if (mode!=MODE_VS && (!battle_mode(mode) || size!=4)) return 0;
        if (!valid_team(p->team) || size<2 || size>8 || !net_valid_name(p->name)) return 0;
    }
    pthread_mutex_lock(&lock);
    memset(&linkup,0,sizeof linkup);
    linkup.address.sin_family=AF_INET;
    linkup.address.sin_port=htons(p->port);
    bool valid=false;
    if (p->secure) {
#ifdef MKDD_WSS
        size_t n=strnlen(p->host,sizeof p->host);
        if (n && n<sizeof p->host && strspn(p->host,
            "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-")==n) {
            memcpy(linkup.hostname,p->host,n+1);
            valid=true;
        }
#endif
    } else valid=inet_pton(AF_INET,p->host,&linkup.address.sin_addr)==1 && linkup.address.sin_addr.s_addr;
    if (valid && p->people) {
        linkup.people=p->people;
        if (p->people==2) linkup.length=snprintf(linkup.sends,sizeof linkup.sends,"HERE %s\n",p->key);
        else {
            char name[RACER_NAME_MAX*2+1]={0};
            for (unsigned i=0;p->name[i] && i<RACER_NAME_MAX;i++)
                snprintf(name+2*i,3,"%02x",(unsigned char)p->name[i]);
            linkup.length=snprintf(linkup.sends,sizeof linkup.sends,"PEOPLE %s %s %u %u %u %u\n",
                                   p->key,name,p->tab,p->page,p->op,p->target);
        }
    } else if (valid && times) {
        linkup.times_only=true;
        linkup.view.trial=(TrialView){.course=times->course,.page=times->page,.by_lap=times->by_lap};
        linkup.length=snprintf(linkup.sends,sizeof linkup.sends,"TIMES %s %u %u %u\n",
                               p->key,times->course,times->by_lap,times->page);
    } else if (valid && board) {
        linkup.board_only=true;
        linkup.view.board=(Leaderboard){.page=board->page,.metric=board->metric,.weekly=board->weekly};
        linkup.length=snprintf(linkup.sends,sizeof linkup.sends,"BOARD %s %u %u %u\n",
                               p->key,board->metric,board->weekly,board->page);
    } else if (valid && stats_only) {
        linkup.stats_only=true;
        char edit[64]="";
        if (p->change==1) snprintf(edit,sizeof edit," EQUIP %u %u %u",p->style.color,p->style.badge,p->style.title);
        if (p->change==2) snprintf(edit,sizeof edit," PRESTIGE %u",p->style.prestige);
        linkup.length=snprintf(linkup.sends,sizeof linkup.sends,"PROFILE %s%s\n",p->key,edit);
    } else if (valid) {
        linkup.view.room=p->room;
        linkup.view.resuming=p->resume;
        if (p->course) {
            linkup.view.trial=(TrialView){.course=p->course,.target=p->ghost,
                                          .laps=p->course==3 ? 7 : p->course==13 ? 2 : 3};
            snprintf(linkup.invite,sizeof linkup.invite," TT %u %u",p->course,p->ghost);
        }
        if (p->room==ROOM_CREATE) strcpy(linkup.invite,p->create_gp ? " HOSTGP" : " HOST");
        if (p->room==ROOM_JOIN) {
            strcpy(linkup.view.code,p->code);
            linkup.jumping=p->friend_code && !p->resume;
            if (linkup.jumping)
                snprintf(linkup.invite,sizeof linkup.invite," JUMP %08u",p->friend_code);
            else snprintf(linkup.invite,sizeof linkup.invite," %s %s",p->resume ? "BACK" : "JOIN",p->code);
        }
        char encoded[2*RACER_NAME_MAX+1]={0};
        for (unsigned i=0;p->name[i];i++) {
            unsigned char ch=p->name[i];
            encoded[2*i]=hex_digits[ch>>4];
            encoded[2*i+1]=hex_digits[ch&15];
        }
        // Secure game clients include a separate installation identity
        // and game-data check. Keep the local developer relay usable.
#if defined(MKDD_GUEST) && defined(MKDD_WSS)
        if (p->secure) {
            linkup.reviewed=true;
            if (strlen(p->installation)!=32 || strspn(p->installation,hex_digits)!=32) {
                pthread_mutex_unlock(&lock);
                return 0;
            }
            linkup.length=snprintf(linkup.sends,sizeof linkup.sends,
                                   "HELLO 8 %s %s %u %u %u %u %u %s\n",p->key,encoded,size,
                                   p->team.front,p->team.rear,p->team.kart,mode,p->installation);
        } else
#endif
        linkup.length=snprintf(linkup.sends,sizeof linkup.sends,
                               "HELLO 7 %s %s %u %u %u %u %u%s%s\n",p->key,encoded,size,
                               p->team.front,p->team.rear,p->team.kart,mode,linkup.invite,
                               p->course ? "" : p->room ? " STATS RULES CUPS L A" : " STATS A NEXT");
        if (!p->course && !p->room) linkup.public_size=size;
        linkup.view.mode=mode;
        linkup.selected=p->team;
        linkup.view.players[0].team=p->team;
        linkup.view.size=size;
        strcpy(linkup.view.players[0].name,p->name);
    }
    if (valid) {
        cancelled=false;
        linkup.view.phase=NET_CONNECT;
        started=pthread_create(&thread,NULL,worker,NULL)==0;
        if (!started) linkup.view.phase=NET_OFF;
    }
    pthread_mutex_unlock(&lock);
    return started;
}

int net_open(const NetProfile *p,unsigned size) {
    return open_connection(p,size,false,NULL,NULL);
}

int net_my_stats(const NetProfile *p) {
    return open_connection(p,0,true,NULL,NULL);
}

int net_people(const NetProfile *profile,unsigned tab,unsigned page,unsigned op,unsigned target) {
    NetProfile p=*profile;
    p.people=1;
    p.tab=tab; p.page=page; p.op=op; p.target=target;
    return net_valid_name(p.name) && open_connection(&p,0,true,NULL,NULL);
}

void net_here(const NetProfile *profile) {
    NetProfile p=*profile;
    p.people=2;
    open_connection(&p,0,true,NULL,NULL);
}

int net_board(const NetProfile *p,const Leaderboard *request) {
    return request && request->metric<BOARD_METRICS && request->weekly<2 &&
           request->page<=1000000 && open_connection(p,0,true,request,NULL);
}

int net_times(const NetProfile *p,const TrialView *t) {
    return t && t->course && t->course<=16 && t->page<=1000000 && t->by_lap<=1 &&
           open_connection(p,0,true,NULL,t);
}

void net_poll(OnlineView *view) {
    pthread_mutex_lock(&lock);
    unsigned cursor=view->phase==linkup.view.phase ? view->cursor : 0;
    unsigned focus=view->focus,show=view->show_stats;
    if (view->phase==NET_VOTE && linkup.view.phase==NET_VOTE &&
        view->series.revision==linkup.view.series.revision) {
        linkup.view.editing=view->editing;
        linkup.view.rule_cursor=view->rule_cursor;
        linkup.view.course_cursor=view->course_cursor;
        linkup.view.draft=view->draft;
        linkup.view.rule_error|=view->rule_error;
        linkup.view.menu=view->menu;
    }
    if (view->mode!=linkup.view.mode || view->series.revision!=linkup.view.series.revision) cursor=focus=0;
    if (view->phase!=NET_VOTE || linkup.view.phase!=NET_VOTE || !focus ||
        focus>linkup.view.count || focus>view->count ||
        view->lobby.member[focus-1]!=linkup.view.lobby.member[focus-1] ||
        strcmp(view->players[focus-1].name,linkup.view.players[focus-1].name) ||
        !same_team(view->players[focus-1].team,linkup.view.players[focus-1].team)) focus=0;
    *view=linkup.view;
    linkup.displayed_revision=view->series.revision;
    linkup.view.rule_error=0;
    view->cursor=cursor;
    view->focus=focus;
    if (!focus || view->seat || focus==1) view->menu.control=0;
    view->show_stats=focus && show;
    view->match_tick=linkup.consumed;
    pthread_mutex_unlock(&lock);
}

void net_vote(unsigned track) {
    pthread_mutex_lock(&lock);
    if (linkup.view.phase==NET_VOTE && !linkup.view.series.rules.cup && track>=1 && track<=4 &&
        linkup.displayed_revision==linkup.view.series.revision)
        enqueue(linkup.view.room ? "VOTE %u %u\n" : "VOTE %u\n",track,linkup.view.series.revision);
    pthread_mutex_unlock(&lock);
}

void net_start_room(void) {
    pthread_mutex_lock(&lock);
    const OnlineView *v=&linkup.view;
    if (v->phase==NET_VOTE && v->room && !v->seat && v->series.revision==linkup.displayed_revision &&
        (v->count>=2 || v->series.rules.cpus) && v->lobby.ready==(1u<<v->count)-1)
        enqueue("START %u\n",v->series.revision,0);
    pthread_mutex_unlock(&lock);
}

void net_prepare(unsigned revision,int ready) {
    pthread_mutex_lock(&lock);
    if (linkup.view.phase==NET_VOTE && linkup.view.room && linkup.view.seat)
        enqueue("PREP %u %u\n",revision,!!ready);
    pthread_mutex_unlock(&lock);
}

void net_manage(unsigned revision,unsigned member,int kick) {
    pthread_mutex_lock(&lock);
    if (linkup.view.phase==NET_VOTE && linkup.view.room && !linkup.view.seat)
        enqueue(kick ? "KICK %u %u\n" : "TRANSFER %u %u\n",revision,member);
    pthread_mutex_unlock(&lock);
}

void net_team(unsigned revision,RaceTeam team) {
    pthread_mutex_lock(&lock);
    OnlineView *v=&linkup.view;
    if (v->phase==NET_VOTE && v->room && revision==v->series.revision && valid_team(team)) {
        size_t space=sizeof linkup.sends-linkup.length;
        int n=snprintf(linkup.sends+linkup.length,space,"TEAM %u %u %u %u\n",
                       revision,team.front,team.rear,team.kart);
        if (n<0 || (size_t)n>=space) fail("Unable to change teams.");
        else {
            linkup.length+=(unsigned)n;
            linkup.changing_team=true;
            linkup.requested=team;
        }
    }
    pthread_mutex_unlock(&lock);
}

void net_leave(void) {
    pthread_mutex_lock(&lock);
    if (linkup.room_confirmed && live()) leaving=true;
    pthread_mutex_unlock(&lock);
    // Give a deliberate leave time to reach the relay before closing.
    for (int i=0;i<15 && leaving;i++) {
        struct timespec t={0,3000000};
        nanosleep(&t,NULL);
    }
}

void net_set_rules(const RoomRules *r,unsigned revision) {
    if (r->cup>CUP_CUSTOM || r->rounds>MAX_ROUNDS) return;
    char extra[64]={0};
    if (r->cup) {
        unsigned len=2;
        extra[0]=' ';
        extra[1]='0'+r->cup;
        if (r->cup==CUP_CUSTOM) for (unsigned i=0;i<r->rounds;i++) {
            if (!r->tracks[i] || r->tracks[i]>16) return;
            len+=snprintf(extra+len,sizeof extra-len," %u",r->tracks[i]);
        }
    }
    pthread_mutex_lock(&lock);
    const OnlineView *v=&linkup.view;
    if (v->phase==NET_VOTE && v->room && !v->seat && revision==v->series.revision) {
        size_t space=sizeof linkup.sends-linkup.length;
        int n=snprintf(linkup.sends+linkup.length,space,"SET %u %u %u %u %u %u%s\n",
                       revision,r->mode,r->engine,r->items,r->cpus,r->rounds,extra);
        if (n<0 || (size_t)n>=space) fail("Could not send room settings.");
        else linkup.length+=(unsigned)n;
    }
    pthread_mutex_unlock(&lock);
}

int net_plan(NetPlan *plan) {
    if (!ports) return 0;
    pthread_mutex_lock(&lock);
    OnlineView *v=&linkup.view;
    bool loading=v->phase==NET_LOAD;
    if (loading) {
        *plan=(NetPlan){.size=v->size,.track=v->track,.seed=v->seed,.seat=v->seat,
                        .mode=v->mode,.private_room=v->room!=ROOM_PUBLIC,
                        .engine=v->room ? v->series.rules.engine : 1,.items=v->series.rules.items};
        for (unsigned i=0;i<v->size;i++) plan->teams[i]=v->players[i].team;
    }
    pthread_mutex_unlock(&lock);
    return loading;
}

// Only the guest thread waits, at the grid or when its input buffer runs dry.
// The display thread remains available for disconnect and timeout messages.
static bool await_frame(bool grid,unsigned needed) {
    uint64_t until=millis()+(grid ? 10000 : 3000);
    while ((grid && linkup.view.phase==NET_LOAD) ||
           (!grid && linkup.view.phase==NET_RACE && linkup.received-linkup.consumed<needed)) {
        if (millis()>=until) {
            if (linkup.room_confirmed) linkup.view.retry=1;
            fail("Timed out waiting for the other racers.");
            return false;
        }
        pthread_mutex_unlock(&lock);
        struct timespec t={0,500000};
        nanosleep(&t,NULL);
        pthread_mutex_lock(&lock);
    }
    return linkup.view.phase==NET_RACE;
}

int net_grid(void) {
    pthread_mutex_lock(&lock);
    bool ready=false;
    if (linkup.view.phase==NET_LOAD && !linkup.ready) {
        linkup.ready=true;
        enqueue("READY\n",0,0);
        ready=await_frame(true,0);
        linkup.reserve=1;
        if (ready && !linkup.view.trial.course)
            for (int i=0;i<2;i++) enqueue("PAD %u 0\n",linkup.sent++,0);
    }
    pthread_mutex_unlock(&lock);
    return ready;
}

int net_trial_ghost(TrialGhost *ghost) {
    pthread_mutex_lock(&lock);
    bool ok=linkup.view.phase==NET_LOAD && linkup.view.trial.course;
    if (ok) *ghost=linkup.ghost;
    pthread_mutex_unlock(&lock);
    return ok;
}

void net_trial_sample(unsigned frame,unsigned ms,int progress,int x,int z,int lap,
                      unsigned split,const uint8_t *pads,unsigned count,int final) {
    pthread_mutex_lock(&lock);
    OnlineView *s=&linkup.view;
    if (s->phase==NET_RACE && s->trial.course && !linkup.finished && count && count<=12) {
        char data[49];
        for (unsigned i=0;i<2*count;i++) {
            data[2*i]=hex_digits[pads[i]>>4];
            data[2*i+1]=hex_digits[pads[i]&15];
        }
        data[4*count]=0;
        size_t space=sizeof linkup.sends-linkup.length;
        int n=snprintf(linkup.sends+linkup.length,space,"%s %u %u %d %d %d %d %u %s\n",
                       final ? "ENDRUN" : "SEG",frame,ms,progress,x,z,lap,split,data);
        if (n<0 || (size_t)n>=space) fail("Trial connection stalled. Run not ranked.");
        else {
            linkup.length+=(unsigned)n;
            linkup.consumed=frame;
            linkup.finished=final;
            s->trial.elapsed=ms;
            s->trial.current_lap=lap<0 ? 0 : (unsigned)lap;
        }
    }
    pthread_mutex_unlock(&lock);
}

unsigned net_trim_us(void) {
    pthread_mutex_lock(&lock);
    unsigned trim=linkup.trim_us;
    pthread_mutex_unlock(&lock);
    return trim;
}

int net_input(uint16_t local,uint16_t frame[8]) {
    pthread_mutex_lock(&lock);
    if (linkup.view.phase==NET_RACE) enqueue("PAD %u %u\n",linkup.sent++,local);
    // Bank a spare frame on entry. If the queue drains, refill with a
    // little more protection against jitter. Ease back after two calm seconds.
    bool empty=linkup.received==linkup.consumed;
    unsigned calm=linkup.consumed-linkup.last_starved;
    if (empty && linkup.consumed) {
        if (calm>=15 && linkup.reserve<MAX_RESERVE) ++linkup.reserve;
        linkup.last_starved=linkup.consumed;
    } else if (calm>=120 && linkup.reserve>1) {
        --linkup.reserve;
        linkup.last_starved=linkup.consumed;
    }
    bool ok=await_frame(false,empty || !linkup.consumed ? 1+linkup.reserve : 1);
    if (ok) {
        unsigned mask=linkup.view.cpu_mask;
        for (unsigned i=0;i<linkup.view.size;i++)
            if (linkup.cpu_tick[i]>linkup.consumed) mask&=~(1u<<i);
        cpus=mask;
        memcpy(frame,linkup.frames[linkup.consumed++%HISTORY],sizeof linkup.frames[0]);
        unsigned queued=linkup.received-linkup.consumed;
        linkup.trim_us=queued>linkup.reserve+4 ? 2000 :
                       queued>linkup.reserve+1 ? 750 : 0;
    }
    pthread_mutex_unlock(&lock);
    return ok;
}

void net_race_sample(int x,int z,unsigned rank) {
    pthread_mutex_lock(&lock);
    linkup.sampled=true;
    linkup.x=x;
    linkup.z=z;
    linkup.rank=rank;
    pthread_mutex_unlock(&lock);
}

void net_check(unsigned state) {
    pthread_mutex_lock(&lock);
    if (linkup.view.phase==NET_RACE) {
        if (linkup.reviewed || linkup.sampled) {
            size_t room=sizeof linkup.sends-linkup.length;
            int n=snprintf(linkup.sends+linkup.length,room,"SYNC %u %u %d %d %u\n",
                           linkup.consumed,state,linkup.x,linkup.z,linkup.rank);
            if (n<0 || (size_t)n>=room) fail("Server stopped reading. Race ended.");
            else linkup.length+=(unsigned)n;
        } else enqueue("SYNC %u %u\n",linkup.consumed,state);
    }
    pthread_mutex_unlock(&lock);
}

void net_countdown(unsigned seconds) {
    pthread_mutex_lock(&lock);
    if (linkup.view.phase==NET_RACE) linkup.view.finish_seconds=seconds;
    pthread_mutex_unlock(&lock);
}

void net_battle_scores(const unsigned *scores,unsigned target,int holder) {
    pthread_mutex_lock(&lock);
    OnlineView *v=&linkup.view;
    if (v->phase==NET_RACE && battle_mode(v->mode) && v->size<=4) {
        memcpy(v->scores,scores,v->size*sizeof *scores);
        v->target=target;
        v->holder=holder;
        v->scores_ready=1;
    }
    pthread_mutex_unlock(&lock);
}

void net_finish_race(unsigned winner,const unsigned places[8]) {
    pthread_mutex_lock(&lock);
    if (linkup.view.phase==NET_RACE && !linkup.finished && winner<linkup.view.size) {
        linkup.view.winner=winner;
        linkup.finished=true;
        if (linkup.view.series.rules.cup) {
            unsigned order=0;
            for (unsigned i=0;i<linkup.view.size;i++) {
                if (!places || !places[i] || places[i]>linkup.view.size) {
                    fail("Could not verify the cup finishing order.");
                    break;
                }
                order=order*10+places[i];
            }
            if (live()) enqueue("ORDER %u\n",order,0);
        } else enqueue("FINISH %u\n",winner,0);
    }
    pthread_mutex_unlock(&lock);
}

void net_finish(unsigned winner) { net_finish_race(winner,NULL); }
