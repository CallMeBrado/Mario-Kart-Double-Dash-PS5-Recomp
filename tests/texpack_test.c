/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "texpack.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Tiny ZIP fixtures, with one optional uncompressed DEFLATE block per member. */
static unsigned char zip[4096], directory[2048];
static unsigned pos, dir, files;

static void put(unsigned char *p, unsigned v)
{
    for (int i=0; i<4; ++i) p[i] = v >> (8*i);
}

static unsigned add(const char *name, const unsigned char *data, unsigned n, int deflate)
{
    unsigned length = strlen(name), count = n + (deflate ? 5 : 0);
    unsigned char *h = zip+pos, *d = directory+dir;
    assert(pos+30+length+count < sizeof zip && dir+46+length < sizeof directory);
    uint32_t crc = 0xffffffffu;
    for (unsigned i=0; i<n; ++i) {
        crc ^= data[i];
        for (int j=0; j<8; ++j) crc = (crc>>1) ^ (crc&1 ? 0xedb88320u : 0);
    }
    put(h, 0x04034b50); h[4] = 20; h[8] = deflate ? 8 : 0;
    put(h+14, ~crc); put(h+18, count); put(h+22, n); put(h+26, length);
    memcpy(h+30, name, length);
    put(d, 0x02014b50); d[4] = 20;
    memcpy(d+6, h+4, 26); put(d+42, pos);
    memcpy(d+46, name, length);
    dir += 46+length;
    pos += 30+length;
    if (deflate) {
        zip[pos++] = 1;
        put(zip+pos, n | ((~n & 65535) << 16));
        pos += 4;
    }
    memcpy(zip+pos, data, n);
    pos += n;
    ++files;
    return pos-n;
}

static void save(const char *path)
{
    unsigned char end[22] = {0};
    put(end, 0x06054b50); put(end+8, files | (files<<16));
    put(end+12, dir); put(end+16, pos);
    FILE *f = fopen(path, "wb");
    assert(f && fwrite(zip,1,pos,f)==pos && fwrite(directory,1,dir,f)==dir &&
           fwrite(end,1,sizeof end,f)==sizeof end && !fclose(f));
}

static int cancelled(void) { return 1; }

int main(int argc, char **argv)
{
    assert(argc == 2);
    const char *path = argv[1];
    const char *stem = "tex1_4x4_m_0123456789abcdef_14";
    /* One transparent RGBA pixel. */
    const unsigned char png[] = {
        137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,1,0,0,0,1,8,6,0,0,0,31,
        21,196,137,0,0,0,13,73,68,65,84,120,156,99,96,96,96,96,0,0,0,5,0,1,165,246,
        69,64,0,0,0,0,73,69,78,68,174,66,96,130
    };
    unsigned char dds[164] = {'D','D','S',' '};
    dds[4]=124; dds[12]=dds[16]=4; dds[28]=1; dds[76]=32; dds[80]=4;
    memcpy(dds+84,"DX10",4);
    dds[128]=98; dds[132]=3; dds[140]=1; dds[148]=1;
    unsigned mip = add("GM4/tex1_4x4_m_0123456789abcdef_14_arb_mip1.png",png,sizeof png,1);
    save(path);
    assert(!texpack_validate(path)); /* An orphan mip cannot enable a pack. */
    add("GM4/AiUpscaled/tex1_4x4_m_0123456789abcdef_14.png",png,sizeof png,0);
    add("GM4/A_ReRendered/Items/tex1_4x4_m_0123456789abcdef_14_arb.dds",dds,sizeof dds,1);
    add("GM4/tex1_4x4_0123456789abcdef_0123456789abcdef_9.png",png,sizeof png,0);
    save(path);
    assert(!texpack_validate_until(path,cancelled));
    assert(texpack_validate(path)==2);
    TexPack *p = texpack_open(path);
    assert(texpack_count(p)==2 && texpack_contains(p,stem));
    assert(!texpack_contains(p,"missing"));
    assert(texpack_entries(p)==3 && !texpack_entries(NULL));
    assert(texpack_id(p,stem)==2 && texpack_id(p,"tex1_4x4_m_0123456789abcdef_14_mip1")==3);
    assert(!texpack_id(p,"missing") && !texpack_id(NULL,stem) && !texpack_id(p,NULL));
    assert(!texpack_member_crc(p,"missing") && !texpack_member_crc(NULL,stem));
    assert(texpack_member_crc(p,stem)==0x167e7778u); // selected DDS, not the lower-priority PNG
    unsigned size, group;
    const char *key = texpack_key(p,1,&size,&group);
    assert(key && !strcmp(key,stem) && size==sizeof dds && group==TEXPACK_HUD);
    assert(!texpack_key(p,2,&size,&group) && !size && !group);
    assert(!texpack_key(p,3,NULL,NULL) && !texpack_key(p,~0u,NULL,NULL));
    assert(!texpack_key(NULL,0,NULL,NULL));
    assert(texpack_id(p,texpack_key(p,0,&size,&group))==1);
    assert(size==sizeof png && group==TEXPACK_OTHER);
    size_t n;
    int is_dds;
    unsigned char *bytes = texpack_read(p,stem,&n,&is_dds);
    assert(bytes && is_dds && n==sizeof dds && !memcmp(bytes,dds,n));
    free(bytes);
    bytes = texpack_read(p,"tex1_4x4_m_0123456789abcdef_14_mip1",&n,&is_dds);
    assert(bytes && !is_dds && n==sizeof png && !memcmp(bytes,png,n));
    free(bytes);
    assert(texpack_key(p,1,NULL,NULL)==key);
    texpack_close(p);

    const char *folders[TEXPACK_GROUPS] = {
        [TEXPACK_UI]="Menus/Controller", [TEXPACK_HUD]="Locale/English/HUD",
        [TEXPACK_EFFECT]="Effect/feeling", [TEXPACK_CHARACTER]="KARTS",
        [TEXPACK_COURSE]="CourseLogo", [TEXPACK_OTHER]="NotItems",
        [TEXPACK_LOCALE]="Locale/French/HUD"
    };
    for (unsigned i=0; i<TEXPACK_GROUPS; ++i) {
        char name[128];
        snprintf(name,sizeof name,"GM4\\%s\\tex1_8x8_000000000000000%u_2.png",folders[i],i);
        add(name,png,sizeof png,1);
    }
    save(path);
    p = texpack_open(path);
    assert(texpack_entries(p)==3+TEXPACK_GROUPS && texpack_count(p)==2+TEXPACK_GROUPS);
    for (unsigned i=0; i<TEXPACK_GROUPS; ++i) {
        key = texpack_key(p,3+i,&size,&group);
        assert(texpack_id(p,key)==4+i && size==sizeof png && group==i);
    }
    texpack_close(p);

    zip[mip+40] ^= 1; /* CRC mismatch */
    save(path);
    assert(!texpack_validate(path));
    zip[mip+40] ^= 1;
    zip[26]++; /* Local header disagrees with directory */
    save(path);
    assert(!texpack_validate(path));
    zip[26]--;
    directory[8] = 1; /* Encrypted */
    save(path);
    assert(!texpack_open(path));
    directory[8] = 0;
    put(directory+24,0x7fffffffu); /* Oversized decompression request */
    save(path);
    assert(!texpack_open(path));
    put(directory+24,sizeof png);
    put(directory+42,0xffffffffu); /* Out-of-file member */
    save(path);
    assert(!texpack_open(path));
    put(directory+42,0);
    dds[128]=0; /* Valid CRC, unsupported pixel format. */
    add("tex1_4x4_0102030405060708_14.dds",dds,sizeof dds,0);
    save(path);
    assert(!texpack_validate(path));
    assert(!remove(path));
    puts("Texture ZIP indexing, validation, preload groups, duplicate priority and bounded reads passed.");
}
