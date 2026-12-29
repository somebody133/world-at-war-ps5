// World at War's lookup of a text by its key, which answers with this port's
// own words where it has some (waw_texts.h).
#include <ppc_recomp_shared.h>
#include "title.h"

#include "kernel/kernel.h"
#include "log.h"
#include "waw_texts.h"

#include <cstring>
#include <map>
#include <mutex>
#include <string>

namespace
{
    // In the title's memory, where it stays: a menu keeps the pointer while it
    // draws, and asks again at every draw. There are only so many texts.
    uint32_t Placed(uint8_t* base, const std::string& text, const char* key)
    {
        static std::mutex lock;
        static std::map<std::string, uint32_t> placed;
        std::lock_guard guard(lock);
        uint32_t& at = placed[text];
        if (at) return at;
        at = kernel::AllocateGuest(uint32_t(text.size()) + 1, 16);
        if (!at) return 0;
        std::memcpy(base + at, text.c_str(), text.size() + 1);
        return at;
    }
}

GUEST_HOOK(T_SEH_FindText)
{
    const char* key = ctx.r3.u32 ? reinterpret_cast<const char*>(base + ctx.r3.u32) : nullptr;
    if (key)
        if (const auto own = waw::texts::Own(key))
            if (const uint32_t at = Placed(base, *own, key)) { ctx.r3.u64 = at; return; }
    GUEST_ORIG(T_SEH_FindText)(ctx, base);
    if (!key || !ctx.r3.u32) return;
    if (const auto renamed = waw::texts::Renamed(key, reinterpret_cast<const char*>(base + ctx.r3.u32)))
        if (const uint32_t at = Placed(base, *renamed, key)) ctx.r3.u64 = at;
}
