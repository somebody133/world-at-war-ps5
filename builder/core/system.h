#pragma once
// A console whose games the builder makes: how a program is read out of what
// the player has, and how it becomes C or C++. Everything after that (compile,
// link, sign, install) and the screens are the same for all of them. A new
// console is a folder in systems/ and a line in systems/systems.cpp.
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

struct Program;     // recipe.h

using Tree = std::map<std::string, std::string>;    // file name -> contents: the .c and .cpp are compiled, the rest is there to include

struct Translation
{
    Tree tree;
    std::map<std::string, std::string> notes;       // what else is worth keeping to compare builds; no part of the code
    std::string summary;                            // for the log: "265 switch tables"
};

struct System
{
    std::string name;                   // the recipe's `system`
    std::string console;                // to the player: "Xbox 360"
    std::string maker;                  // of the console: "Microsoft"
    std::string media;                  // to the player: "the folder with your own decrypted game files"
    std::string folder;                 // of a game unpacked into a folder: the file in it that says so, "default.xex". Empty when only files are taken
    std::vector<std::string> endings;   // of the files that may be one, in small letters: ".iso"
    uint64_t smallest = 0;              // a file under this is none
    std::vector<std::string> options;   // the lines of a recipe's program that are this system's own

    // One program's file out of the image or folder. The recipe's checksum is of what this gives, or of what `fingerprint` makes of it.
    std::function<bool(const std::string& image, const Program& program, std::vector<uint8_t>& data, std::string& error)> read;
    // Whether an unpacked game's folder has as many files and bytes as the recipe says. Left out, it is not looked at.
    std::function<bool(const std::string& image, uint64_t files, uint64_t bytes, std::string& error)> whole;
    // What the recipe's checksum is of, for a file that can be stored in more than one way: the same for each of
    // them. Left out, it is of the file as it is. False, and why, for one this builder can't use.
    std::function<bool(const std::vector<uint8_t>& data, std::string& hash, std::string& error)> fingerprint;
    // Which one a program's file is, as `id` in the recipe has it: "01234567". Empty when it does not say.
    std::function<std::string(const std::vector<uint8_t>& data)> identify;
    // The code of it, all in memory. The same input has to give the same code every time.
    std::function<bool(const std::string& kit, const Program& program, const std::vector<uint8_t>& data, Translation& out, std::string& error)> translate;
};

// The systems this builder is made with (systems/systems.cpp).
const std::vector<System>& Systems();
const System* FindSystem(const std::string& name);

std::string FileHash(const void* data, size_t size);
// One SHA-256 of all of it, line ends aside: waw-recomp's cmake/game_abi.cmake, mw2_abi_tree.
std::string TreeHash(const Tree& tree);
