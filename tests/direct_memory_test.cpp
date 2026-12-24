#include "gcn_system.cpp"
#include <cassert>
#include <sys/mman.h>
static size_t allocated, maps;
int64_t sceKernelGetDirectMemorySize(void){return 1LL<<33;}
int32_t sceKernelReserveVirtualRange(void **addr, size_t len, int flags, size_t align) {
    assert(!flags && align==65536);
    void *p=mmap(nullptr,len+align, PROT_NONE, MAP_ANON|MAP_PRIVATE,-1,0);
    if(p==MAP_FAILED) return -1;
    *addr=(void*)((reinterpret_cast<uintptr_t>(p)+align-1)&~(align-1));
    return 0;
}
int32_t sceKernelAllocateDirectMemory(int64_t start,int64_t end,size_t len,size_t align,int type,int64_t *out){
    assert(!start && end==sceKernelGetDirectMemorySize() && type==12 && align==65536 && len%align==0 && len>=align);
    if(len>65536)return -1;
    *out=allocated; allocated+=len;return 0;
}
int32_t sceKernelMapDirectMemory(void **addr,size_t len,int prot,int flags,int64_t phys,size_t align){
    assert(prot==3 && flags==0x90 && align==65536);
    auto p=mmap(*addr,len,prot,MAP_FIXED_NOREPLACE|MAP_PRIVATE|MAP_ANON,-1,0);
    assert(p==*addr);
    memset(p,0xf4,len); ++maps;return 0;
}
int32_t sceKernelMunmap(void *addr,size_t len){return munmap(addr,len);}
int32_t sceKernelReleaseDirectMemory(int64_t,size_t){assert(false); return -1;}
int main(void){
    auto *p=(uint8_t*)plat_reserve(1<<30);assert(p);
    assert(!plat_reserve(1<<30));
    assert(!plat_commit(p+1,65536));
    assert(!plat_commit(p+0x40000000,65536));
    assert(!plat_commit(p,65535));
    assert(plat_commit(p,0x1900000));
    assert(!plat_commit(p,0x1900000));
    assert(plat_commit(p+0x20000000,0x40000));
    assert(maps==404 && allocated==0x1940000);
    for(size_t i=0;i<0x1900000;i++) assert(!p[i]);
    for(size_t i=0;i<0x40000;i++) assert(!p[0x20000000+i]);
    puts("Mock direct memory passed (404 fragmented blocks, out of bounds and duplicate rejected, cleared before guest boot)");
}
