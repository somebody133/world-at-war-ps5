// What a log never says (runtime/log.h): a name, an address or a password once
// told to Hide is gone from every line after, wherever it stands in one, and a
// word too short to be one is left alone.
#include "log.h"

#include <cstdio>

int main()
{
    int bad = 0;
    const auto is = [&](const std::string& got, const char* want) {
        if (got != want) { std::printf("got \"%s\", not \"%s\"\n", got.c_str(), want); bad++; }
    };
    is(mw2log::Cleared("[I] Someone_01 joined"), "[I] Someone_01 joined");
    mw2log::Hide("Someone_01");
    mw2log::Hide("Someone_01");
    mw2log::Hide("friend.example:3074");
    mw2log::Hide("");
    mw2log::Hide("at");
    is(mw2log::Cleared("[I] Someone_01 joined"), "[I] *** joined");
    is(mw2log::Cleared("Someone_01Someone_01 at friend.example:3074"), "****** at ***");
    is(mw2log::Cleared("Someone_0"), "Someone_0");
    // A name made of what replaces it does not go round for ever.
    mw2log::Hide("***");
    is(mw2log::Cleared("Someone_01"), "***");
    std::puts(bad ? "FAILED" : "ok");
    return bad != 0;
}
