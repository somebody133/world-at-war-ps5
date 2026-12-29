#pragma once
#include <cstddef>
#include <string>
#include <string_view>

// The line a bot joins a server with. Its wording is the game's own, which its
// server reads back; it is taken from the player's copy at run time, and nothing
// of it is kept here (bots.cpp, Join).
namespace bots
{
    // `format` is the game's: a command, and behind it settings in the form
    // \key\value. What `name` has as its value there gives way to this bot's
    // name; the conversions behind it are, in this order, its xuid (%s), its
    // network address (%s) and the protocol (%d). Empty when it is anything else.
    inline std::string ConnectLine(std::string_view format, std::string_view name, std::string_view xuid,
                                   std::string_view address, unsigned protocol)
    {
        constexpr std::string_view kName = "\\name\\";
        const size_t key = format.find(kName);
        if (key == format.npos) return {};
        const size_t value = key + kName.size(), end = format.find('\\', value);
        if (end == format.npos || format.substr(0, value).find('%') != format.npos) return {};
        std::string line(format.substr(0, value));
        line += name;
        int given = 0;
        for (size_t at = end; at < format.size(); at++)
        {
            if (format[at] != '%') { line += format[at]; continue; }
            const char kind = ++at < format.size() ? format[at] : 0;
            if (given > 2 || kind != (given == 2 ? 'd' : 's')) return {};
            if (given == 2) line += std::to_string(protocol);
            else line += given ? address : xuid;
            given++;
        }
        return given == 3 ? line : std::string();
    }
}
