#include "recompiler.h"     // XenonRecomp's; first, for its precompiled header
#include <xex.h>

#include "generate.h"
#include "../../core/system.h"

#include <cstdio>
#include <unistd.h>

std::string AnalyseSwitchTables(const std::vector<uint8_t>& file);      // XenonAnalyse/main.cpp

bool generate::Fingerprint(const std::vector<uint8_t>& xex, std::string& hash, std::string& error)
{
    const auto u32 = [&](size_t at) { return at + 4 <= xex.size() ? uint32_t(xex[at]) << 24 | xex[at + 1] << 16 | xex[at + 2] << 8 | xex[at + 3] : 0u; };
    const uint32_t start = u32(8), security = u32(16), count = u32(20);
    if (xex.size() < 0x1000 || std::memcmp(xex.data(), "XEX2", 4) != 0 || start < 0x18 || start >= xex.size() || uint64_t(security) + 0x184 > start ||
        0x18 + uint64_t(count) * 8 > start) { error = "not an Xbox 360 executable"; return false; }
    uint32_t format = 0;
    for (uint32_t i = 0; i < count; i++) if (u32(0x18 + i * 8) == XEX_HEADER_FILE_FORMAT_INFO) format = u32(0x1C + i * 8);
    const uint32_t kind = u32(uint64_t(format) + 4);
    if (!format || uint64_t(format) + 8 > start || uint64_t(format) + u32(format) > start || (kind & 0xFFFF) > XEX_COMPRESSION_NORMAL || u32(security + 4) > (256u << 20))
    { error = "the game's program is damaged"; return false; }
    if (kind >> 16)
    {
        error = "This copy is still encrypted.\nThis builder only works with decrypted game files.";
        return false;
    }
    const Image image = Xex2LoadImage(xex.data(), xex.size(), false);
    if (!image.data || image.size < 0x1000 || std::memcmp(image.data.get(), "MZ", 2) != 0) { error = "the game's program could not be unpacked"; return false; }
    hash = FileHash(image.data.get(), image.size);
    return true;
}

bool generate::Run(const std::vector<uint8_t>& xex, const std::string& config, const std::string& context,
                   const std::string& sharedHeader, Result& result, std::string& error)
{
    if (xex.size() < 0x1000 || std::memcmp(xex.data(), "XEX2", 4) != 0) { error = "not an Xbox 360 executable"; return false; }
    if (access(config.c_str(), R_OK) != 0 || access(context.c_str(), R_OK) != 0)
    {
        error = "the kit is not complete: " + config + " or " + context + " is missing";
        return false;
    }
    try
    {
        result.switchTables = AnalyseSwitchTables(xex);
        {
            const Image raw = Xex2LoadImage(xex.data(), xex.size(), false);
            if (!raw.data || raw.size < 0x1000 || std::memcmp(raw.data.get(), "MZ", 2) != 0)
            {
                error = "the executable could not be unpacked";
                return false;
            }
            const std::vector<uint8_t> flat(raw.data.get(), raw.data.get() + raw.size);
            if (!AddInTextTables(flat, uint32_t(raw.base), result.switchTables, error)) return false;
        }
        for (size_t at = 0; (at = result.switchTables.find("[[switch]]", at)) != std::string::npos; at++) result.tables++;

        Recompiler recompiler;
        recompiler.inputFile = xex;
        recompiler.config.switchTableText = result.switchTables;
        recompiler.sink = [&](const std::string& name, std::string&& text) { result.tree[name] = std::move(text); };
        if (!recompiler.LoadConfig(config)) { error = "the recompiler refused the executable"; return false; }
        recompiler.Analyse();
        const auto entry = recompiler.image.symbols.find(recompiler.image.entry_point);
        if (entry != recompiler.image.symbols.end()) entry->name = "_xstart";
        recompiler.Recompile(std::filesystem::path(context));
    }
    catch (const std::exception& failure)
    {
        error = std::string("the recompiler failed: ") + failure.what();
        return false;
    }
    WriteSharedHeader(result.tree, sharedHeader);
    return true;
}
