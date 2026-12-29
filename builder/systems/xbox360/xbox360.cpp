// The Xbox 360: executables of a disc image, through XenonRecomp.
// A recipe's program has, of its own here:
//   config FILE    its XenonRecomp configuration, in the kit
//   tables N       how many switch tables it has; left out, they are not counted
// and the kit include/ppc_context.h and include/shared_header.txt, the opening of ppc_recomp_shared.h.
#include "../../core/recipe.h"
#include "../../core/system.h"
#include "disc.h"
#include "folder.h"
#include "generate.h"

#include <algorithm>
#include <cstdio>
#include <sys/stat.h>

namespace
{
    // The media ID, which tells the pressings of one title apart. It is in the executable's header (0x40006).
    std::string Identify(const std::vector<uint8_t>& d)
    {
        const auto u32 = [&](size_t at) { return at + 4 <= d.size() ? uint32_t(d[at] << 24 | d[at + 1] << 16 | d[at + 2] << 8 | d[at + 3]) : 0u; };
        for (uint32_t i = 0; i < std::min(u32(0x14), 256u); i++)
        {
            if (u32(0x18 + i * 8) != 0x00040006) continue;
            const size_t at = u32(0x1C + i * 8);
            if (at + 16 > d.size()) return "";
            char text[16];
            std::snprintf(text, sizeof text, "%08X", u32(at));
            return text;
        }
        return "";
    }
}

System Xbox360()
{
    System s;
    s.name = "xbox360";
    s.console = "Xbox 360";
    s.maker = "Microsoft";
    s.media = "the folder with your own decrypted game files";
    s.folder = "default.xex";
    s.options = { "config", "tables" };
    s.read = [](const std::string& image, const Program& program, std::vector<uint8_t>& data, std::string& error) {
        struct stat info{};
        if (stat(image.c_str(), &info) == 0 && S_ISDIR(info.st_mode)) return folder::ReadRootFile(image, program.executable, 128u << 20, data, error);
        return disc::ReadRootFile(image, program.executable, 128u << 20, data, error);
    };
    s.whole = [](const std::string& image, uint64_t files, uint64_t bytes, std::string& error) {
        struct stat info{};
        return stat(image.c_str(), &info) != 0 || !S_ISDIR(info.st_mode) || folder::Whole(image, files, bytes, error);
    };
    s.fingerprint = generate::Fingerprint;
    s.identify = Identify;
    s.translate = [](const std::string& kit, const Program& program, const std::vector<uint8_t>& data, Translation& out, std::string& error) {
        std::string opening;
        if (!ReadFile(kit + "/include/shared_header.txt", opening)) { error = "the kit has no include/shared_header.txt"; return false; }
        generate::Result result;
        if (!generate::Run(data, kit + "/" + program.Option("config"), kit + "/include/ppc_context.h", opening, result, error)) return false;
        const std::string tables = std::to_string(result.tables), wanted = program.Option("tables");
        if (!wanted.empty() && wanted != tables)
        {
            error = "found " + tables + " switch tables in " + program.executable + ", expected " + wanted;
            return false;
        }
        out.tree = std::move(result.tree);
        out.notes["switch_tables.toml"] = std::move(result.switchTables);
        out.summary = tables + " switch tables";
        return true;
    };
    return s;
}
