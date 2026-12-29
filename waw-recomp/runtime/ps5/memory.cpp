// The guest's address space on direct memory (ps5.h).
#ifdef MW2_PS5
#include "ps5.h"
#include "../log.h"

#include <ps5platform/shm.h>

#include <atomic>

namespace
{
    // What the console allocates and maps direct memory in.
    constexpr uint64_t kUnit = 0x10000;
    constexpr size_t kMostPlaced = 8;

    struct Placed { uint64_t from = 0, to = 0; };

    uint8_t* g_space = nullptr;
    uint64_t g_bytes = 0;
    // Read by the fault handler on any thread: an entry is written before the
    // count that makes it seen.
    Placed g_placed[kMostPlaced];
    std::atomic<size_t> g_placedCount{ 0 };
    ps5_shm g_objects[kMostPlaced];
    size_t g_objectCount = 0;

    bool Overlaps(uint64_t from, uint64_t to)
    {
        const size_t count = g_placedCount.load(std::memory_order_acquire);
        for (size_t i = 0; i < count; i++)
            if (from < g_placed[i].to && to > g_placed[i].from) return true;
        return false;
    }
}

uint8_t* ps5::memory::Reserve(uint64_t bytes)
{
    void* base = nullptr;
    if (const int result = ps5_vrange_reserve(bytes, nullptr, kUnit, &base); result != 0 || !base)
    {
        LOGE("ps5: reserving %llu MB of address space: %08X", (unsigned long long)(bytes >> 20), unsigned(result));
        return nullptr;
    }
    g_space = static_cast<uint8_t*>(base);
    g_bytes = bytes;
    return g_space;
}

bool ps5::memory::Place(uint64_t bytes, const uint64_t* offsets, size_t count)
{
    const size_t before = g_placedCount.load(std::memory_order_relaxed);
    if (!g_space || !bytes || bytes % kUnit || !count ||
        before + count > kMostPlaced || g_objectCount == kMostPlaced)
        return false;
    for (size_t i = 0; i < count; i++)
    {
        if (offsets[i] % kUnit || offsets[i] > g_bytes || bytes > g_bytes - offsets[i] ||
            Overlaps(offsets[i], offsets[i] + bytes))
            return false;
        for (size_t j = 0; j < i; j++)
            if (offsets[i] < offsets[j] + bytes && offsets[j] < offsets[i] + bytes) return false;
    }

    ps5_shm& object = g_objects[g_objectCount];
    if (const int result = ps5_shm_create(bytes, &object); result != 0)
    {
        LOGE("ps5: no direct memory for %llu MB: %08X", (unsigned long long)(bytes >> 20), unsigned(result));
        return false;
    }
    g_objectCount++;
    for (size_t i = 0; i < count; i++)
    {
        void* view = nullptr;
        const int result = ps5_shm_map(&object, 0, bytes, g_space + offsets[i], PS5_SHM_READ | PS5_SHM_WRITE,
                                       PS5_SHM_FIXED, &view);
        if (result != 0)
        {
            LOGE("ps5: mapping %llu MB at guest %08llX: %08X", (unsigned long long)(bytes >> 20),
                 (unsigned long long)offsets[i], unsigned(result));
            return false;
        }
        g_placed[before + i] = { offsets[i], offsets[i] + bytes };
        g_placedCount.store(before + i + 1, std::memory_order_release);
    }
    return true;
}

bool ps5::memory::Commit(uint64_t offset, uint64_t bytes)
{
    if (!g_space || offset > g_bytes || bytes > g_bytes - offset) return false;
    if (!bytes) return true;
    // Whole units: the platform layer would leave the rest of one it backs
    // without access, and a touch there would be a second fault for nothing.
    const uint64_t from = offset & ~(kUnit - 1);
    const uint64_t to = (offset + bytes + kUnit - 1) & ~(kUnit - 1);
    if (Overlaps(from, to)) return false;
    return ps5_vrange_commit(g_space + from, to - from, PS5_SHM_READ | PS5_SHM_WRITE) == 0;
}

bool ps5::memory::CommitOnTouch(const void* address)
{
    const uintptr_t at = reinterpret_cast<uintptr_t>(address), base = reinterpret_cast<uintptr_t>(g_space);
    if (!g_space || at < base || at - base >= g_bytes) return false;
    // Two threads that touch a unit at once both come here, and the second
    // finds it backed: committing again keeps what the first has written.
    return Commit(at - base, 1);
}

void ps5::memory::Release()
{
    if (!g_space) return;
    const size_t placed = g_placedCount.exchange(0, std::memory_order_acq_rel);
    for (size_t i = 0; i < placed; i++)
        ps5_shm_unmap(g_space + g_placed[i].from, g_placed[i].to - g_placed[i].from, PS5_SHM_KEEP_RESERVED);
    for (size_t i = 0; i < g_objectCount; i++) ps5_shm_destroy(&g_objects[i]);
    g_objectCount = 0;
    ps5_vrange_release(g_space, g_bytes);
    g_space = nullptr;
    g_bytes = 0;
}
#endif  // MW2_PS5
