// Names to addresses through the console's own resolver (ps5.h). A title's
// getaddrinfo refuses every name: the SDK links it to a stand-in, since the
// module with the real one is not loaded for titles. The calls and their
// arguments are those PS5_RetroArch's src/net_shims.c (GPL-3.0-or-later) runs
// with.
#ifdef MW2_PS5
#include "ps5.h"
#include "../log.h"

#include <arpa/inet.h>

#include <cstdio>
#include <mutex>

extern "C"
{
    int sceNetInit(void);
    int sceNetPoolCreate(const char* name, int size, int flags);
    int sceNetResolverCreate(const char* name, int pool, int flags);
    int sceNetResolverStartNtoa(int resolver, const char* host, uint32_t* address, int timeoutMicroseconds, int retries, int flags);
    int sceNetResolverDestroy(int resolver);
}

bool ps5::Lookup(const std::string& host, uint32_t& address)
{
    // An address written out needs nobody's answer.
    unsigned part[4];
    char end;
    if (std::sscanf(host.c_str(), "%u.%u.%u.%u%c", &part[0], &part[1], &part[2], &part[3], &end) == 4 &&
        part[0] < 256 && part[1] < 256 && part[2] < 256 && part[3] < 256)
    {
        address = htonl(part[0] << 24 | part[1] << 16 | part[2] << 8 | part[3]);
        return true;
    }

    // One lookup at a time; the pool is made once and kept.
    static std::mutex lock;
    static int pool = -1;
    std::lock_guard held(lock);
    if (pool < 0)
    {
        const int started = sceNetInit();   // refused when it already is, which is as good
        pool = sceNetPoolCreate("waw-dns", 16 * 1024, 0);
        if (pool < 0) { LOGE("ps5: no memory for name lookups (%08X, %08X)", unsigned(started), unsigned(pool)); return false; }
    }
    const int resolver = sceNetResolverCreate("waw", pool, 0);
    if (resolver < 0) { LOGE("ps5: no resolver for name lookups (%08X)", unsigned(resolver)); return false; }
    const int answer = sceNetResolverStartNtoa(resolver, host.c_str(), &address, 5 * 1000 * 1000, 2, 0);
    sceNetResolverDestroy(resolver);
    if (answer < 0) LOGE("ps5: the console could not look up the friend's address (%08X)", unsigned(answer));
    return answer >= 0;
}
#endif  // MW2_PS5
