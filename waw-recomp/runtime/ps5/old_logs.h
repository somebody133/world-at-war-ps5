#pragma once
// The logs of the last runs, beside this one's: a start from the other program
// is a run too, so two would be gone before anybody has read them.
#include <cstdio>
#include <string>
#include <sys/stat.h>
#include <vector>

namespace ps5::logs
{
    constexpr int kKept = 8;
    // Of a longer one its start and its end stay: what it was run with, and
    // what became of it.
    constexpr long kStart = 256 << 10, kEnd = 1792 << 10;

    inline void Shorten(const std::string& path)
    {
        struct stat found{};
        if (stat(path.c_str(), &found) != 0 || found.st_size <= kStart + kEnd + 4096) return;
        std::FILE* from = std::fopen(path.c_str(), "r");
        if (!from) return;
        std::vector<char> start(kStart), end(kEnd);
        const bool read = std::fread(start.data(), 1, start.size(), from) == start.size()
                       && std::fseek(from, -kEnd, SEEK_END) == 0 && std::fread(end.data(), 1, end.size(), from) == end.size();
        std::fclose(from);
        if (!read) return;
        const std::string made = path + ".new";
        std::FILE* to = std::fopen(made.c_str(), "w");
        if (!to) return;
        const bool written = std::fwrite(start.data(), 1, start.size(), to) == start.size()
                          && std::fputs("\n[... the middle of a long log is left out ...]\n", to) >= 0
                          && std::fwrite(end.data(), 1, end.size(), to) == end.size();
        if (std::fclose(to) != 0 || !written || std::rename(made.c_str(), path.c_str()) != 0) std::remove(made.c_str());
    }

    // `folder`/waw-log.txt becomes waw-log-1.txt, that waw-log-2.txt, and so on
    // to the eighth, which goes.
    inline void Rotate(const std::string& folder)
    {
        const auto old = [&](int n) { return folder + "/waw-log-" + std::to_string(n) + ".txt"; };
        const std::string last = folder + "/waw-log.txt", before = folder + "/waw-log-last.txt";
        struct stat found{};
        // What earlier builds called the one before; theirs is the newest old one.
        if (stat(before.c_str(), &found) == 0 && stat(old(1).c_str(), &found) != 0) std::rename(before.c_str(), old(1).c_str());
        if (stat(last.c_str(), &found) != 0) return;
        for (int n = kKept - 1; n >= 1; n--) std::rename(old(n).c_str(), old(n + 1).c_str());
        if (std::rename(last.c_str(), old(1).c_str()) == 0) Shorten(old(1));
    }
}
