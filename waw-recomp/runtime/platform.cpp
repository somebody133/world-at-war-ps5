#include "platform.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstdio>
#include <cstring>
#include <vector>

#include <climits>
#include <cstdlib>
#include <cstring>
#include <ctime>
#if !defined(MW2_PS5)   // a title is one file: nothing to open, nothing to look up
#include <dlfcn.h>
#endif
// bionic has no execinfo.h: Android's unwinder is reached another way, and
// the backtrace below is written by hand there.
#ifndef MW2_PS5
#include <execinfo.h>
#endif
#include <pthread.h>
#ifdef MW2_PS5
#include <pthread_np.h>
#endif
#include <sched.h>
#include <sys/resource.h>
#include <unistd.h>

void platform::Initialise() {}
#ifdef MW2_PS5
// FreeBSD's thread numbers have nothing to do with the process's: the main
// thread is the one the constructors ran on.
static const int g_firstThread = pthread_getthreadid_np();
uint32_t platform::ThreadId() { return uint32_t(pthread_getthreadid_np()); }
bool platform::IsMainThread() { return pthread_getthreadid_np() == g_firstThread; }
#else
uint32_t platform::ThreadId() { return uint32_t(gettid()); }
bool platform::IsMainThread() { return gettid() == getpid(); }
#endif

void platform::SetThreadName(const char* name)
{
    char shortName[16];
    std::snprintf(shortName, sizeof shortName, "%s", name);
#ifdef MW2_PS5
    pthread_set_name_np(pthread_self(), shortName);
#else
    pthread_setname_np(pthread_self(), shortName);
#endif
}

#ifdef MW2_PS5
// Every thread at the console's one priority until a run there says that a
// thread needs another.
void platform::LowerThreadPriority() {}
void platform::IdleThreadPriority() {}
#else
void platform::LowerThreadPriority() { setpriority(PRIO_PROCESS, static_cast<id_t>(gettid()), 10); }

void platform::IdleThreadPriority()
{
    sched_param none{};
    if (pthread_setschedparam(pthread_self(), SCHED_IDLE, &none) != 0) LowerThreadPriority();
}
#endif

void platform::SetThreadAffinity(ThreadAffinityRole, uint32_t) {}
uint32_t platform::CoreCount(ThreadAffinityRole) { return 0; }

namespace
{
    std::atomic<uint32_t> g_mainThread{ 0 };
}

void platform::NoteMainThread() { g_mainThread = ThreadId(); }

void platform::PlaceMainThread()
{
    if (const uint32_t thread = g_mainThread.exchange(0))
        SetThreadAffinity(ThreadAffinityRole::MainThread, thread);
}

#ifdef MW2_PS5
// _Unwind_Backtrace is in libgcc/libunwind and is what bionic itself uses.
// dladdr turns an address into a library and a symbol where there is one,
// which is enough to tell "crashed in the driver" from "crashed in the
// recompiled code" -- the two that matter here.
#include <unwind.h>
#include "unwind_guard.h"

namespace
{
    // taken is volatile: a fault in the walk leaves it by siglongjmp
    // (unwind_guard.h), and what was taken before it is still printed.
    struct Frames { void** at; volatile int taken; int room; };

    _Unwind_Reason_Code TakeFrame(_Unwind_Context* context, void* argument)
    {
        auto* frames = static_cast<Frames*>(argument);
        const uintptr_t pc = _Unwind_GetIP(context);
        if (!pc) return _URC_NO_REASON;
        const int taken = frames->taken;
        if (taken >= frames->room) return _URC_END_OF_STACK;
        frames->at[taken] = reinterpret_cast<void*>(pc);
        frames->taken = taken + 1;
        return _URC_NO_REASON;
    }
}

void platform::PrintBacktrace(const char* why, char level)
{
    void* addresses[64];
    Frames frames{ addresses, 0, 64 };
    const bool whole = unwind_guard::Run([&] { _Unwind_Backtrace(&TakeFrame, &frames); });
    std::fprintf(stderr, "\n[%c] ---- %s (%d frames) ----\n", level, why, int(frames.taken));
    for (int i = 0; i < frames.taken; i++)
    {
#ifdef MW2_PS5
        // An address of the linked ELF, for llvm-symbolizer.
        std::fprintf(stderr, "[%c]  #%02d %p\n", level, i, addresses[i]);
#else
        Dl_info info{};
        if (dladdr(addresses[i], &info) && info.dli_fname)
        {
            const char* file = std::strrchr(info.dli_fname, '/');
            file = file ? file + 1 : info.dli_fname;
            const uintptr_t offset = uintptr_t(addresses[i]) - uintptr_t(info.dli_fbase);
            if (info.dli_sname)
                std::fprintf(stderr, "[%c]  #%02d %s+0x%zx (%s)\n", level, i, info.dli_sname,
                             size_t(uintptr_t(addresses[i]) - uintptr_t(info.dli_saddr)), file);
            else
                std::fprintf(stderr, "[%c]  #%02d %s+0x%zx\n", level, i, file, size_t(offset));
        }
        else
        {
            std::fprintf(stderr, "[%c]  #%02d %p\n", level, i, addresses[i]);
        }
#endif
    }
    if (!whole)
        std::fprintf(stderr, "[%c]  the walk ended on a fault in the unwinder (a return address that failed"
                             " its pointer check, case C0062)\n", level);
    std::fprintf(stderr, "[%c] --------------------------------\n", level);
    std::fflush(stderr);
}
#else
void platform::PrintBacktrace(const char* why, char level)
{
    void* frames[64];
    const int n = backtrace(frames, 64);
    std::fprintf(stderr, "\n[%c] ---- %s (%d frames) ----\n", level, why, n);
    std::fflush(stderr);
    backtrace_symbols_fd(frames, n, 2);
    std::fprintf(stderr, "[%c] --------------------------------\n", level);
    std::fflush(stderr);
}
#endif

namespace
{
    struct ThreadStart { void (*body)(void*); void* argument; const char* name; };

    void* RunThread(void* raw)
    {
        ThreadStart start = *static_cast<ThreadStart*>(raw);
        delete static_cast<ThreadStart*>(raw);
        if (start.name) platform::SetThreadName(start.name);
        start.body(start.argument);
        return nullptr;
    }
}

bool platform::StartThread(void (*body)(void*), void* argument, size_t stackBytes,
                           const char* name)
{
    pthread_attr_t attributes;
    if (pthread_attr_init(&attributes) != 0) return false;
    pthread_attr_setdetachstate(&attributes, PTHREAD_CREATE_DETACHED);
    if (stackBytes)
    {
        // Rounded up to a page, and never below what the platform insists on.
        const size_t page = size_t(sysconf(_SC_PAGESIZE));
        size_t wanted = (stackBytes + page - 1) & ~(page - 1);
#ifdef PTHREAD_STACK_MIN
        if (wanted < size_t(PTHREAD_STACK_MIN)) wanted = size_t(PTHREAD_STACK_MIN);
#endif
        pthread_attr_setstacksize(&attributes, wanted);
    }
    auto* start = new ThreadStart{ body, argument, name };
    pthread_t thread{};
    const int made = pthread_create(&thread, &attributes, &RunThread, start);
    pthread_attr_destroy(&attributes);
    if (made != 0)
    {
        delete start;
        // A smaller stack is worth trying before giving up: a device short of
        // address space would rather have the thread than the headroom.
        pthread_t fallback{};
        auto* retry = new ThreadStart{ body, argument, name };
        if (pthread_create(&fallback, nullptr, &RunThread, retry) != 0)
        {
            delete retry;
            return false;
        }
        pthread_detach(fallback);
    }
    return true;
}

uintptr_t platform::ThreadClock()
{
    clockid_t clock;
    if (pthread_getcpuclockid(pthread_self(), &clock) != 0) return 0;
    // Shifted past 0, which says there is none.
    return uintptr_t(uint32_t(clock)) + 1;
}

bool platform::ThreadTime(uintptr_t clock, uint64_t& nanoseconds)
{
    timespec time;
    if (!clock || clock_gettime(clockid_t(uint32_t(clock - 1)), &time) != 0) return false;
    nanoseconds = uint64_t(time.tv_sec) * 1000000000u + uint64_t(time.tv_nsec);
    return true;
}

bool platform::ThreadReadyTime(uint32_t id, uint64_t& nanoseconds)
{
    // "time on a processor, time waiting on a run queue, timeslices".
    char path[64];
    std::snprintf(path, sizeof path, "/proc/self/task/%u/schedstat", id);
    std::FILE* file = std::fopen(path, "r");
    if (!file) return false;
    unsigned long long ran = 0, ready = 0;
    const bool read = std::fscanf(file, "%llu %llu", &ran, &ready) == 2;
    std::fclose(file);
    nanoseconds = ready;
    return read;
}

bool platform::ProcessorLoad(Load& load)
{
    timespec time;
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &time) != 0) return false;
    load.process = uint64_t(time.tv_sec) * 1000000000u + uint64_t(time.tv_nsec);
    // The first line sums every processor thread, in ticks of USER_HZ.
    std::FILE* stat = std::fopen("/proc/stat", "r");
    if (!stat) return false;
    unsigned long long user = 0, nice = 0, system = 0, idle = 0, iowait = 0, irq = 0, softirq = 0, steal = 0;
    const int read = std::fscanf(stat, "cpu %llu %llu %llu %llu %llu %llu %llu %llu", &user, &nice, &system, &idle,
                                 &iowait, &irq, &softirq, &steal);
    std::fclose(stat);
    if (read < 4) return false;
    const uint64_t tick = 1000000000u / uint64_t(sysconf(_SC_CLK_TCK));
    load.total = (user + nice + system + idle + iowait + irq + softirq + steal) * tick;
    load.busy = load.total - (idle + iowait) * tick;
    return true;
}

namespace
{
    // A "Name: N kB" line of a /proc file, in bytes.
    uint64_t Kilobytes(const char* path, const char* name)
    {
        std::FILE* file = std::fopen(path, "r");
        if (!file) return 0;
        const size_t length = std::strlen(name);
        char line[256];
        uint64_t bytes = 0;
        while (std::fgets(line, sizeof line, file))
            if (!std::strncmp(line, name, length) && line[length] == ':')
            {
                bytes = std::strtoull(line + length + 1, nullptr, 10) << 10;
                break;
            }
        std::fclose(file);
        return bytes;
    }
}

platform::Memory platform::MemoryState()
{
    Memory memory;
    memory.usable = Kilobytes("/proc/meminfo", "MemTotal");
    memory.free = Kilobytes("/proc/meminfo", "MemAvailable");
    memory.processPeak = Kilobytes("/proc/self/status", "VmHWM");
    return memory;
}

#ifdef MW2_PS5
void* platform::OpenLibrary(const char*) { return nullptr; }
void* platform::LoadedLibrary(const char*) { return nullptr; }
void* platform::Symbol(void*, const char*) { return nullptr; }
#else
void* platform::OpenLibrary(const char* path) { return dlopen(path, RTLD_NOW | RTLD_LOCAL); }
void* platform::LoadedLibrary(const char* name) { return dlopen(name, RTLD_NOW | RTLD_NOLOAD); }
void* platform::Symbol(void* library, const char* name) { return dlsym(library, name); }
#endif

