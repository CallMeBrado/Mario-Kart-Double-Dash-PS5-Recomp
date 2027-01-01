/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "net_client.h"
#include "mods.h"
#include "race_endpoint.h"
#include "netplay.h"
#include "online_unlocks.h"
#include "../platform/orbis/Pad.h"
#include "random_bytes.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>

static OnlineView screen;
static OnlineView team_form;
static bool changing_team;
static uint64_t retry_at,retry_until;
static uint64_t social_refresh,menu_presence;
static NetProfile profile;
static unsigned previous;
static uint64_t touch,repeat;
static bool release,code_retry;
#ifdef MKDD_GUEST
static bool waiting_stock;
#endif
static char preference[608];
static char cup_path[640];
static OnlineUserReader read_user;
enum { NAME_AUTO, NAME_ALIAS, NAME_LOCAL };
static struct {
    int32_t owner;
    char alias[RACER_NAME_MAX+1];
    char local[RACER_NAME_MAX+1];
    char path[608];
    unsigned name_mode,level,xp;
    bool configured_alias;
} player;

const OnlineView *online_view(void) { return changing_team ? &team_form : &screen; }
void online_user_reader(OnlineUserReader reader) { read_user=reader; }

static void error(const char *message) {
    screen.phase=NET_ERROR;
    snprintf(screen.error,sizeof screen.error,"%s",message);
}

// Keep the original random key for XP. No platform ID is sent to the relay.
static bool identity(const char *data,int32_t user) {
    char path[600],temp[608];
    if (user<0 || user==0xff) return false;
    int n=snprintf(path,sizeof path,"%s/profiles/%08x/online.key",data,(unsigned)user);
    if (n<0 || n>=(int)sizeof path) return false;
    FILE *f=fopen(path,"rb");
    // The last two bytes are public nickname data, independent of the
    // private 16-byte key. Both survive name changes and game updates.
    uint8_t bytes[18];
    if (f) {
        bool valid=fread(bytes,1,sizeof bytes,f)==sizeof bytes && fgetc(f)==EOF && !ferror(f);
        fclose(f);
        if (!valid) return false;
    } else {
        if (errno!=ENOENT || !random_bytes(bytes,sizeof bytes)) return false;
        snprintf(temp,sizeof temp,"%s.tmp",path);
        f=fopen(temp,"wb");
        if (!f) return false;
        bool ok=fwrite(bytes,1,sizeof bytes,f)==sizeof bytes;
        if (fclose(f) || !ok || rename(temp,path)) {
            remove(temp);
            return false;
        }
        // Old XP is meaningless after profile recreation.
        remove(player.path);
    }
    for (int i=0;i<16;i++) snprintf(profile.key+i*2,3,"%02x",bytes[i]);
    if (!profile.name[0])
        snprintf(profile.name,sizeof profile.name,"Racer%02X%02X",bytes[16],bytes[17]);
    return true;
}

// Shared by the local players of this installation only. Never reuse
// the anonymous reporting ID, PS5 user IDs or any hardware identifiers.
static bool installation_key(const char *data) {
    char path[600],tmp[608];
    unsigned char id[16];
    int n=snprintf(path,sizeof path,"%s/online-install.key",data);
    if (n<0 || n>=(int)sizeof path) return false;
    FILE *f=fopen(path,"rb");
    if (f) {
        bool ok=fread(id,1,sizeof id,f)==sizeof id && fgetc(f)==EOF && !ferror(f);
        fclose(f);
        if (!ok) return false;
    } else {
        if (errno!=ENOENT || !random_bytes(id,sizeof id)) return false;
        snprintf(tmp,sizeof tmp,"%s.tmp",path);
        f=fopen(tmp,"wb");
        if (!f) return false;
        bool ok=fwrite(id,1,sizeof id,f)==sizeof id;
        if (fclose(f) || !ok || rename(tmp,path)) { remove(tmp); return false; }
    }
    for (unsigned i=0;i<16;i++) snprintf(profile.installation+2*i,3,"%02x",id[i]);
    return true;
}

static bool read_local_name(int32_t user) {
    char name[64]={0};
    if (read_user && !read_user(user,name)) return false;
    player.local[0]=0;
    // The port's font supports printable ASCII. Never expose a truncated
    // or partially decoded profile name. Fall back to the generated alias.
    if (net_valid_name(name)) strcpy(player.local,name);
    return true;
}

static void update_name(void) {
    screen.can_switch_name=player.local[0] && strcmp(player.local,player.alias)!=0;
    screen.use_alias=!player.local[0] || player.name_mode==NAME_ALIAS ||
                     (player.name_mode==NAME_AUTO && player.configured_alias);
    strcpy(profile.name,screen.use_alias ? player.alias : player.local);
    strcpy(screen.players[0].name,profile.name);
}

// A per-user preview of the last server-confirmed XP. The relay is
// authoritative. The cache contains neither the name nor the online key.
static void save_preview(void) {
    char tmp[620];
    snprintf(tmp,sizeof tmp,"%s.tmp",player.path);
    FILE *f=fopen(tmp,"wb");
    if (!f) return;
    int ok=fprintf(f,"%u %u %u %u %u %s\n",player.name_mode,player.level,player.xp,
                   profile.secure,profile.port,profile.host)>0;
    if (fclose(f) || !ok || rename(tmp,player.path)) remove(tmp);
}

static void load_preview(void) {
    FILE *f=fopen(player.path,"rb");
    if (!f) return;
    char host[128],extra;
    unsigned mode,level,xp,secure,port;
    if (fscanf(f,"%1u %3u %4u %1u %5u %127s %c",&mode,&level,&xp,&secure,&port,host,&extra)==6 &&
        mode<=NAME_LOCAL && xp<=9999 && (level==1+xp/100 || (!level && !xp))) {
        player.name_mode=mode;
        if (profile.secure==secure && profile.port==port && !strcmp(profile.host,host)) {
            screen.last_level=player.level=level;
            screen.last_xp=player.xp=xp;
        }
    }
    fclose(f);
}

static void cache_xp(const Racer *me) {
    if (me->level!=player.level || me->xp!=player.xp) {
        player.level=me->level;
        player.xp=me->xp;
        save_preview();
    }
}

static void save_team(RaceTeam t);
static void poll_profile(void) {
    net_poll(&screen);
    if (screen.phase==NET_VOTE) {
        retry_at=retry_until=0;
        profile.resume=0;
        if (screen.seat<screen.count && !same_team(screen.players[screen.seat].team,profile.team)) {
            profile.team=screen.players[screen.seat].team;
            save_team(profile.team);
        }
    } else changing_team=false;
    if (!screen.trial.course && (screen.phase==NET_VOTE || screen.phase==NET_RESULTS) && screen.seat<screen.count)
        cache_xp(&screen.players[screen.seat]);
}

static void my_stats(unsigned press) {
    // Keep the menu cursor, local team, name preference and unlocks intact.
    Racer *me=&screen.players[0];
    ProfileView *a=&screen.profile;
    unsigned change=0;
    if (press&ORBIS_PAD_BUTTON_CIRCLE) {
        if (a->confirm) { a->confirm=0; return; }
        net_close();
        screen.phase=NET_MODE;
        *a=(ProfileView){0};
        screen.error[0]=0;
        return;
    }
    if (screen.phase==NET_MY_STATS && me->level) {
        if (press&(ORBIS_PAD_BUTTON_R1|ORBIS_PAD_BUTTON_L1)) {
            a->tab=(a->tab+(press&ORBIS_PAD_BUTTON_R1 ? 1 : 4))%5;
            a->draft=screen.careers[0].style;
            a->confirm=a->notice=a->row=0;
            return;
        }
        if (a->tab==1) {
            if (!press) return;
            a->notice=0;
            if (a->confirm && !(press&ORBIS_PAD_BUTTON_CROSS)) { a->confirm=0; return; }
            if (press&(ORBIS_PAD_BUTTON_UP|ORBIS_PAD_BUTTON_DOWN))
                a->row=(a->row+(press&ORBIS_PAD_BUTTON_DOWN ? 1 : 3))%4;
            if (press&(ORBIS_PAD_BUTTON_LEFT|ORBIS_PAD_BUTTON_RIGHT)) {
                int next=!!(press&ORBIS_PAD_BUTTON_RIGHT);
                if (!a->row) a->draft.color=(a->draft.color+(next ? 1 : COLORS-1))%COLORS;
                else if (a->row<=2) {
                    unsigned *id=a->row==1 ? &a->draft.badge : &a->draft.title;
                    do *id=(*id+(next ? 1 : AWARDS))%(AWARDS+1);
                    while (*id && !(a->draft.earned&(1u<<*id)));
                }
            }
            if (!(press&ORBIS_PAD_BUTTON_CROSS)) return;
            if (a->row==3) {
                if (me->level<100 || a->draft.prestige>=99) return;
                if (!a->confirm) { a->confirm=1; return; }
                change=2;
            } else change=1;
        }
    }
    if (screen.phase==NET_MODE || me->level || screen.error[0]) {
        if (!(press&ORBIS_PAD_BUTTON_CROSS)) return;
        screen.phase=NET_MY_STATS;
        screen.error[0]=0;
        me->level=me->xp=0;
        screen.careers[0]=(Career){0};
        NetProfile request=profile;
        request.change=change;
        request.style=a->draft;
        a->notice=change;
        a->confirm=0;
        if (net_my_stats(&request)) return;
    } else {
        OnlineView reply={0};
        net_poll(&reply);
        if (reply.phase==NET_CONNECT) return;
        if (reply.phase==NET_MY_STATS) {
            reply.profile.tab=a->tab;
            reply.profile.row=a->row;
            reply.profile.notice=a->notice;
            *a=reply.profile;
            screen.careers[0]=reply.careers[0];
            a->draft=screen.careers[0].style;
            screen.last_level=me->level=reply.players[0].level;
            screen.last_xp=me->xp=reply.players[0].xp;
            cache_xp(me);
            return;
        }
    }
    strcpy(screen.error,"Could not load your stats. Check your connection and try again.");
}

static void rankings(unsigned press) {
    Leaderboard *b=&screen.board;
    if (press&ORBIS_PAD_BUTTON_CIRCLE) {
        net_close();
        screen.phase=NET_MODE;
        screen.error[0]=0;
        return;
    }
    if (screen.phase!=NET_BOARD) {
        screen.phase=NET_BOARD;
        *b=(Leaderboard){0};
    } else if (press&(ORBIS_PAD_BUTTON_LEFT|ORBIS_PAD_BUTTON_RIGHT)) {
        b->metric=(b->metric+(press&ORBIS_PAD_BUTTON_LEFT ? BOARD_METRICS-1 : 1))%BOARD_METRICS;
        b->page=0;
    } else if (press&ORBIS_PAD_BUTTON_SQUARE) {
        b->weekly^=1;
        b->page=0;
    } else if (b->ready && (press&ORBIS_PAD_BUTTON_UP) && b->page) b->page--;
    else if (b->ready && (press&ORBIS_PAD_BUTTON_DOWN) && (b->page+1)*BOARD_ROWS<b->total) b->page++;
    else if (!(press&ORBIS_PAD_BUTTON_CROSS)) {
        if (b->ready || screen.error[0]) return;
        OnlineView reply={0};
        net_poll(&reply);
        if (reply.phase==NET_CONNECT) return;
        if (reply.phase==NET_BOARD) *b=reply.board;
        else strcpy(screen.error,"Could not load rankings.");
        return;
    }
    b->ready=0;
    screen.error[0]=0;
    if (!net_board(&profile,b)) strcpy(screen.error,"Could not load rankings.");
}

static void changed_user(void) {
    online_stop();
    error("PS5 user changed. Relaunch the game with the profile you want to use.");
}

static void setup(const char *data,int32_t user) {
    char path[600],line[192];
    profile=(NetProfile){0};
    memset(&player,0,sizeof player);
    player.owner=user;
    if (!read_local_name(user)) { changed_user(); return; }
    snprintf(path,sizeof path,"%s/online-server.txt",data);
    FILE *f=fopen(path,"rb");
    bool valid=false;
    if (f) {
        size_t n=fread(line,1,sizeof line,f);
        valid=!ferror(f) && race_endpoint(&profile,line,n);
        fclose(f);
    } else if (errno==ENOENT) {
        valid=race_endpoint(&profile,RACE_DEFAULT,sizeof RACE_DEFAULT-1);
    }
    if (!valid) {
        error("Check the host, port and racer name in online-server.txt.");
        return;
    }
    player.configured_alias=profile.name[0]!=0;
    snprintf(player.path,sizeof player.path,"%s/profiles/%08x/online-profile.txt",data,(unsigned)user);
    if (!identity(data,user)) {
        error("Could not open the online profile for this user.");
        return;
    }
    screen=(OnlineView){.phase=NET_MODE,.mode=MODE_VS,.size=8,.population=-1,
                       .drivers=net_driver_mask(),.karts=net_kart_mask()};
    strcpy(player.alias,profile.name);
    load_preview();
    update_name();
    // A saved team is just a suggestion. Recheck it against the current
    // card before using it and require confirmation before going online.
    snprintf(preference,sizeof preference,"%s/profiles/%08x/online-team.txt",data,(unsigned)user);
    snprintf(cup_path,sizeof cup_path,"%s/profiles/%08x/online-cup-",data,(unsigned)user);
    RaceTeam team={7,8,0},saved={0};
    f=fopen(preference,"rb");
    if (f) {
        char a,b,extra;
        if (fscanf(f,"%2u%c%2u%c%2u %c",&saved.front,&a,&saved.rear,&b,&saved.kart,&extra)==5 &&
            a==' ' && b==' ' &&
            valid_team(saved) && (screen.drivers&(1u<<saved.front)) &&
            (screen.drivers&(1u<<saved.rear)) && (screen.karts&(1u<<saved.kart))) team=saved;
        fclose(f);
    }
    screen.players[0].team=team;
}

static void save_team(RaceTeam t) {
    char tmp[620];
    snprintf(tmp,sizeof tmp,"%s.tmp",preference);
    FILE *f=fopen(tmp,"wb");
    if (!f) return;
    int ok=fprintf(f,"%u %u %u\n",t.front,t.rear,t.kart)>0;
    if (fclose(f) || !ok || rename(tmp,preference)) remove(tmp);
}

static void choose_kart(OnlineView *form,RaceTeam *t) {
    unsigned list[KART_COUNT],n=team_karts(*t,list),first=n;
    for (unsigned i=0;i<n;i++) if (form->karts&(1u<<list[i])) {
        if (first==n) first=i;
        if (list[i]==t->kart) {first=i;break;}
    }
    if (first==n) { error("No compatible karts are available."); return; }
    form->cursor=first;
    form->phase=NET_KART;
}

static void move_cursor(OnlineView *form,unsigned columns,unsigned count,unsigned keys) {
    if (!count) return;
    unsigned pos=form->cursor, row=pos/columns, col=pos%columns;
    if (keys&(ORBIS_PAD_BUTTON_LEFT|ORBIS_PAD_BUTTON_RIGHT)) {
        unsigned len=count-row*columns;
        if (len>columns) len=columns;
        form->cursor=row*columns+(col+(keys&ORBIS_PAD_BUTTON_LEFT ? len-1 : 1))%len;
    } else {
        unsigned rows=(count-1-col)/columns+1;
        form->cursor=((row+(keys&ORBIS_PAD_BUTTON_UP ? rows-1 : 1))%rows)*columns+col;
    }
}

static void people_query(unsigned op,unsigned target) {
    Friends *f=&screen.friends;
    screen.phase=NET_FRIENDS;
    f->dialog=f->keypad=0;
    f->notice=op;
    screen.error[0]=0;
    f->pending=net_people(&profile,f->tab,f->page,op,target);
    if (!f->pending) strcpy(screen.error,"Could not contact the server.");
}

static void enter_code(unsigned buttons,unsigned press,uint64_t now) {
    const unsigned directions=ORBIS_PAD_BUTTON_LEFT|ORBIS_PAD_BUTTON_RIGHT|
                              ORBIS_PAD_BUTTON_UP|ORBIS_PAD_BUTTON_DOWN;
    size_t length=strlen(screen.code);
    if (press&ORBIS_PAD_BUTTON_SQUARE) {
        if (length) screen.code[length-1]=0;
        if (screen.cursor==11) screen.cursor=0;
    } else if (buttons&directions) {
        if ((press&directions) || now>=repeat) {
            move_cursor(&screen,3,12,buttons);
            repeat=now+((press&directions) ? 360000 : 110000);
        }
    } else if (press&ORBIS_PAD_BUTTON_CROSS) {
        if (screen.cursor==9) {
            screen.code[0]=0;
            screen.cursor=0;
        } else if (screen.cursor==11) {
            if (length==ROOM_DIGITS) {
                if (screen.phase==NET_FRIENDS) {
                    unsigned target=0;
                    for (int j=0;j<ROOM_DIGITS;j++) target=target*10+screen.code[j]-'0';
                    screen.cursor=0;
                    screen.friends.tab=SENT;
                    screen.friends.page=screen.friends.ready=0;
                    people_query(SEND_REQUEST,target);
                    return;
                }
                screen.phase=code_retry ? NET_SELECT : NET_DRIVER;
                screen.cursor=code_retry ? 0 : driver_index(screen.players[0].team.front);
                code_retry=false;
            }
        } else if (length<ROOM_DIGITS) {
            screen.code[length]=screen.cursor==10 ? '0' : '1'+screen.cursor;
            screen.code[++length]=0;
            if (length==ROOM_DIGITS) screen.cursor=11;
        }
    }
}

static void friends_input(unsigned buttons,unsigned press,uint64_t now) {
    Friends *f=&screen.friends;
    if (press&ORBIS_PAD_BUTTON_CIRCLE) {
        if (f->keypad) { f->keypad=screen.cursor=0; screen.code[0]=0; }
        else if (f->dialog) f->dialog--;
        else {
            net_close();
            screen.phase=NET_MODE;
            screen.cursor=6;
            screen.error[0]=screen.code[0]=0;
            f->pending=0;
        }
        return;
    }
    if (f->keypad) { enter_code(buttons,press,now); return; }
    if (f->pending) {
        OnlineView reply={0};
        net_poll(&reply);
        if (reply.phase==NET_CONNECT) return;
        if (reply.phase==NET_FRIENDS) {
            reply.friends.notice=f->notice;
            *f=reply.friends;
            if (screen.cursor>=f->count) screen.cursor=0;
        } else {
            f->pending=0;
            strcpy(screen.error,"Could not refresh friends. Try again.");
        }
        social_refresh=now+12000000;
        return;
    }
    if (f->dialog && screen.cursor<f->count) {
        const Contact *row=&f->rows[screen.cursor];
        unsigned choices[3],n=contact_actions(row,choices);
        if (f->dialog==1 && (press&(ORBIS_PAD_BUTTON_UP|ORBIS_PAD_BUTTON_DOWN)))
            f->action=(f->action+(press&ORBIS_PAD_BUTTON_UP ? n-1 : 1))%n;
        if (press&ORBIS_PAD_BUTTON_CROSS) {
            unsigned action=choices[f->action];
            if (action==JOIN_FRIEND) {
                f->join=row->code;
                f->dialog=0;
                screen.room=ROOM_JOIN;
                screen.mode=MODE_VS;
                screen.size=8;
                memcpy(screen.code,row->room,sizeof screen.code);
                screen.phase=NET_DRIVER;
                screen.cursor=driver_index(screen.players[0].team.front);
            } else if (f->dialog==1 && (action==REMOVE_FRIEND || action==BLOCK_PLAYER ||
                       action==DECLINE_REQUEST || action==SEND_REQUEST)) f->dialog=2;
            else {
                unsigned target=row->code;
                f->ready=f->page=screen.cursor=0;
                if (action==ACCEPT_REQUEST) f->tab=FRIENDS;
                if (action==SEND_REQUEST) f->tab=SENT;
                people_query(action,target);
            }
        }
        return;
    }
    if (press&ORBIS_PAD_BUTTON_TRIANGLE) {
        screen.cursor=0;
        screen.code[0]=0;
        f->keypad=1;
    } else if (press&(ORBIS_PAD_BUTTON_L1|ORBIS_PAD_BUTTON_R1)) {
        f->tab=(f->tab+(press&ORBIS_PAD_BUTTON_R1 ? 1 : FRIEND_TABS-1))%FRIEND_TABS;
        f->page=f->ready=screen.cursor=0;
        people_query(0,0);
    } else if (f->ready && (press&(ORBIS_PAD_BUTTON_UP|ORBIS_PAD_BUTTON_DOWN)))
        move_cursor(&screen,1,f->count,press);
    else if (f->ready && (press&ORBIS_PAD_BUTTON_CROSS) && screen.cursor<f->count) {
        f->dialog=1;
        f->action=0;
    } else if (((press&ORBIS_PAD_BUTTON_LEFT) && f->page) ||
               ((press&ORBIS_PAD_BUTTON_RIGHT) && (f->page+1)*8<f->total)) {
        if (press&ORBIS_PAD_BUTTON_LEFT) --f->page;
        else ++f->page;
        screen.cursor=f->ready=0;
        people_query(0,0);
    } else if ((press&ORBIS_PAD_BUTTON_SQUARE) || now>=social_refresh) people_query(0,0);
}

static void pick(OnlineView *form,unsigned buttons,unsigned press,uint64_t now) {
    RaceTeam *t=&form->players[0].team;
    unsigned list[KART_COUNT];
    unsigned n=form->phase==NET_KART ? team_karts(*t,list) : DRIVER_COUNT;
    unsigned directions=ORBIS_PAD_BUTTON_LEFT|ORBIS_PAD_BUTTON_RIGHT|ORBIS_PAD_BUTTON_UP|ORBIS_PAD_BUTTON_DOWN;
    if (buttons&directions) {
        if ((press&directions) || now>=repeat) {
            move_cursor(form,form->phase==NET_KART ? 3 : 4,n,buttons);
            repeat=now+((press&directions) ? 360000 : 110000);
        }
    } else if (press&ORBIS_PAD_BUTTON_CROSS) {
        unsigned id=driver_at(form->cursor);
        if (form->phase==NET_DRIVER && (form->drivers&(1u<<id))) {
            if (id!=t->front) t->rear=driver_at(form->cursor^1u);
            t->front=id;
            form->phase=NET_PARTNER;
            form->cursor=driver_index(t->rear);
        } else if (form->phase==NET_PARTNER && id!=t->front && (form->drivers&(1u<<id))) {
            t->rear=id;
            choose_kart(form,t);
        } else if (form->phase==NET_KART && form->cursor<n && (form->karts&(1u<<list[form->cursor]))) {
            t->kart=list[form->cursor];
            form->phase=NET_SELECT;
            form->cursor=0;
        }
    }
}

void online_stop(void) {
    net_population_stop();
    net_close();
#ifdef MKDD_GUEST
    waiting_stock=false;
    mods_leave_online();
#endif
    screen=(OnlineView){0};
    profile=(NetProfile){0};
    memset(&player,0,sizeof player);
    previous=touch=repeat=release=0;
    code_retry=false;
    changing_team=false;
    retry_at=retry_until=0;
    social_refresh=menu_presence=0;
    team_form=(OnlineView){0};
}

static void read_cups(void) {
    RoomMenu *m=&screen.menu;
    memset(m->saved,0,sizeof m->saved);
    for (unsigned i=0;i<CUP_SLOTS;i++) {
        char path[660];
        snprintf(path,sizeof path,"%s%u.txt",cup_path,i+1);
        FILE *f=fopen(path,"rb");
        if (!f) continue;
        SavedCup cup={0};
        unsigned n,seen=0,id;
        if (fscanf(f,"%2u",&n)==1 && n>=2 && n<=MAX_ROUNDS) {
            while (cup.count<n && fscanf(f," %2u",&id)==1 && id && id<=16 && !(seen&(1u<<id))) {
                seen|=1u<<id;
                cup.tracks[cup.count++]=id;
            }
            char extra;
            if (cup.count==n && fscanf(f," %c",&extra)==EOF && !ferror(f)) m->saved[i]=cup;
        }
        fclose(f);
    }
}

static bool write_cup(unsigned slot,const RoomRules *r) {
    char path[660],tmp[668];
    snprintf(path,sizeof path,"%s%u.txt",cup_path,slot+1);
    snprintf(tmp,sizeof tmp,"%s.tmp",path);
    FILE *f=fopen(tmp,"wb");
    if (!f) return false;
    bool ok=fprintf(f,"%u",r->rounds)>0;
    for (unsigned i=0;i<r->rounds && ok;i++) ok=fprintf(f," %u",r->tracks[i])>0;
    if (fclose(f) || !ok || rename(tmp,path)) { remove(tmp); return false; }
    return true;
}

static void saved_cups(unsigned press) {
    RoomMenu *m=&screen.menu;
    RoomRules *r=&screen.draft;
    const SavedCup *c=&m->saved[m->slot];
    if (!press) return;
    m->notice=0;
    if (press&(ORBIS_PAD_BUTTON_UP|ORBIS_PAD_BUTTON_DOWN))
        m->slot=(m->slot+(press&ORBIS_PAD_BUTTON_UP ? CUP_SLOTS-1 : 1))%CUP_SLOTS;
    else if (press&ORBIS_PAD_BUTTON_SQUARE) {
        if (r->rounds<2) m->notice=3;
        else if (c->count && !m->overwrite) { m->overwrite=1; return; }
        else if (write_cup(m->slot,r)) { read_cups(); m->notice=1; }
        else m->notice=2;
    } else if ((press&ORBIS_PAD_BUTTON_CROSS) && c->count) {
        r->rounds=c->count;
        memcpy(r->tracks,c->tracks,sizeof r->tracks);
        screen.editing=2;
        screen.course_cursor=r->tracks[0]-1;
    } else if ((press&ORBIS_PAD_BUTTON_CIRCLE) && !m->overwrite) screen.editing=2;
    m->overwrite=0;
}

static void custom_cup(unsigned press) {
    RoomRules *r=&screen.draft;
    unsigned id=screen.course_cursor+1;
    if (press&ORBIS_PAD_BUTTON_R1) {
        screen.menu.notice=screen.menu.overwrite=screen.menu.slot=0;
        read_cups();
        screen.editing=3;
    } else if (press&ORBIS_PAD_BUTTON_CIRCLE) screen.editing=1;
    else if (press&ORBIS_PAD_BUTTON_LEFT) screen.course_cursor=(id+14)%16;
    else if (press&ORBIS_PAD_BUTTON_RIGHT) screen.course_cursor=id%16;
    else if (press&ORBIS_PAD_BUTTON_UP) screen.course_cursor=(id+11)%16;
    else if (press&ORBIS_PAD_BUTTON_DOWN) screen.course_cursor=(id+3)%16;
    else if (press&ORBIS_PAD_BUTTON_SQUARE) {
        if (r->rounds) r->rounds--;
    } else if (press&ORBIS_PAD_BUTTON_CROSS) {
        unsigned i=0;
        while (i<r->rounds && r->tracks[i]!=id) ++i;
        if (i<r->rounds) {
            for (++i;i<r->rounds;i++) r->tracks[i-1]=r->tracks[i];
            r->rounds--;
        } else if (r->rounds<MAX_ROUNDS) r->tracks[r->rounds++]=id;
    } else if ((press&ORBIS_PAD_BUTTON_TRIANGLE) && r->rounds>=2) {
        net_set_rules(r,screen.series.revision);
        screen.editing=screen.rule_error=0;
    }
}

static void room_settings(unsigned press) {
    if (screen.editing==3 && !screen.seat) { saved_cups(press); return; }
    if (screen.editing==2 && !screen.seat) { custom_cup(press); return; }
    if (press&(ORBIS_PAD_BUTTON_CIRCLE|ORBIS_PAD_BUTTON_L1)) {
        screen.editing=screen.rule_error=0;
        return;
    }
    if (screen.seat) return;
    RoomRules *r=&screen.draft;
    unsigned row=screen.rule_cursor;
    if (press&ORBIS_PAD_BUTTON_CROSS) {
        if (battle_mode(r->mode) && screen.count>4) return;
        if (r->cup==CUP_CUSTOM) {
            screen.editing=2;
            screen.course_cursor=0;
            return;
        }
        net_set_rules(r,screen.series.revision);
        screen.editing=screen.rule_error=0;
    } else if (press&(ORBIS_PAD_BUTTON_UP|ORBIS_PAD_BUTTON_DOWN)) {
        do row=(row+(press&ORBIS_PAD_BUTTON_UP ? 4 : 1))%5;
        while (battle_mode(r->mode) && (row==1 || row==2));
        screen.rule_cursor=row;
    } else if (press&(ORBIS_PAD_BUTTON_LEFT|ORBIS_PAD_BUTTON_RIGHT)) {
        const bool next=press&ORBIS_PAD_BUTTON_RIGHT;
        unsigned capacity=battle_mode(r->mode) ? 4 : 8;
        if (row==0) {
            const unsigned modes[]={MODE_VS,MODE_VS,MODE_BALLOON,MODE_SHINE,MODE_BOMB};
            unsigned i=r->cup ? 1 : 0;
            while (i<4 && modes[i]!=r->mode) i++;
            i=(i+(next ? 1 : 4))%5;
            if (r->cup || i==1) r->rounds=i==1 ? 4 : 1;
            r->cup=i==1 ? CUP_MUSHROOM : CUP_NONE;
            r->mode=modes[i];
            if (battle_mode(r->mode)) {
                r->engine=1;
                r->items=0;
                if (r->cpus>3) r->cpus=3;
            } else if (capacity==4 && r->cpus==3) r->cpus=7;
        } else if (row==1) r->engine=(r->engine+(next ? 1 : 3))%4;
        else if (row==2) r->items=(r->items+(next ? 1 : 3))%4;
        else if (row==3) r->cpus=(r->cpus+(next ? 1 : capacity-1))%capacity;
        else if (r->cup) {
            r->cup=1+(r->cup+(next ? 0 : CUP_CUSTOM-2))%CUP_CUSTOM;
            r->rounds=r->cup==CUP_ALL ? 16 : 4;
            if (r->cup==CUP_CUSTOM) {
                if (screen.series.rules.cup==CUP_CUSTOM) {
                    r->rounds=screen.series.rules.rounds;
                    memcpy(r->tracks,screen.series.rules.tracks,sizeof r->tracks);
                } else r->rounds=0;
            }
        }
        else r->rounds=1+(r->rounds+(next ? 0 : MAX_ROUNDS-2))%MAX_ROUNDS;
    }
}

static void edit_team(unsigned buttons,unsigned press,uint64_t now) {
    RaceTeam *team=&team_form.players[0].team;
    if (press&ORBIS_PAD_BUTTON_CIRCLE) {
        if (team_form.phase==NET_DRIVER) changing_team=false;
        else if (team_form.phase==NET_KART) {
            team_form.phase=NET_PARTNER;
            team_form.cursor=driver_index(team->rear);
        } else {
            team_form.phase=NET_DRIVER;
            team_form.cursor=driver_index(team->front);
        }
        return;
    }
    pick(&team_form,buttons,press,now);
    if (team_form.phase==NET_SELECT) {
        net_team(screen.series.revision,*team);
        changing_team=false;
    }
}

static void reconnect(uint64_t now) {
    if (!retry_until) {
        retry_until=now+600000000;
        profile.room=ROOM_JOIN;
        profile.mode=MODE_VS;
        profile.resume=1;
        memcpy(profile.code,screen.code,sizeof profile.code);
    }
    if (now>=retry_until) {
        screen.retry=0;
        error("Reconnect timed out. Try joining again with the room code.");
        return;
    }
    if (!retry_at) retry_at=now+2000000;
    if (now<retry_at || !net_at_menu()) return;
    retry_at=now+5000000;
    if (net_open(&profile,8)) poll_profile();
}

static void load_times(void) {
    screen.phase=NET_TIMES;
    screen.cursor=0;
    screen.trial.ready=0;
    screen.error[0]=0;
    if (!net_times(&profile,&screen.trial)) strcpy(screen.error,"Could not load times.");
}

static void time_menu(unsigned press) {
    TrialView *t=&screen.trial;
    if (screen.phase==NET_COURSES) {
        if (press&ORBIS_PAD_BUTTON_CIRCLE) {
            screen.phase=NET_MODE;
            screen.cursor=0;
        } else if (press&ORBIS_PAD_BUTTON_CROSS) {
            *t=(TrialView){.course=screen.cursor+1};
            load_times();
        } else if (press&(ORBIS_PAD_BUTTON_UP|ORBIS_PAD_BUTTON_DOWN|ORBIS_PAD_BUTTON_LEFT|ORBIS_PAD_BUTTON_RIGHT))
            move_cursor(&screen,4,16,press);
        return;
    }
    if (press&ORBIS_PAD_BUTTON_CIRCLE) {
        net_close();
        screen.phase=NET_COURSES;
        screen.cursor=t->course-1;
        *t=(TrialView){0};
        screen.error[0]=0;
    } else if (press&ORBIS_PAD_BUTTON_R1) {
        t->by_lap^=1;
        t->page=0;
        load_times();
    } else if (press&ORBIS_PAD_BUTTON_L1) load_times();
    else if (!t->ready) {
        if (screen.error[0]) return;
        OnlineView reply={0};
        net_poll(&reply);
        if (reply.phase==NET_TIMES) *t=reply.trial;
        else if (reply.phase!=NET_CONNECT) strcpy(screen.error,"Could not load times.");
    } else if (press&(ORBIS_PAD_BUTTON_UP|ORBIS_PAD_BUTTON_DOWN)) {
        move_cursor(&screen,1,t->count,press);
    } else if ((press&ORBIS_PAD_BUTTON_LEFT) && t->page) {
        t->page--; load_times();
    } else if ((press&ORBIS_PAD_BUTTON_RIGHT) && (t->page+1)*8<t->total) {
        t->page++; load_times();
    } else if ((press&ORBIS_PAD_BUTTON_TRIANGLE) || ((press&ORBIS_PAD_BUTTON_SQUARE) && t->personal) ||
               ((press&ORBIS_PAD_BUTTON_CROSS) && screen.cursor<t->count)) {
        t->target=press&ORBIS_PAD_BUTTON_TRIANGLE ? 0 :
                  press&ORBIS_PAD_BUTTON_SQUARE ? t->personal : t->rows[screen.cursor].id;
        t->ghost[0]=0;
        if (t->target) strcpy(t->ghost,t->target==t->personal ? "Personal best" : t->rows[screen.cursor].name);
        screen.mode=MODE_VS;
        screen.size=8;
        screen.phase=NET_DRIVER;
        screen.cursor=driver_index(screen.players[0].team.front);
    }
}

int online_update(uint32_t buttons,uint64_t now,const char *data,int32_t user,int allow) {
    uint32_t press=buttons & ~previous;
    previous=buttons;
    if (release) {
        if (buttons) return 1;
        release=false;
    }
    if (screen.phase==NET_OFF || screen.phase==NET_HINT) {
        screen.phase=allow && net_at_menu() ? NET_HINT : NET_OFF;
#ifdef MKDD_GUEST
        if (waiting_stock) {
            if (screen.phase!=NET_HINT || (press&ORBIS_PAD_BUTTON_CIRCLE)) {
                online_stop();
                return 1;
            }
            if (!mods_online_safe()) return 1;
            waiting_stock=false;
            setup(data,user);
            return 1;
        }
#endif
        if (screen.phase!=NET_HINT || !(press&ORBIS_PAD_BUTTON_TRIANGLE)) return 0;
#ifdef MKDD_GUEST
        /* Gate every mode, including friends, reconnects and ranked ghosts,
         * before identity, presence or matchmaking start. */
        int clean=mods_enter_online(data);
        if (clean<=0) {
            error(clean==0 ? "Mods loaded. Restart for online play. Next launch will skip mods."
                           : "Mods loaded. Hold L1 at launch to start without mods.");
            return 1;
        }
        if (!mods_online_safe()) {
            waiting_stock=true;
            return 1;
        }
#endif
        setup(data,user);
        return 1;
    }
    if (screen.phase!=NET_ERROR && (user!=player.owner || (read_user && !read_user(user,NULL)))) {
        changed_user();
        return 1;
    }
    if (screen.phase==NET_FRIENDS) {
        friends_input(buttons,press,now);
        return 1;
    }
    if (screen.phase==NET_MODE && !press && profile.secure && now>=menu_presence) {
        menu_presence=now+20000000;
        net_here(&profile);
    }
    if (screen.phase==NET_MODE && (press&ORBIS_PAD_BUTTON_L1)) {
        screen.phase=NET_COURSES;
        screen.cursor=0;
        return 1;
    }
    if (screen.phase==NET_COURSES || screen.phase==NET_TIMES) {
        time_menu(press);
        return 1;
    }
    if (screen.phase==NET_BOARD || (screen.phase==NET_MODE && (press&ORBIS_PAD_BUTTON_R1))) {
        rankings(press);
        return 1;
    }
    if (screen.phase==NET_MY_STATS) {
        my_stats(press);
        return 1;
    }
    if (screen.phase==NET_CONNECT || (screen.phase>=NET_SEARCH && screen.phase<=NET_RACE) ||
        (screen.phase==NET_RESULTS && !screen.trial.course))
        poll_profile();
    if ((screen.phase==NET_ERROR && screen.retry) || (screen.phase==NET_CONNECT && screen.resuming)) {
        if (press&ORBIS_PAD_BUTTON_CIRCLE) { online_stop(); release=true; }
        else if (screen.phase==NET_ERROR) reconnect(now);
        return 1;
    }
    if (screen.phase==NET_SELECT || screen.phase==NET_VOTE ||
        (screen.phase>=NET_DRIVER && screen.phase<=NET_CODE))
        screen.population=net_population(&profile,now,screen.phase==NET_VOTE ? screen.count : 0);
    else if (screen.phase==NET_LOAD || screen.phase==NET_ERROR)
        net_population_stop();
    if (screen.phase==NET_RACE) {
        if (!(buttons&ORBIS_PAD_BUTTON_TOUCH_PAD)) touch=0;
        else if (!touch) touch=now;
        else if (now>touch+1000000) {
            net_leave();
            net_fail(screen.trial.course ? "Time trial canceled." : "You left the match. No XP awarded.");
            touch=0;
            return 1;
        }
        return 0;
    }
    if (screen.phase==NET_VOTE && screen.count) {
        if (changing_team) { edit_team(buttons,press,now); return 1; }
        if (screen.menu.control && screen.focus>1 && !screen.seat) {
            RoomMenu *m=&screen.menu;
            if (press&ORBIS_PAD_BUTTON_CIRCLE) m->control--;
            else if (press&ORBIS_PAD_BUTTON_CROSS) {
                if (m->control==1) m->control=2;
                else {
                    net_manage(screen.series.revision,screen.lobby.member[screen.focus-1],m->action);
                    m->control=screen.focus=screen.show_stats=0;
                }
            } else if (m->control==1 && (press&(ORBIS_PAD_BUTTON_UP|ORBIS_PAD_BUTTON_DOWN))) m->action^=1;
            return 1;
        }
        if (screen.editing) {
            room_settings(press);
            return 1;
        }
        if (screen.room && (press&ORBIS_PAD_BUTTON_L2)) {
            if (screen.seat) net_prepare(screen.series.revision,0);
            const Racer *me=&screen.players[screen.seat];
            team_form=(OnlineView){.phase=NET_DRIVER,.cursor=driver_index(me->team.front),
                .players={*me},.drivers=net_driver_mask(),.karts=net_kart_mask(),
                .last_level=me->level,.last_xp=me->xp,.population=screen.population};
            changing_team=true;
            return 1;
        }
        if (screen.room && screen.seat && (press&ORBIS_PAD_BUTTON_R1)) {
            net_prepare(screen.series.revision,!(screen.lobby.ready&(1u<<screen.seat)));
            return 1;
        }
        if (screen.room && screen.series.revision && (press&ORBIS_PAD_BUTTON_L1)) {
            screen.draft=screen.series.rules;
            screen.editing=1;
            screen.rule_cursor=screen.rule_error=screen.focus=screen.show_stats=0;
            return 1;
        }
        if (screen.focus) {
            if (screen.room && !screen.seat && screen.focus>1 && (press&ORBIS_PAD_BUTTON_TRIANGLE)) {
                screen.menu.control=1;
                screen.menu.action=screen.show_stats=0;
            } else if (press&ORBIS_PAD_BUTTON_CIRCLE) {
                if (screen.show_stats) screen.show_stats=0;
                else screen.focus=0;
            } else if (press&(ORBIS_PAD_BUTTON_LEFT|ORBIS_PAD_BUTTON_SQUARE)) {
                screen.focus=screen.show_stats=0;
            } else if (press&ORBIS_PAD_BUTTON_CROSS) {
                screen.show_stats=!screen.show_stats;
            } else if (buttons&(ORBIS_PAD_BUTTON_UP|ORBIS_PAD_BUTTON_DOWN)) {
                unsigned dirs=ORBIS_PAD_BUTTON_UP|ORBIS_PAD_BUTTON_DOWN;
                if ((press&dirs) || now>=repeat) {
                    unsigned step=(buttons&ORBIS_PAD_BUTTON_UP) ? screen.count-1 : 1;
                    screen.focus=1+(screen.focus-1+step)%screen.count;
                    repeat=now+((press&dirs) ? 360000 : 140000);
                }
            }
            return 1;
        }
        if ((press&ORBIS_PAD_BUTTON_SQUARE) ||
            (!screen.series.rules.cup && (screen.cursor&1) && (press&ORBIS_PAD_BUTTON_RIGHT))) {
            screen.focus=screen.count>1 && !screen.seat ? 2 : 1;
            screen.show_stats=0;
            return 1;
        }
    }
    if (press&ORBIS_PAD_BUTTON_CIRCLE) {
        RaceTeam *t=&screen.players[0].team;
        if (screen.phase==NET_ERROR && profile.friend_code && user==player.owner && net_at_menu()) {
            net_close();
            setup(data,user);
            if (screen.phase==NET_MODE) people_query(0,0);
            return 1;
        }
        if (screen.trial.course && (screen.phase==NET_RESULTS || screen.phase==NET_ERROR ||
                screen.phase==NET_CONNECT || screen.phase==NET_LOAD)) {
            unsigned id=screen.trial.course;
            net_close();
            setup(data,user);
            if (screen.phase==NET_MODE) {
                screen.trial.course=id;
                load_times();
            }
            return 1;
        }
        if (screen.phase==NET_ERROR && screen.room==ROOM_JOIN && net_at_menu() &&
            user==player.owner && (!read_user || read_user(user,NULL))) {
            char code[ROOM_DIGITS+1];
            memcpy(code,profile.code,sizeof code);
            net_close();
            setup(data,user);
            if (screen.phase==NET_MODE) {
                screen.phase=NET_CODE;
                screen.room=ROOM_JOIN;
                memcpy(screen.code,code,sizeof code);
                code_retry=true;
            }
            return 1;
        }
        if (screen.phase==NET_CODE) {
            screen.phase=NET_MODE;
            screen.room=ROOM_PUBLIC;
            screen.cursor=0;
            screen.code[0]=0;
            code_retry=false;
            return 1;
        }
        if (screen.phase==NET_SELECT) { choose_kart(&screen,t); return 1; }
        if (screen.phase==NET_KART) {
            screen.phase=NET_PARTNER;
            screen.cursor=driver_index(t->rear);
            return 1;
        }
        if (screen.phase==NET_PARTNER) {
            screen.phase=NET_DRIVER;
            screen.cursor=driver_index(t->front);
            return 1;
        }
        if (screen.phase==NET_DRIVER) {
            if (screen.friends.join) {
                screen.friends.join=screen.cursor=0;
                screen.room=ROOM_PUBLIC;
                screen.code[0]=0;
                people_query(0,0);
                return 1;
            }
            if (screen.trial.course) { load_times(); return 1; }
            if (screen.room==ROOM_JOIN) {
                screen.phase=NET_CODE;
                screen.cursor=11;
                return 1;
            }
            screen.phase=NET_MODE;
            screen.room=ROOM_PUBLIC;
            screen.cursor=screen.create_gp ? 5 : 0;
            screen.create_gp=0;
            while (screen.cursor<3 && online_mode_at(screen.cursor)!=screen.mode) screen.cursor++;
            return 1;
        }
        if (screen.room && (screen.phase==NET_VOTE || screen.phase==NET_LOAD || screen.phase==NET_RESULTS)) net_leave();
        online_stop();
        release=true;
        return 1;
    }
    if (screen.phase==NET_CODE) {
        enter_code(buttons,press,now);
        return 1;
    }
    if (screen.phase==NET_MODE) {
        if (press&(ORBIS_PAD_BUTTON_UP|ORBIS_PAD_BUTTON_DOWN))
            screen.cursor=screen.cursor==6 ? (press&ORBIS_PAD_BUTTON_UP ? 3 : 1) :
                          (screen.cursor+(press&ORBIS_PAD_BUTTON_UP ? 4 : 2))%6;
        else if (press&(ORBIS_PAD_BUTTON_LEFT|ORBIS_PAD_BUTTON_RIGHT)) {
            if (screen.cursor<4) screen.cursor^=1;
            else screen.cursor=4+(screen.cursor-4+(press&ORBIS_PAD_BUTTON_LEFT ? 2 : 1))%3;
        }
        else if (press&ORBIS_PAD_BUTTON_TRIANGLE) {
            screen.phase=NET_CODE;
            screen.room=ROOM_JOIN;
            screen.mode=MODE_VS; // Replaced by the host's mode on admission.
            screen.size=8;
            screen.code[0]=0;
            screen.cursor=0;
        } else if (screen.cursor==6) {
            if (press&ORBIS_PAD_BUTTON_CROSS) {
                screen.cursor=0;
                screen.friends=(Friends){0};
                people_query(0,0);
            }
        } else if (screen.cursor==4) {
            my_stats(press);
        } else if (press&(ORBIS_PAD_BUTTON_CROSS|ORBIS_PAD_BUTTON_SQUARE)) {
            screen.create_gp=screen.cursor==5;
            screen.room=screen.create_gp || (press&ORBIS_PAD_BUTTON_SQUARE) ? ROOM_CREATE : ROOM_PUBLIC;
            screen.mode=screen.create_gp ? MODE_VS : online_mode_at(screen.cursor);
            screen.size=battle_mode(screen.mode) ? 4 : 8;
            screen.cursor=driver_index(screen.players[0].team.front);
            screen.phase=NET_DRIVER;
        }
        return 1;
    }
    if (screen.phase==NET_DRIVER || screen.phase==NET_PARTNER || screen.phase==NET_KART) {
        pick(&screen,buttons,press,now);
        return 1;
    }
    if (screen.phase==NET_SELECT || screen.phase==NET_VOTE) {
        if (screen.phase==NET_SELECT && screen.can_switch_name && (press&ORBIS_PAD_BUTTON_TRIANGLE)) {
            player.name_mode=screen.use_alias ? NAME_LOCAL : NAME_ALIAS;
            update_name();
            save_preview();
        } else if (screen.phase==NET_SELECT && (press&ORBIS_PAD_BUTTON_SQUARE)) {
            RaceTeam *t=&screen.players[0].team;
            unsigned tmp=t->front;
            t->front=t->rear;
            t->rear=tmp;
        } else if (screen.phase==NET_VOTE && screen.room && !screen.seat &&
                   (screen.count>=2 || screen.series.rules.cpus) && (press&ORBIS_PAD_BUTTON_TRIANGLE))
            net_start_room();
        else if (screen.phase==NET_VOTE && screen.series.rules.cup) {
            unsigned n=screen.series.rules.rounds;
            if (press&(ORBIS_PAD_BUTTON_LEFT|ORBIS_PAD_BUTTON_UP)) screen.cursor=(screen.cursor+n-1)%n;
            else if (press&(ORBIS_PAD_BUTTON_RIGHT|ORBIS_PAD_BUTTON_DOWN)) screen.cursor=(screen.cursor+1)%n;
            else if (press&ORBIS_PAD_BUTTON_CROSS) screen.cursor=0;
        }
        else if (screen.phase==NET_VOTE && (press&(ORBIS_PAD_BUTTON_UP|ORBIS_PAD_BUTTON_DOWN))) screen.cursor^=2;
        else if (screen.phase==NET_VOTE && (press&(ORBIS_PAD_BUTTON_LEFT|ORBIS_PAD_BUTTON_RIGHT))) screen.cursor^=1;
        else if (press&ORBIS_PAD_BUTTON_CROSS) {
            if (screen.phase==NET_VOTE) net_vote(screen.cursor+1);
            else {
                if (!read_local_name(user)) { changed_user(); return 1; }
                // If a rename or temporary name lookup failure changed the
                // preview, let the player confirm the new name first.
                char shown[RACER_NAME_MAX+1];
                strcpy(shown,profile.name);
                update_name();
                if (strcmp(shown,profile.name)) return 1;
                profile.team=screen.players[0].team;
                profile.mode=screen.mode;
                profile.room=screen.room;
                profile.create_gp=screen.create_gp;
                profile.course=screen.trial.course;
                profile.ghost=screen.trial.target;
                profile.friend_code=screen.friends.join;
                memcpy(profile.code,screen.code,sizeof profile.code);
                if (profile.secure && !installation_key(data)) {
                    error("Could not open this installation's online identity.");
                    return 1;
                }
                if (net_open(&profile,screen.size)) {
                    save_team(profile.team);
                    poll_profile();
                } else error("Check your race server address and try again.");
            }
        }
    }
    return 1;
}
