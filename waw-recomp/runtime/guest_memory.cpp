#include "guest_memory.h"
#include <initializer_list>
#include "log.h"
#include <ppc_config.h>

static_assert(PPC_IMAGE_BASE + PPC_IMAGE_SIZE + PPC_CODE_SIZE * 2 <= guest::kHeapBase,
              "Guest image/function table overlaps the general heap");

#if defined(MW2_PS5)
#  include "ps5/ps5.h"
#  include <unistd.h>
#else
#  include <sys/mman.h>
#  include <unistd.h>
#  include <sys/syscall.h>
#  include <cerrno>
#  include <cstdlib>
#  include <fcntl.h>
#  include <string>
#endif

namespace
{
    uint8_t* g_base = nullptr;
    constexpr uint64_t kSpace = 0x100000000ull;   // full 32-bit guest space
}

uint8_t* guest::Base() { return g_base; }

// The same, for a function of the recompiled code's own target that is handed
// registers and no base (runtime/recomp/ppc_extra_instructions.cpp).
extern "C" uint8_t* mw2_guest_base() { return g_base; }

bool guest::Commit(uint32_t address, uint32_t size)
{
#if defined(MW2_PS5)
    // The image to the end of the general heap is one placed region.
    if (address >= PPC_IMAGE_BASE && uint64_t(address) + size <= kHeapEnd) return true;
    return ps5::memory::Commit(address, size);
#else
    // The reservation is already mapped read/write; pages are backed on touch.
    (void)address; (void)size;
    return true;
#endif
}

// On Linux the whole space is mapped read/write and a page is backed the first
// time it is touched, wherever it is. Windows only backs what is committed, so
// the fault handler commits a reserved page the guest touches: the same
// memory, zeroed, on first use. So does a PlayStation 5, whose anonymous
// mappings come out of a budget smaller than the guest's RAM (ps5/ps5.h).
//
// That includes the first pages. A read through a null guest pointer returns
// zero where the console faults, so a title function whose only hazard is a
// null base needs no guard here: G_GetClientScore (one function in the
// multiplayer) reads level.clients[index].score with level.clients null while
// no game is loaded, which iw4x guards on the PC, and returns 0 on both systems.
bool guest::CommitOnTouch(const void* address)
{
#if defined(MW2_PS5)
    return ps5::memory::CommitOnTouch(address);
#else
    (void)address;
    return false;
#endif
}

namespace
{
    // The physical bank, seen through both of the windows the console gives it.
    //
    // D3D9 forms an address for the command processor as
    // (address & 0x1FFFFFFF) - 0x40000000 -- the same offset in the 0xC0000000
    // window -- and stores it in structures it later reads back itself, the chunk
    // list of a recorded command buffer among them. Here the two windows have to
    // be one piece of memory, or the second is a silent 512 MB of zeroes: the
    // reads succeed, return nothing, and the failure surfaces somewhere else
    // entirely as a count of zero or a null pointer.
    //
    // A shared memory object placed over the reservation twice. Nothing else has
    // to know: a guest pointer through either window is dereferenced as an
    // offset from the base and lands on the same page.
#if defined(MW2_PS5)
    bool ReserveSpace()
    {
        g_base = ps5::memory::Reserve(kSpace);
        return g_base != nullptr;
    }

    // The image, its function table and the general heap are placed here too:
    // the title uses nearly all of it, and a fault for each 64 KB of a level
    // as it loads would be paid for nothing.
    bool MapPhysicalAperture()
    {
        constexpr uint64_t image = PPC_IMAGE_BASE;
        constexpr uint64_t bank[] = { guest::kPhysicalBase, guest::kApertureBase };
        return ps5::memory::Place(guest::kHeapEnd - image, &image, 1) &&
               ps5::memory::Place(guest::kPhysicalEnd - guest::kPhysicalBase, bank, 2);
    }
#else
    bool ReserveSpace()
    {
        // MAP_NORESERVE: address space only, pages allocated on touch.
        g_base = (uint8_t*)mmap(nullptr, kSpace, PROT_READ | PROT_WRITE,
                                MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if (g_base == MAP_FAILED) g_base = nullptr;
        return g_base != nullptr;
    }

    // A file descriptor for the physical bank. memfd_create everywhere it is
    // allowed; on an Android device whose seccomp policy refuses it, an
    // unlinked file in the app's own cache does the same job -- what the two
    // windows need is a descriptor two mappings can share, not a memfd.
    int OpenBankDescriptor()
    {
        int fd = int(syscall(SYS_memfd_create, "mw2-physical", 0));
        if (fd >= 0) return fd;
        // WSL 1 has shared file mappings but no memfd_create syscall.
        // Unlink immediately: the descriptor and mappings alone own the bank.
        if (errno == ENOSYS)
        {
            char path[] = "/tmp/mw3-physical-XXXXXX";
            fd = mkstemp(path);
            if (fd >= 0 && unlink(path) != 0)
            {
                close(fd);
                LOGE("could not unlink physical memory backing file");
                return -1;
            }
            if (fd >= 0) return fd;
        }
        return -1;
    }

    bool MapPhysicalAperture()
    {
        const size_t size = size_t(guest::kPhysicalEnd - guest::kPhysicalBase);
        const int fd = OpenBankDescriptor();
        if (fd < 0) { LOGE("no descriptor for the physical bank"); return false; }
        bool ok = ftruncate(fd, off_t(size)) == 0;
        for (uint32_t window : { guest::kPhysicalBase, guest::kApertureBase })
        {
            if (!ok) break;
            ok = mmap(g_base + window, size, PROT_READ | PROT_WRITE,
                      MAP_SHARED | MAP_FIXED | MAP_NORESERVE, fd, 0) != MAP_FAILED;
        }
        // The mappings keep the memory alive; the descriptor is not needed.
        close(fd);
        return ok;
    }
#endif
}

uint8_t* guest::Initialise()
{
    // Worth a line: an Android 15 device has 16 KB pages, everything else
    // has 4 KB, and the difference decides whether memory protection can
    // work at the granularity the renderer wants (gpu/memory_watch.h).
    LOGI("host pages are %ld bytes", sysconf(_SC_PAGESIZE));
    if (!ReserveSpace())
    {
        LOGE("could not reserve %llu bytes of address space", (unsigned long long)kSpace);
        return nullptr;
    }
    // The bank first: on Windows the rest of the space is only reserved once
    // the views are in place.
    if (!MapPhysicalAperture())
    {
        LOGE("could not alias the physical aperture at %08X", kApertureBase);
        return nullptr;
    }

    const uint32_t funcTableBase = uint32_t(PPC_IMAGE_BASE + PPC_IMAGE_SIZE);
    const uint32_t funcTableSize = uint32_t(PPC_CODE_SIZE * 2);

    // The physical bank is a mapping, committed whole already.
    if (!Commit(uint32_t(PPC_IMAGE_BASE), uint32_t(PPC_IMAGE_SIZE)) ||
        !Commit(funcTableBase, funcTableSize) ||
        !Commit(kHeapBase, kHeapEnd - kHeapBase))
    {
        LOGE("failed to commit guest regions");
        return nullptr;
    }

    LOGI("guest space at host %p", (void*)g_base);
    LOGI("  image      %08X..%08X  (%.1f MB)", uint32_t(PPC_IMAGE_BASE), funcTableBase, PPC_IMAGE_SIZE / 1048576.0);
    LOGI("  func table %08X..%08X  (%.1f MB)", funcTableBase, funcTableBase + funcTableSize, funcTableSize / 1048576.0);
    LOGI("  heap       %08X..%08X  (%.1f MB)", kHeapBase, kHeapEnd, (kHeapEnd - kHeapBase) / 1048576.0);
    LOGI("  physical   %08X..%08X  (%.1f MB)", kPhysicalBase, kPhysicalEnd, (kPhysicalEnd - kPhysicalBase) / 1048576.0);
    LOGI("  aperture   %08X..%08X  (the same memory, second window)",
         kApertureBase, uint32_t(kApertureBase + (kPhysicalEnd - kPhysicalBase)));
    return g_base;
}
