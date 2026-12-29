// World at War's texts in this port's own words (waw_texts.h).
#include "waw_texts.h"

#if defined(WAW_TITLE_MP)
#include "waw_motd.h"
#endif

#include <strings.h>

namespace
{
    struct Text { std::string_view key, text; };
    constexpr Text kOwn[] = {
        { "PLATFORM_XBOX_LIVE", "NOT XBOX LIVE" },
        { "XBOXLIVE_SERVICENAME", "NOT XBOX LIVE" },    // the title of the multiplayer's lobby menu
        // Where the name with a NOT before it would read wrong.
        { "XBOXLIVE_NOTSIGNEDINLIVE", "You need to be signed in to NOT Xbox LIVE." },
        { "XBOXLIVE_MPNOTALLOWED", "This player isn't allowed to play on NOT Xbox LIVE." },
        { "PLATFORM_MISSINGMAP", "You don't have this map." },
        { "PLATFORM_SAVE_UNABLE_TO_ACCESS_DEVICE", "The game couldn't reach its saves." },
    };
    // The keys whose texts stay as they are.
    constexpr std::string_view kKept[] = {
        "XBOXLIVE_GUEST_SIGNIN",            // a sentence around a button's place
        "XBOXLIVE_SYSTEMLINKWARNING",       // the longest; what draws it may have no room for more
    };
    // However it is written: it stays so.
    constexpr std::string_view kName = "Xbox LIVE", kBefore = "NOT ";
}

std::optional<std::string> waw::texts::Own(std::string_view key)
{
#if defined(WAW_TITLE_MP)
    // What the box shows until a message has come, and offline for good.
    if (key == "PLATFORM_NOMOTD") return motd::Today();
#endif
    for (const Text& own : kOwn) if (key == own.key) return std::string(own.text);
    return std::nullopt;
}

std::optional<std::string> waw::texts::Renamed(std::string_view key, std::string_view text)
{
    for (const std::string_view kept : kKept) if (key == kept) return std::nullopt;
    std::string made;
    size_t from = 0;
    for (size_t at = 0; at + kName.size() <= text.size();)
    {
        if (strncasecmp(text.data() + at, kName.data(), kName.size())) { at++; continue; }
        // Changed already: another key can lead to the same text.
        if (!text.substr(0, at).ends_with(kBefore))
        {
            made += text.substr(from, at - from);
            made += kBefore;
            from = at;
        }
        at += kName.size();
    }
    if (made.empty()) return std::nullopt;
    made += text.substr(from);
    return made;
}
