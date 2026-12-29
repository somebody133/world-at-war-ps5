// The sound of a headshot in World at War's multiplayer. The match's script
// plays the killer "bullet_impact_headshot_2" (_globallogic, giveKillXP),
// which no zone on the disc has: the lookup says nothing and nothing is heard.
// common_mp has a bullet on a helmet, in three takes the title picks from,
// which nothing else plays.
#include <ppc_recomp_shared.h>
#include "title.h"

#if defined(T_Snd_FindAlias)
#include "kernel/kernel.h"
#include "log.h"
#include "waw_pad_sounds.h"

#include <atomic>
#include <cstring>
#include <mutex>
#include <strings.h>

namespace
{
    constexpr const char kAsked[] = "bullet_impact_headshot_2", kThere[] = "bullet_impact_headshot_helmet";

    uint32_t There(uint8_t* base)
    {
        static std::once_flag once;
        static uint32_t at = 0;
        std::call_once(once, [base] {
            at = kernel::AllocateGuest(sizeof kThere, 16);
            if (at) std::memcpy(base + at, kThere, sizeof kThere);
        });
        return at;
    }
}

GUEST_HOOK(T_Snd_FindAlias)
{
    const uint32_t name = ctx.r3.u32;
    if (!name || strcasecmp(reinterpret_cast<const char*>(base + name), kAsked)) { GUEST_ORIG(T_Snd_FindAlias)(ctx, base); return; }
    const PPCContext asked = ctx;
    GUEST_ORIG(T_Snd_FindAlias)(ctx, base);
    if (ctx.r3.u32) { waw::HeadshotIs(ctx.r3.u32); return; }   // a title with the update's sounds has it
    const uint32_t other = There(base);
    if (!other) return;
    ctx = asked;
    ctx.r3.u64 = other;
    GUEST_ORIG(T_Snd_FindAlias)(ctx, base);
    waw::HeadshotIs(ctx.r3.u32);
}
#endif
