// SPDX-License-Identifier: GPL-3.0-or-later
// PS5 host services for gcn-recomp. No POSIX crash handler or process relaunch.
#include "platform.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <ps5platform/kernel.h>
#include <pthread.h>
#include <sys/stat.h>
#include <unistd.h>

// cpu.cpp reserves 1 GiB once, then commits MEM1 and the locked cache in
// ascending order before starting any threads. Keep the hole inaccessible.
// Direct-memory mapping follows Pokopia's horizon/heap_sparse_orbis.c.
static uintptr_t next_address, reserve_end;

void *plat_reserve(size_t n, void *at) {
    if (reserve_end || !n || n % PS5_KERNEL_DIRECT_ALIGNMENT) return nullptr;
    void *p = at;
    if (sceKernelReserveVirtualRange(&p, n, 0, PS5_KERNEL_DIRECT_ALIGNMENT)) return nullptr;
    if (at && p != at) {
        sceKernelMunmap(p, n);
        return nullptr;
    }
    next_address = reinterpret_cast<uintptr_t>(p);
    reserve_end = next_address + n;
    return p;
}

bool plat_commit(void *p, size_t size) {
    constexpr size_t granule = PS5_KERNEL_DIRECT_ALIGNMENT;
    constexpr int no_overwrite = 0x80;
    constexpr int access = PS5_KERNEL_PROT_CPU_READ | PS5_KERNEL_PROT_CPU_WRITE;
    uintptr_t address = reinterpret_cast<uintptr_t>(p);
    if (!p || !size || address % granule || size % granule || address < next_address ||
        address >= reserve_end || size > reserve_end - address) return false;
    const int64_t limit = sceKernelGetDirectMemorySize();
    while (size) {
        // Fragmented direct memory can still back contiguous virtual pages.
        int64_t physical;
        size_t bytes = size;
        while (sceKernelAllocateDirectMemory(0, limit, bytes, granule,
                                             PS5_KERNEL_DIRECT_TYPE_CPU, &physical)) {
            if (bytes == granule) return false;
            bytes = (bytes / (2 * granule)) * granule;
        }
        void *requested = reinterpret_cast<void *>(address);
        void *mapped = requested;
        int rc = sceKernelMunmap(requested, bytes);
        if (!rc)
            rc = sceKernelMapDirectMemory(&mapped, bytes, access,
                PS5_KERNEL_MAP_FIXED | no_overwrite, physical, granule);
        if (rc || mapped != requested) {
            if (!rc) sceKernelMunmap(mapped, bytes);
            sceKernelReleaseDirectMemory(physical, bytes);
            return false;
        }
        std::memset(mapped, 0, bytes);
        address += bytes;
        next_address = address;
        size -= bytes;
    }
    return true;
}

extern "C" void reports_fatal(const char *message);
void plat_record_fatal(const char *msg) {
    reports_fatal(msg);
    if (auto f = fopen("/data/mkdd/fatal.txt", "w")) {
        fprintf(f, "%s\n", msg);
        fclose(f);
    }
}

void plat_backtrace_print() {}
void plat_exit_now(int status) { _exit(status); }
void plat_thread_role(ThreadRole, const char *) {}

bool plat_thread_start(void *(*fn)(void *), void *arg, size_t stack_size) {
    pthread_attr_t attr;
    if (pthread_attr_init(&attr)) return false;
    // The Linux implementation uses 64 MiB of reserved address space per
    // thread. Bound committed memory on the console.
    if (stack_size > (4u << 20)) stack_size = 4u << 20;
    pthread_t tid;
    bool ok = !pthread_attr_setstacksize(&attr, stack_size) &&
              !pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED) &&
              !pthread_create(&tid, &attr, fn, arg);
    pthread_attr_destroy(&attr);
    return ok;
}
void plat_thread_exit() { pthread_exit(nullptr); __builtin_unreachable(); }
long plat_utc_offset_seconds() { return 0; }

struct PlatFile { int fd; };
bool plat_readable(const char *path) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return false;
    close(fd);
    return true;
}
PlatFile *plat_open_read(const char *path) {
    int fd = open(path, O_RDONLY);
    return fd < 0 ? nullptr : new PlatFile{fd};
}

bool plat_read_at(PlatFile *f, uint64_t offset, void *dst, uint32_t n) {
    if (!f) return false;
    for (uint32_t done = 0; done < n;) {
        ssize_t count = pread(f->fd, (uint8_t*)dst + done, n - done, offset + done);
        if (count <= 0) return false;
        done += (uint32_t)count;
    }
    return true;
}

void plat_make_dirs(const std::string& dir) { mkdir(dir.c_str(), 0755); }
bool plat_replace_file(const char *from, const char *to) { return rename(from, to) == 0; }
