// World at War's texts in this port's own words (runtime/waw_texts.h), and the
// lookup that answers with them (runtime/waw_menu_text.cpp). The texts here are
// made up.
#include <ppc_recomp_shared.h>
#include "runtime/title.h"
#include "runtime/waw_texts.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cstring>
#include <string>
#include <vector>

static std::vector<uint8_t> g_memory(0x10000);
static uint32_t g_next = 0x8000, g_answer = 0;
static int g_asked = 0;
namespace kernel
{
    uint32_t AllocateGuest(uint32_t size, uint32_t) { const uint32_t at = g_next; g_next += (size + 15) & ~15u; return at; }
}
PPC_FUNC(GUEST_FUNC(T_SEH_FindText));
GUEST_ORIGINAL(T_SEH_FindText) { g_asked++; ctx.r3.u64 = g_answer; }

static uint32_t Ask(const char* key)
{
    std::strcpy(reinterpret_cast<char*>(&g_memory[0x100]), key);
    PPCContext ctx{};
    ctx.r3.u64 = 0x100;
    GUEST_FUNC(T_SEH_FindText)(ctx, g_memory.data());
    return ctx.r3.u32;
}
static std::string At(uint32_t at) { return reinterpret_cast<const char*>(&g_memory[at]); }

int main()
{
    using waw::texts::Renamed;
    assert(Renamed("A", "Join XBOX LIVE now") == "Join NOT XBOX LIVE now");
    assert(Renamed("A", "Xbox LIVE is not xbox live.") == "NOT Xbox LIVE is not NOT xbox live.");
    assert(!Renamed("A", "NOT Xbox LIVE") && !Renamed("A", "Xbox LIV") && !Renamed("A", ""));
    assert(Renamed("A", "NOT Xbox LIVE, Xbox LIVE") == "NOT Xbox LIVE, NOT Xbox LIVE");
    assert(!Renamed("XBOXLIVE_GUEST_SIGNIN", "Xbox LIVE &&1"));

    // One text two keys share: each has the same copy, and it stays the disc's.
    std::strcpy(reinterpret_cast<char*>(&g_memory[0x1000]), "On Xbox LIVE");
    g_answer = 0x1000;
    const uint32_t first = Ask("ONE");
    assert(first != 0x1000 && At(first) == "On NOT Xbox LIVE" && Ask("TWO") == first && Ask("ONE") == first);
    assert(At(0x1000) == "On Xbox LIVE");
    std::strcpy(reinterpret_cast<char*>(&g_memory[0x1100]), "Back");
    g_answer = 0x1100;
    assert(Ask("THREE") == 0x1100);
    g_answer = 0;                          // the title has no such text
    assert(Ask("FOUR") == 0);
    // The port's own do not ask the title.
    const int asked = g_asked;
    assert(At(Ask("XBOXLIVE_SERVICENAME")) == "NOT XBOX LIVE" && g_asked == asked);
    PPCContext ctx{};
    GUEST_FUNC(T_SEH_FindText)(ctx, g_memory.data());
    assert(ctx.r3.u32 == 0);
}
