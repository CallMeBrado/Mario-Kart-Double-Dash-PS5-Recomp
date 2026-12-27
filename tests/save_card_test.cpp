// SPDX-License-Identifier: GPL-3.0-or-later
#include "save_card.h"
#include "hw/memcard.h"
#include "runtime.h"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <unistd.h>

namespace fs=std::filesystem;
bool g_log_enabled[LOG_COUNT]{};
void log_msg(LogCat,const char*,...) {}

static bool fail_sync;
static unsigned syncs;
static fs::path unfinished;
extern "C" int __real_fsync(int);
extern "C" int __wrap_fsync(int fd) {
    ++syncs;
    // A kill before this sync must not leave the final name behind.
    assert(unfinished.empty() || !fs::exists(unfinished));
    return fail_sync ? -1 : __real_fsync(fd);
}

static std::string read_all(const fs::path &p) {
    std::ifstream f(p,std::ios::binary);
    assert(f);
    return {std::istreambuf_iterator<char>(f),{}};
}
static MemCard boot(const fs::path &root,int id,bool ok=true) {
    const char *path=save_card::select_profile(root.c_str(),id);
    assert(path && !save_card::ready());
    MemCard card(path,4);
    assert(save_card::ready()==ok);
    return card;
}

// Exercise real EXI program and status commands in a free data block.
static unsigned program(MemCard &card,uint8_t value) {
    card.select();
    for (auto byte:{0xf2,0,0x50,0,0,int(value)}) card.transfer(byte,false);
    assert(card.deselect());
    card.select();
    card.transfer(0x83,false);
    auto status=card.transfer(0,true);
    card.deselect();
    return status;
}

static void sector_write(const fs::path &root,bool fail) {
    auto card=boot(root,3);
    auto path=root/"profiles/00000003/memcard_a.raw";
    auto previous=read_all(path);
    unsigned start=syncs;
    card.select();
    for (int b:{0xf1,0,0x50}) card.transfer(b,false);
    assert(card.deselect());
    assert(read_all(path)==previous);
    std::string expected=previous;
    for (unsigned page=0;page<64;page++) {
        unsigned a=0xa000+128*page;
        card.select();
        for (unsigned b:{0xf2u,0u,a>>9,(a>>7)&3u,0u}) card.transfer(b,false);
        for (unsigned i=0;i<128;i++) {
            uint8_t byte=uint8_t(i+page+fail);
            card.transfer(byte,false);
            expected[a+i]=char(byte);
        }
        fail_sync=fail && page==63;
        assert(card.deselect());
        card.select();
        card.transfer(0x83,false);
        assert(card.transfer(0,true)==(fail_sync ? 0x49 : 0x41));
        card.deselect();
        assert(syncs==start+(page==63));
        if (page==62) assert(read_all(path)==previous);
    }
    fail_sync=false;
    assert(expected!=previous && read_all(path)==(fail ? previous : expected));
    if (fail) {
        card.flush();
        assert(read_all(path)==expected);
    }
}

int main() {
    char pattern[]="build/tests/cards-XXXXXX";
    if (!mkdtemp(pattern)) return 1;
    const fs::path root=pattern;
    assert(!save_card::select_profile(root.c_str(),-1));
    assert(!save_card::select_profile(root.c_str(),255));
    sector_write(root,false);
    sector_write(root,true);
    auto a=root/"profiles/00000011/memcard_a.raw";
    auto b=root/"profiles/00000022/memcard_a.raw";
    auto legacy=root/"memcard_a.raw";
    auto backup=a.string()+".bak";
    MemCard card=boot(root,17);
    assert(fs::file_size(a)==524288 && !fs::exists(legacy));
    assert(program(card,42)==0x41);
    auto saved=read_all(a);
    assert(saved[0xa000]==42);
    fs::rename(a,legacy); // simulate an installation from before profiles

    // Interrupted import after claiming the old card must not leak it
    // to a different user, even if they launch before the retry.
    assert(fs::create_directory(a.string()+".tmp"));
    unfinished=root/"profiles/legacy-owner";
    const unsigned claimed=syncs;
    boot(root,17,false);
    assert(syncs==claimed+1 && fs::file_size(unfinished)==8);
    unfinished.clear();
    assert(!fs::exists(a) && read_all(legacy)==saved);
    auto other=boot(root,34);
    assert(read_all(b)!=saved && program(other,19)==0x41);
    auto second=read_all(b);
    assert(fs::remove(a.string()+".tmp"));
    card=boot(root,17);
    std::ofstream(root/"save-test.once").close();
    card=boot(root,17);
    assert(!fs::exists(root/"save-test.once"));
    assert(read_all(root/"save-test.log")==
           "valid=1 current_match=1 backup_match=1 legacy_owner=1 legacy_match=1\n");
    assert(read_all(a)==saved && program(card,74)==0x41);
    auto updated=read_all(a);
    assert(updated[0xa000]==74 && read_all(legacy)==saved);
    card=boot(root,17);
    assert(read_all(a)==updated && read_all(backup)==updated);
    fail_sync=true;
    assert(program(card,88)&8);
    assert(read_all(a)==updated && !fs::exists(a.string()+".tmp"));
    fail_sync=false;
    card.flush();
    assert(read_all(a)[0xa000]==88);
    assert(read_all(backup)==updated);
    fs::remove(a);
    boot(root,17);
    assert(read_all(a)==updated);

    // A torn or unreadable file never authorizes a fresh format.
    auto damaged=updated;
    damaged[10]^=1;
    std::ofstream(a,std::ios::binary)<<damaged;
    boot(root,17,false);
    assert(read_all(a)==damaged && read_all(backup)==updated);
    fs::resize_file(a,20);
    boot(root,17,false);
    assert(fs::file_size(a)==20 && read_all(backup)==updated);
    boot(root,34);
    assert(read_all(b)==second && read_all(legacy)==saved);
    fs::remove_all(root);
    puts("Per-user EXI cards, one-time import, short reads, failed sync and backup checks passed.");
}
