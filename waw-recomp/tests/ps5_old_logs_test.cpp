// The logs of the runs before (runtime/ps5/old_logs.h).
#include "runtime/ps5/old_logs.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>

int main()
{
    char name[] = "/tmp/ps5_logs_XXXXXX";
    const std::string folder = mkdtemp(name);
    const auto put = [&](const char* file, const std::string& text) { std::ofstream(folder + "/" + file) << text; };
    const auto get = [&](const char* file) {
        std::ifstream in(folder + "/" + file);
        return std::string(std::istreambuf_iterator<char>(in), {});
    };
    ps5::logs::Rotate(folder);                     // the first start
    put("waw-log-last.txt", "older");              // an earlier build's two
    put("waw-log.txt", "0");
    ps5::logs::Rotate(folder);
    assert(get("waw-log-1.txt") == "0" && get("waw-log-2.txt") == "older");
    assert(!std::filesystem::exists(folder + "/waw-log-last.txt") && !std::filesystem::exists(folder + "/waw-log.txt"));
    for (int run = 1; run <= 10; run++) { put("waw-log.txt", std::to_string(run)); ps5::logs::Rotate(folder); }
    assert(get("waw-log-1.txt") == "10" && get("waw-log-8.txt") == "3" && !std::filesystem::exists(folder + "/waw-log-9.txt"));

    put("waw-log.txt", "start" + std::string(5 << 20, '.') + "end");
    ps5::logs::Rotate(folder);
    const std::string kept = get("waw-log-1.txt");
    assert(kept.size() < (2 << 20) + 200 && kept.starts_with("start") && kept.ends_with("end"));
    assert(get("waw-log-2.txt") == "10" && !std::filesystem::exists(folder + "/waw-log-1.txt.new"));
    std::filesystem::remove_all(folder);
}
