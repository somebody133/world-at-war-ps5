// What the PlayStation 5's frame rate log counts and which scene it names
// (runtime/ps5/frame_log.h).
#include "runtime/ps5/frame_log.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cstdio>

int main()
{
    using namespace ps5::frames;
    assert(SceneOf("mak.ff") == "mak" && SceneOf("english\\BER2.FF") == "ber2" && SceneOf("ui.ff") == "menu");
    assert(SceneOf("common.ff").empty() && SceneOf("code_post_gfx.ff").empty() && SceneOf("mak_load.ff").empty());
    assert(SceneOf("mak.bik").empty() && SceneOf(".ff").empty() && SceneOf("").empty());

    // The chip's work: a quarter of the frames take more than half of one.
    Work work, more;
    assert(work.Text() == "GPU not timed");
    for (int i = 0; i < 3; i++) work.Frame(6);
    more.Frame(10);
    work.Add(more);
    std::printf("%s\n", work.Text().c_str());
    assert(work.Text() == "GPU average 7.0 ms, highest 10.0, 25.0% of 4 over 8.3");

    // Ten seconds at 60, and nothing late.
    Tally even(60);
    for (int i = 0; i < 600; i++) even.Frame(1000.0 / 60);
    std::printf("%s\n", even.Text().c_str());
    assert(even.Text() == "average 60.0, lowest second 60.0, longest frame 16.7 ms, 0 late of 600");
    // A second at 30 among them: every frame of it is late.
    Tally dip(60);
    for (int i = 0; i < 120; i++) dip.Frame(1000.0 / 60);
    for (int i = 0; i < 31; i++) dip.Frame(1000.0 / 30);
    for (int i = 0; i < 120; i++) dip.Frame(1000.0 / 60);
    std::printf("%s\n", dip.Text().c_str());
    assert(dip.Text().find("31 late of 271") != std::string::npos);
    assert(Tally(60).Text() == "average 0.0, lowest second 0.0, longest frame 0.0 ms, 0 late of 0");

    // A run: the menu, then a level, then a stop.
    Clock::time_point now{ std::chrono::seconds(100) };
    auto play = [&](int frames) {
        for (int i = 0; i < frames; i++) Shown(3840, 2160, now += std::chrono::microseconds(16683));
    };
    Opened("ui.ff"); play(700);
    Opened("mak.ff"); play(1300);
    now += std::chrono::seconds(4); play(10);
}
