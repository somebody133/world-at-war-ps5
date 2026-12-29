#include "disc.h"

#include <cstdio>
#include <cstring>
#include <set>
#include <strings.h>
#include <sys/types.h>

namespace
{
    constexpr uint64_t kSector = 2048;
    constexpr char kMagic[] = "MICROSOFT*XBOX*MEDIA";
    constexpr size_t kMagicSize = 20;
    // Where the game partition starts in the dumps there are: a bare partition,
    // and the whole-disc layouts.
    constexpr uint64_t kBases[] = { 0x0, 0xFD90000, 0x2080000, 0x18300000, 0x18310000 };

    struct File
    {
        std::FILE* f;
        explicit File(const char* path) : f(std::fopen(path, "rb")) {}
        ~File() { if (f) std::fclose(f); }
        bool Read(uint64_t at, void* out, size_t size)
        {
            return fseeko(f, off_t(at), SEEK_SET) == 0 && std::fread(out, 1, size, f) == size;
        }
    };

    uint32_t U32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24; }
    uint32_t U16(const uint8_t* p) { return p[0] | p[1] << 8; }
}

bool disc::ReadRootFile(const std::string& image, const std::string& name, uint64_t limit,
                        std::vector<uint8_t>& data, std::string& error)
{
    File file(image.c_str());
    if (!file.f) { error = "cannot open " + image; return false; }
    if (fseeko(file.f, 0, SEEK_END) != 0) { error = "cannot read " + image; return false; }
    const uint64_t size = uint64_t(ftello(file.f));

    uint8_t volume[kSector];
    uint64_t base = 0;
    bool found = false;
    for (const uint64_t at : kBases)
    {
        if (at + 33 * kSector > size) continue;
        if (!file.Read(at + 32 * kSector, volume, sizeof volume)) continue;
        if (std::memcmp(volume, kMagic, kMagicSize) != 0 || std::memcmp(volume + 0x7EC, kMagic, kMagicSize) != 0) continue;
        base = at, found = true;
        break;
    }
    if (!found) { error = image + " is not an Xbox 360 disc image"; return false; }

    const uint64_t rootAt = base + U32(volume + 0x14) * kSector;
    const uint32_t rootSize = U32(volume + 0x18);
    if (rootSize > (16u << 20) || rootAt + rootSize > size) { error = image + " is cut short"; return false; }
    std::vector<uint8_t> root(rootSize);
    if (!file.Read(rootAt, root.data(), root.size())) { error = "cannot read the disc's folder"; return false; }

    // The folder is a binary tree; a node's place is in units of four bytes.
    std::vector<uint32_t> stack{ 0 };
    std::set<uint32_t> seen;
    while (!stack.empty())
    {
        const uint32_t node = stack.back();
        stack.pop_back();
        const uint64_t p = uint64_t(node) * 4;
        if (!seen.insert(node).second || p + 14 > root.size()) continue;
        const uint8_t* entry = root.data() + p;
        const uint32_t left = U16(entry), right = U16(entry + 2), length = entry[13];
        if (left == 0xFFFF || p + 14 + length > root.size()) continue;
        if (left) stack.push_back(left);
        if (right) stack.push_back(right);
        if (entry[12] & 0x10 || length != name.size() ||
            strncasecmp(reinterpret_cast<const char*>(entry + 14), name.c_str(), length) != 0) continue;
        const uint64_t at = base + U32(entry + 4) * kSector, bytes = U32(entry + 8);
        if (bytes > limit) { error = name + " on the disc is too large to be the game's"; return false; }
        if (at + bytes > size) { error = image + " is cut short: " + name + " is past its end"; return false; }
        data.resize(bytes);
        if (!file.Read(at, data.data(), bytes)) { error = "cannot read " + name + " from the image"; return false; }
        return true;
    }
    error = "the image has no " + name;
    return false;
}
