/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "net_client.h"
#include "netplay.h"
#include "../platform/orbis/Pad.h"
#include "random_bytes.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>

static OnlineView screen;
static NetProfile profile;
static unsigned previous;
static uint64_t touch;
static bool release;

const OnlineView *online_view(void) { return &screen; }

static void error(const char *message) {
    screen.phase=NET_ERROR;
    snprintf(screen.error,sizeof screen.error,"%s",message);
}

// Use an independent random online profile. Never send a PS5 account,
// memory card contents or a diagnostic token to the relay.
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
    }
    for (int i=0;i<16;i++) snprintf(profile.key+i*2,3,"%02x",bytes[i]);
    if (!profile.name[0])
        snprintf(profile.name,sizeof profile.name,"Racer%02X%02X",bytes[16],bytes[17]);
    return true;
}

static void setup(const char *data,int32_t user) {
    char path[600],tail;
    profile=(NetProfile){0};
    snprintf(path,sizeof path,"%s/online-server.txt",data);
    FILE *f=fopen(path,"r");
    if (!f) {
        error("Set up online-server.txt in the game data folder first.");
        return;
    }
    int fields=fscanf(f,"%15[0-9.] %5u %12s %c",profile.host,&profile.port,profile.name,&tail);
    fclose(f);
    if (fields<2 || fields>3 || !profile.port || profile.port>65535 ||
        (fields==3 && !net_valid_name(profile.name))) {
        error("Check the host, port and racer name in online-server.txt.");
        return;
    }
    if (!identity(data,user)) {
        error("Could not open the online profile for this user.");
        return;
    }
    screen=(OnlineView){.phase=NET_SELECT,.size=8};
    strcpy(screen.players[0].name,profile.name);
}

void online_stop(void) {
    net_close();
    screen=(OnlineView){0};
    profile=(NetProfile){0};
    previous=touch=release=0;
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
        if (screen.phase!=NET_HINT || !(press&ORBIS_PAD_BUTTON_TRIANGLE)) return 0;
        setup(data,user);
        return 1;
    }
    if (screen.phase==NET_CONNECT || (screen.phase>=NET_SEARCH && screen.phase<=NET_RACE))
        net_poll(&screen);
    if (screen.phase==NET_RACE) {
        if (!(buttons&ORBIS_PAD_BUTTON_TOUCH_PAD)) touch=0;
        else if (!touch) touch=now;
        else if (now>touch+1000000) {
            net_fail("You left the match. No XP awarded.");
            touch=0;
            return 1;
        }
        return 0;
    }
    if (press&ORBIS_PAD_BUTTON_CIRCLE) {
        online_stop();
        release=true;
        return 1;
    }
    if (screen.phase==NET_SELECT || screen.phase==NET_VOTE) {
        if (screen.phase==NET_VOTE && (press&(ORBIS_PAD_BUTTON_UP|ORBIS_PAD_BUTTON_DOWN))) screen.cursor^=2;
        else if (screen.phase==NET_VOTE && (press&(ORBIS_PAD_BUTTON_LEFT|ORBIS_PAD_BUTTON_RIGHT))) screen.cursor^=1;
        else if (press&ORBIS_PAD_BUTTON_CROSS) {
            if (screen.phase==NET_VOTE) net_vote(screen.cursor+1);
            else if (net_open(&profile,8)) net_poll(&screen);
            else error("Check your race server address and try again.");
        }
    }
    return 1;
}
