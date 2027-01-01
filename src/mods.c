/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "mods.h"
#include "zip_visit.h"
#include <errno.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

/* A slot is a seekable data overlay, never a modified ISO. Only fixed slot
 * names are written. The ZIP's paths are matched to the verified disc table. */
enum { PATH_BYTES=600, DISC_PATH=112, MAX_TOTAL=512u<<20 };
typedef struct {
    uint32_t offset,size;
    char path[DISC_PATH];
} Member;
typedef struct {
    char magic[8],name[MOD_NAME];
    Member files[MOD_ENTRIES];
} Header;
typedef struct {
    FILE *out;
    char paths[MOD_ENTRIES][DISC_PATH];
    Header header;
    char *error;
    int count;
} Install;

static uint32_t be32(const unsigned char *p)
{
    return (uint32_t)p[0]<<24 | (uint32_t)p[1]<<16 | p[2]<<8 | p[3];
}

static void put32(unsigned char *p,uint32_t value)
{
    for (int j=0;j<4;j++) p[j]=(unsigned char)(value>>(24-8*j));
}

static bool paths(const unsigned char *fst,char names[][DISC_PATH])
{
    char prefix[DISC_PATH]="";
    unsigned depth=0,ends[MOD_ENTRIES]={0};
    for (unsigned i=1;i<MOD_ENTRIES;i++) {
        while (depth && ends[depth]==i) {
            --depth;
            char *slash=strrchr(prefix,'/');
            if (!slash) return false;
            *slash=0;
            slash=strrchr(prefix,'/');
            if (slash) slash[1]=0;
            else *prefix=0;
        }
        const unsigned char *e=fst+i*12;
        const char *name=(const char *)fst+12*MOD_ENTRIES+(be32(e)&0xffffff);
        if (strpbrk(name,"/\\:") || strlen(prefix)+strlen(name)+2>DISC_PATH) return false;
        if (e[0]) {
            strcat(prefix,name);
            strcat(prefix,"/");
            ends[++depth]=be32(e+8);
        } else {
            strcpy(names[i],prefix);
            strcat(names[i],name);
        }
    }
    return true;
}

static bool slot_path(char *out,const char *dir,int slot,int enabled)
{
    int n=snprintf(out,PATH_BYTES,"%s/mod-%d.%s",dir,slot+1,enabled ? "data" : "off");
    return n>0 && n<PATH_BYTES;
}

static int locate(const char *dir,int slot,char *path)
{
    for (int on=1;on>=0;--on) {
        if (!slot_path(path,dir,slot,on)) return -2;
        if (!access(path,F_OK)) return on;
        if (errno!=ENOENT) return -2;
    }
    return -1;
}

static bool header(FILE *file,Header *h)
{
    if (fread(h,1,sizeof *h,file)!=sizeof *h || memcmp(h->magic,"MKDDMOD1",8) ||
        !h->name[0] || h->name[MOD_NAME-1] || fseek(file,0,SEEK_END)) return false;
    long end=ftell(file);
    if (end<=(long)sizeof *h || end>(long)(sizeof *h+MAX_TOTAL)) return false;
    uint64_t total=sizeof *h;
    for (unsigned i=0;i<MOD_ENTRIES;i++) {
        Member *m=h->files+i;
        if (!m->size) continue;
        if (!i || !m->path[0] || m->path[DISC_PATH-1] || m->offset<sizeof *h ||
            (uint64_t)m->offset+m->size>(uint64_t)end) return false;
        total+=m->size;
    }
    return total==(uint64_t)end;
}

void mods_list(const char *dir,ModSlot slots[MOD_SLOTS])
{
    memset(slots,0,sizeof *slots*MOD_SLOTS);
    Header *h=malloc(sizeof *h);
    if (!h) return;
    for (int i=0;i<MOD_SLOTS;i++) {
        char path[PATH_BYTES];
        int on=locate(dir,i,path);
        if (on<0) continue;
        FILE *f=fopen(path,"rb");
        if (f && header(f,h)) {
            strcpy(slots[i].name,h->name);
            slots[i].enabled=on;
            for (int j=1;j<MOD_ENTRIES;j++) slots[i].files+=!!h->files[j].size;
        } else strcpy(slots[i].name,"Damaged pack - remove");
        if (f) fclose(f);
    }
    free(h);
}

int mods_change(const char *dir,int slot,int remove_pack)
{
    if (slot<0 || slot>=MOD_SLOTS) return 0;
    char path[PATH_BYTES],next[PATH_BYTES];
    int on=locate(dir,slot,path);
    if (on<0) return 0;
    if (remove_pack) return !remove(path);
    return slot_path(next,dir,slot,!on) && access(next,F_OK) && errno==ENOENT && !rename(path,next);
}

void mods_discard_partial(const char *dir)
{
    char path[PATH_BYTES];
    if (snprintf(path,sizeof path,"%s/mod.data.part",dir)<PATH_BYTES) remove(path);
}

static bool safe_name(const char *s)
{
    if (!*s || strpbrk(s,"\\:")) return false;
    for (;*s;) {
        size_t n=strcspn(s,"/");
        if (!n || (n==1 && *s=='.') || (n==2 && !memcmp(s,"..",2))) return false;
        for (size_t j=0;j<n;j++) if ((unsigned char)s[j]<32) return false;
        s+=n;
        if (*s) ++s;
    }
    return true;
}

/* Basic container checks catch truncated or misnamed files. The game's
 * own parsers still require compatible data from a trusted mod author. */
static bool compatible(const char *path,const unsigned char *data,uint32_t n)
{
    const char *ext=strrchr(path,'.');
    if (!ext || n<32) return false;
    if (!strcasecmp(ext,".arc")) {
        if (!memcmp(data,"Yaz0",4)) return be32(data+4)>=64 && be32(data+4)<=32u<<20;
        if (n<64 || memcmp(data,"RARC",4) || be32(data+4)!=n || be32(data+8)!=32 ||
            be32(data+12)>n-32 || be32(data+16)>n-32-be32(data+12)) return false;
        const uint32_t scales[]={16,20,1};
        for (int i=0;i<3;i++) {
            const unsigned char *p=data+32+8*i;
            if (!be32(p) || be32(p+4)>be32(data+12) ||
                be32(p)>(be32(data+12)-be32(p+4))/scales[i]) return false;
        }
        return true;
    }
    if (!strcasecmp(ext,".ast")) return n>64 && !memcmp(data,"STRM",4) && be32(data+4)==n-64;
    if (!strcasecmp(ext,".thp")) return n>48 && !memcmp(data,"THP\0",4) && be32(data+40)<n;
    if (!strcasecmp(ext,".bti")) return data[0]<=14 && be32(data+28)<n && be32(data+28)>=32;
    if (!strcasecmp(ext,".baa")) return !memcmp(data,"AA_<",4);
    if (!strcasecmp(ext,".bsft")) return !memcmp(data,"bsft",4);
    if (!strcasecmp(ext,".bstn")) return !memcmp(data,"BSTN",4);
    return !strcasecmp(ext,".aw") || !strcasecmp(ext,".ght");
}

static int member(void *context,const char *name,const unsigned char *data,uint32_t n)
{
    Install *p=context;
    if (!safe_name(name)) { strcpy(p->error,"Unsafe ZIP path."); return 0; }
    if (!data) return 1;
    const char *base=strrchr(name,'/');
    base=base ? base+1 : name;
    const char *ext=strrchr(base,'.');
    if (!strcmp(base,".DS_Store") || !strncasecmp(base,"._",2) ||
        (ext && (!strcasecmp(ext,".txt") || !strcasecmp(ext,".md")))) return 1;
    /* Allow an outer pack directory, a files/ root, or a loose file with
     * an unambiguous name. Never use an arbitrary filename as a host path. */
    unsigned id=0;
    for (unsigned i=1;i<MOD_ENTRIES;i++) {
        const char *target=p->paths[i];
        if (!*target) continue;
        const char *leaf=strrchr(target,'/');
        size_t a=strlen(name),b=strlen(target);
        if ((a>=b && (a==b || name[a-b-1]=='/') && !strcasecmp(name+a-b,target)) ||
            (!strchr(name,'/') && !strcasecmp(base,leaf ? leaf+1 : target))) {
            if (id) { strcpy(p->error,"Ambiguous filename. Include the disc folders."); return 0; }
            id=i;
        }
    }
    if (!id) { snprintf(p->error,128,"Unknown disc file: %.68s",base); return 0; }
    Member *m=p->header.files+id;
    if (m->size) { strcpy(p->error,"Duplicate target in mod ZIP."); return 0; }
    if (!compatible(p->paths[id],data,n)) {
        snprintf(p->error,128,"Unsupported or damaged data: %.64s",base);
        return 0;
    }
    long pos=ftell(p->out);
    if (pos<0 || fwrite(data,1,n,p->out)!=n) { strcpy(p->error,"Could not write mod data."); return 0; }
    m->offset=(uint32_t)pos;
    m->size=n;
    strcpy(m->path,p->paths[id]);
    ++p->count;
    return 1;
}

int mods_install(const char *dir,const char *disc,const char *zip,const char *name,
                 int (*cancelled)(void),char message[128])
{
    char target[PATH_BYTES],part[PATH_BYTES];
    int slot=0;
    while (slot<MOD_SLOTS && locate(dir,slot,target)!=-1) ++slot;
    if (slot==MOD_SLOTS) { strcpy(message,"No free mod slots. Remove a pack first."); return 0; }
    strcpy(message,"Could not prepare mod storage.");
    if (!slot_path(target,dir,slot,1) ||
        snprintf(part,sizeof part,"%s/mod.data.part",dir)>=PATH_BYTES) return 0;
    Install *p=calloc(1,sizeof *p);
    unsigned char *fst=mods_disc_table(disc);
    bool ok=false;
    if (!p || !fst || !paths(fst,p->paths)) goto done;
    p->error=message;
    memcpy(p->header.magic,"MKDDMOD1",8);
    if (!name || !*name) snprintf(p->header.name,MOD_NAME,"Mod %d",slot+1);
    else for (int i=0;i<MOD_NAME-1 && name[i];++i)
        p->header.name[i]=name[i]>=32 && name[i]<=126 ? name[i] : '_';
    p->out=fopen(part,"wb");
    if (!p->out) goto done;
    strcpy(message,"Invalid ZIP. Use stored or deflated game files up to 512 MiB total.");
    ok=!fseek(p->out,sizeof(Header),SEEK_SET) && zip_visit(zip,member,p,cancelled) && p->count;
    if (ok) {
        strcpy(message,"Could not save mod. Check free space.");
        ok=!fseek(p->out,0,SEEK_SET) && fwrite(&p->header,1,sizeof(Header),p->out)==sizeof(Header) &&
           !fflush(p->out) && !fsync(fileno(p->out));
    }
    if (fclose(p->out) || (cancelled && cancelled())) ok=false;
    if (ok) ok=!rename(part,target);
    if (!ok) remove(part);
    else snprintf(message,128,"%d replacement%s installed. Restart for local play.",p->count,p->count==1 ? "" : "s");
done:
    free(p);
    free(fst);
    return ok;
}

/* Virtual DVD addresses lie above the largest accepted image. Files can grow
 * or shrink without moving any original data or touching the executable. */
typedef struct {
    FILE *file;
    uint32_t at,offset,size,original,length;
} Overlay;
static struct {
    FILE *slots[MOD_SLOTS];
    Overlay files[MOD_ENTRIES];
    int count;
    bool patched,used,online;
} mount;
static pthread_mutex_t guard=PTHREAD_MUTEX_INITIALIZER;

void mods_close(void)
{
    for (int i=0;i<MOD_SLOTS;i++) if (mount.slots[i]) fclose(mount.slots[i]);
    memset(&mount,0,sizeof mount);
}

int mods_mount(const char *dir,const char *disc,int bypass)
{
    mods_close();
    char path[PATH_BYTES];
    if (snprintf(path,sizeof path,"%s/mods-stock.once",dir)>=PATH_BYTES) return -1;
    if (!remove(path) || bypass || errno!=ENOENT) return 0;
    unsigned char *fst=NULL;
    Install *p=NULL;
    for (int slot=0;slot<MOD_SLOTS;slot++) {
        if (locate(dir,slot,path)!=1) continue;
        if (!p) {
            p=calloc(1,sizeof *p);
            fst=mods_disc_table(disc);
            if (!p || !fst || !paths(fst,p->paths)) goto fail;
        }
        FILE *file=mount.slots[slot]=fopen(path,"rb");
        if (!file || !header(file,&p->header)) goto fail;
        for (int i=1;i<MOD_ENTRIES;i++) {
            const Member *m=p->header.files+i;
            if (!m->size) continue;
            if (strcmp(m->path,p->paths[i])) goto fail;
            mount.files[i]=(Overlay){file,0,m->offset,m->size,
                                     be32(fst+12*i+4),be32(fst+12*i+8)};
        }
    }
    uint32_t next=MOD_BASE;
    for (int i=1;i<MOD_ENTRIES;i++) {
        Overlay *m=mount.files+i;
        if (!m->file) continue;
        m->at=next;
        next+=(m->size+31u)&~31u;
        if (next>MOD_BASE+MAX_TOTAL+32*MOD_ENTRIES) goto fail;
        ++mount.count;
    }
    free(fst);
    free(p);
    return mount.count;
fail:
    free(fst);
    free(p);
    mods_close();
    return -1;
}

void mods_sync(unsigned char *fst)
{
    if (!mount.count) return;
    pthread_mutex_lock(&guard);
    bool use_mods=!mount.online;
    if (mount.patched!=use_mods) {
        for (int i=1;i<MOD_ENTRIES;i++) {
            const Overlay *m=mount.files+i;
            if (!m->file) continue;
            put32(fst+12*i+4,mount.online ? m->original : m->at);
            put32(fst+12*i+8,mount.online ? m->length : m->size);
        }
        mount.patched=use_mods;
    }
    pthread_mutex_unlock(&guard);
}

int mods_read(uint64_t position,void *out,uint32_t length)
{
    int ok=0;
    pthread_mutex_lock(&guard);
    if (!mount.online) for (unsigned i=1;i<MOD_ENTRIES;i++) {
        const Overlay *m=mount.files+i;
        if (!m->file || position<m->at || position-m->at>=m->size) continue;
        uint32_t skip=(uint32_t)(position-m->at), n=m->size-skip;
        if (length<n) n=length;
        if (length-n>31) break;
        mount.used=true; /* Even a short read may have filled part of guest RAM. */
        ok=!fseek(m->file,m->offset+skip,SEEK_SET) && fread(out,1,n,m->file)==n;
        if (ok && length>n) memset((char *)out+n,0,length-n); /* final DMA padding */
        break;
    }
    if (!ok) memset(out,0,length);
    pthread_mutex_unlock(&guard);
    return ok;
}

/* Serialize the first read against entry into Online Play. Once a replacement
 * reached guest memory, closing the handle cannot evict its cached objects. */
int mods_enter_online(const char *dir)
{
    pthread_mutex_lock(&guard);
    bool dirty=mount.used;
    if (!dirty) mount.online=true;
    pthread_mutex_unlock(&guard);
    if (!dirty) return 1;
    char path[PATH_BYTES];
    if (snprintf(path,sizeof path,"%s/mods-stock.once",dir)>=PATH_BYTES) return -1;
    FILE *f=fopen(path,"wb");
    if (!f) return -1;
    return !fclose(f) ? 0 : -1;
}

int mods_online_safe(void)
{
    pthread_mutex_lock(&guard);
    int ok=!mount.count || (mount.online && !mount.used && !mount.patched);
    pthread_mutex_unlock(&guard);
    return ok;
}

int mods_used(void)
{
    pthread_mutex_lock(&guard);
    int used=mount.used;
    pthread_mutex_unlock(&guard);
    return used;
}

void mods_leave_online(void)
{
    pthread_mutex_lock(&guard);
    mount.online=false;
    pthread_mutex_unlock(&guard);
}
