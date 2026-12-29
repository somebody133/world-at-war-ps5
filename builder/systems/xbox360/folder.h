#pragma once
// A disc unpacked into a folder, its files where the disc has them. Names are taken in either case, as the console does.
#include <cstdint>
#include <string>
#include <vector>

namespace folder
{
    bool ReadRootFile(const std::string& folder, const std::string& name, uint64_t limit, std::vector<uint8_t>& data, std::string& error);
    // Whether it has as many files as the disc: a copy that was cut short is found before the build and not in the game.
    bool Whole(const std::string& folder, uint64_t files, uint64_t bytes, std::string& error);
}
