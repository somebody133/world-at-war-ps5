// The headshot's sound (runtime/waw_sound_alias.cpp): another alias where the
// title has none of that name, and only for that one.
#include <ppc_recomp_shared.h>
#include "runtime/title.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cstring>
#include <string>
#include <vector>

static std::vector<uint8_t> g_memory(0x10000);
namespace kernel { uint32_t AllocateGuest(uint32_t, uint32_t) { return 0x8000; } }

static std::string g_has;
static int g_asked = 0;
PPC_FUNC(GUEST_FUNC(T_Snd_FindAlias));
GUEST_ORIGINAL(T_Snd_FindAlias)
{
    g_asked++;
    assert(ctx.r4.u32 == 7);
    ctx.r3.u64 = g_has == reinterpret_cast<const char*>(base + ctx.r3.u32) ? 0x1234 : 0;
    ctx.r4.u64 = 0;
}

static uint32_t Ask(const char* name)
{
    std::strcpy(reinterpret_cast<char*>(&g_memory[0x100]), name);
    PPCContext ctx{};
    ctx.r3.u64 = 0x100;
    ctx.r4.u64 = 7;
    g_asked = 0;
    GUEST_FUNC(T_Snd_FindAlias)(ctx, g_memory.data());
    return ctx.r3.u32;
}

int main()
{
    g_has = "bullet_impact_headshot_helmet";
    assert(Ask("bullet_impact_headshot_2") == 0x1234 && g_asked == 2);
    assert(Ask("bullet_impact_headshot_helmet") == 0x1234 && g_asked == 1);
    assert(Ask("bullet_impact_headshot") == 0 && g_asked == 1);
    assert(Ask("mp_hit_alert") == 0 && g_asked == 1);
    g_has = "bullet_impact_headshot_2";
    assert(Ask("bullet_impact_headshot_2") == 0x1234 && g_asked == 1);
    g_has = "nothing";
    assert(Ask("bullet_impact_headshot_2") == 0 && g_asked == 2);
}
