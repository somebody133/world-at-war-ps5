#pragma once
// A whole game build in one process, as a PS5 title runs it: the player's disc
// or cartridge image and a kit that holds no game in, the title's programs out. What is on
// the way (C++, objects, two images of the program) stays in memory, because a
// PS5 title writes to its disk at about 2 MB a second after the first 2 GB.
#include <atomic>
#include <functional>
#include <string>

namespace build
{
    struct Request
    {
        std::string kit;        // the kit's folder (tools/make_kit.py), an absolute path
        std::string image;      // the disc or cartridge image; it is read where it is and stays there
        std::string title;      // the title's folder, where the programs go
        int jobs = 0;           // compiles at a time; 0 is one for each processor
        std::string keep;       // a folder for what was generated, to compare builds; empty: nothing is kept
        std::string only;       // one program of the recipe by name; empty: all
        std::atomic<bool>* cancel = nullptr;
        std::function<void(const std::string& line)> log;
        // The step, how far it is (total 0 is a step that has no count), and how much of the whole build is done, 0 to 1,
        // which only grows. Called from the compile threads too.
        std::function<void(const std::string& step, int done, int total, double whole)> progress;
    };

    // Nothing in the title's folder changes before every program is made.
    bool Run(const Request& request, std::string& error);
    // Whether the image holds the game this kit builds, which takes a moment.
    bool Check(const std::string& kit, const std::string& image, std::string& error);
}
