#pragma once
// World at War's texts that this port has its own words for. There is no Xbox
// LIVE behind these menus, and they are not to say so. The disc's files stay
// as they are: the lookup by key (waw_menu_text.cpp) answers with these.
#include <optional>
#include <string>
#include <string_view>

namespace waw::texts
{
    // The whole text of a key, where it is the port's own.
    std::optional<std::string> Own(std::string_view key);
    // The title's text for `key` with the names in it that this port changes
    // changed, none of its sentences being repeated here. Nothing when it has
    // none, or the key's text is to stay.
    std::optional<std::string> Renamed(std::string_view key, std::string_view text);
}
