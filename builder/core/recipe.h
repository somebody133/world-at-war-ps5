#pragma once
// recipe.txt of a kit: which game, which programs, and how they are named. A
// line is a word and its value; what follows a `program` line is that program's.
#include <cstdint>
#include <map>
#include <string>
#include <vector>

struct Program
{
    std::string name;           // campaign
    std::string executable;     // default.xex: what the system reads out of the image
    std::string sha256;         // of it
    std::string library;        // the runtime, in the kit
    std::string output;         // eboot.bin
    std::string code;           // the hash of the C++ this port was tested with; may be missing
    std::string place;          // game/default.xex: where the runtime wants the file in the title's folder; may be missing
    std::vector<std::string> defines;
    std::map<std::string, std::string> options;     // the system's own lines (System::options)

    std::string Option(const std::string& key) const { const auto at = options.find(key); return at == options.end() ? "" : at->second; }
};

struct Recipe
{
    std::string game;           // Call of Duty: World at War
    std::string shortName;      // World at War
    std::string year;           // 2008
    std::string edition;        // to the player, which version it works with: "USA / Europe disc"
    std::string id;             // to the player, the disc's or cartridge's own number, as System::identify gives it
    std::string companies;      // who the project is not from, the console makers aside: "Activision, Treyarch"
    std::string takes;          // to the player, how long a build takes, once it was timed; may be missing
    const struct System* system = nullptr;
    std::string settings;       // the title's settings file, and the name in it of the image's path
    std::string imageSetting;
    uint64_t files = 0, bytes = 0;      // of the whole game unpacked, its programs aside, to tell a copy that was cut short; may be missing
    bool test = false;          // a copy for testing ("test yes"): the game's debug menu offers to build again. Never in a release
    std::vector<Program> programs;

    bool Load(const std::string& kit, std::string& error);
};

// A text file whole. False when it cannot be read.
bool ReadFile(const std::string& path, std::string& text);
