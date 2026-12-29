#pragma once
// A stand-in for the payload SDK's ps5platform/shm.h on Linux: the calls
// runtime/ps5/memory.cpp makes, as that header documents them, over a memfd and
// PROT_NONE. As strict as the console where a mistake would only show there:
// 64 KB units, and a reservation that is not readable until it is committed.
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <set>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

struct ps5_shm { int64_t direct_start; size_t bytes; };
#define PS5_SHM_READ 0x1
#define PS5_SHM_WRITE 0x2
#define PS5_SHM_FIXED 0x1u
#define PS5_SHM_KEEP_RESERVED 0x2u
#define PS5_SHM_BAD_REQUEST ((int)0x80ff0102)

namespace fake
{
    inline constexpr size_t kUnit = 0x10000;
    inline std::mutex g_lock;
    inline std::set<uintptr_t> g_units;     // committed
    inline size_t g_directLeft = SIZE_MAX;  // a test's budget
}

inline int ps5_shm_create(size_t bytes, ps5_shm* shm)
{
    if (!shm || !bytes) return PS5_SHM_BAD_REQUEST;
    bytes = (bytes + fake::kUnit - 1) & ~(fake::kUnit - 1);
    if (bytes > fake::g_directLeft) return -1;
    const int fd = int(syscall(SYS_memfd_create, "direct", 0));
    if (fd < 0 || ftruncate(fd, off_t(bytes)) != 0) return -1;
    fake::g_directLeft -= fake::g_directLeft == SIZE_MAX ? 0 : bytes;
    *shm = { fd, bytes };
    return 0;
}
inline void ps5_shm_destroy(ps5_shm* shm) { close(int(shm->direct_start)); *shm = {}; }
inline int ps5_shm_map(const ps5_shm* shm, size_t offset, size_t bytes, void* address, int protection,
                       unsigned flags, void** view)
{
    if (!(flags & PS5_SHM_FIXED) || uintptr_t(address) % 0x4000 || offset + bytes > shm->bytes) return PS5_SHM_BAD_REQUEST;
    *view = mmap(address, bytes, protection, MAP_SHARED | MAP_FIXED, int(shm->direct_start), off_t(offset));
    return *view == MAP_FAILED ? -1 : 0;
}
inline int ps5_shm_unmap(void* view, size_t bytes, unsigned)
{
    return mmap(view, bytes, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED | MAP_NORESERVE, -1, 0) == MAP_FAILED;
}
inline int ps5_vrange_reserve(size_t bytes, void*, size_t alignment, void** base)
{
    auto* at = static_cast<uint8_t*>(mmap(nullptr, bytes + alignment, PROT_NONE,
                                          MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
    if (at == MAP_FAILED) return -1;
    *base = reinterpret_cast<void*>((uintptr_t(at) + alignment - 1) & ~(alignment - 1));
    return 0;
}
inline int ps5_vrange_release(void* base, size_t bytes)
{
    std::lock_guard lock(fake::g_lock);
    fake::g_units.clear();
    return munmap(base, bytes);
}
inline int ps5_vrange_commit(void* address, size_t bytes, int protection)
{
    std::lock_guard lock(fake::g_lock);
    const uintptr_t from = uintptr_t(address) & ~(fake::kUnit - 1);
    for (uintptr_t unit = from; unit < uintptr_t(address) + bytes; unit += fake::kUnit)
    {
        fake::g_units.insert(unit);
        if (mprotect(reinterpret_cast<void*>(unit), fake::kUnit, protection) != 0) return -1;
    }
    return 0;
}
