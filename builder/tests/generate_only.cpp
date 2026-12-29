// The first half of a build alone, its tree written out, to compare with the PC tools' (tests/compare.sh).
#include "../systems/xbox360/disc.h"
#include "../systems/xbox360/generate.h"

#include <cstdio>
#include <fstream>
#include <sstream>

int main(int argc, char** argv)
{
    if (argc != 6) { std::fprintf(stderr, "usage: generate-only IMAGE CONFIG CONTEXT SHARED_HEADER OUT\n"); return 2; }
    std::vector<uint8_t> xex;
    std::string error;
    std::stringstream opening;
    opening << std::ifstream(argv[4]).rdbuf();
    generate::Result result;
    if (!disc::ReadRootFile(argv[1], "Default.XEX", 1 << 28, xex, error) ||
        !generate::Run(xex, argv[2], argv[3], opening.str(), result, error)) { std::fprintf(stderr, "%s\n", error.c_str()); return 1; }
    for (const auto& [name, text] : result.tree) std::ofstream(std::string(argv[5]) + "/" + name, std::ios::binary) << text;
    std::ofstream(std::string(argv[5]) + "/switch_tables.toml", std::ios::binary) << result.switchTables;
    std::printf("tables %d\ncode %s\n", result.tables, TreeHash(result.tree).c_str());
}
