// The line a bot connects with, filled in from a format (runtime/bot_connect.h).
// The formats here are made up; the game's own is only ever in its memory.
#include "bot_connect.h"

#include <cstdio>
#include <string>

int main()
{
    int bad = 0;
    const auto is = [&](const std::string& got, const std::string& want) {
        if (got != want) { std::printf("got \"%s\", not \"%s\"\n", got.c_str(), want.c_str()); bad++; }
    };
    const auto line = [](const char* format) { return bots::ConnectLine(format, "Alder", "00ff", "aabb", 92); };
    is(line("join \"\\hat\\1\\name\\guest%d\\who\\%s\\where\\%s\\kind\\%d\\end\\2\""),
       "join \"\\hat\\1\\name\\Alder\\who\\00ff\\where\\aabb\\kind\\92\\end\\2\"");
    // Anything else gives no line, and so no bot.
    is(line(""), "");
    is(line("join \"\\who\\%s\\where\\%s\\kind\\%d\""), "");
    is(line("join \"\\name\\guest%d\\who\\%s\\where\\%s\""), "");
    is(line("join \"\\name\\guest%d\\who\\%s\\where\\%s\\kind\\%d\\more\\%s\""), "");
    is(line("join \"\\name\\guest%d\\who\\%d\\where\\%s\\kind\\%d\""), "");
    is(line("join \"\\name\\guest%d\\who\\%s\\where\\%s\\kind\\%x\""), "");
    std::puts(bad ? "FAILED" : "ok");
    return bad != 0;
}
