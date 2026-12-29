#include "runtime/kernel/xex_header.h"
#include "runtime/kernel/xex_module_handle.h"
#include "runtime/install/xex.h"

#ifdef NDEBUG
#undef NDEBUG
#endif

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <string>
#include <vector>

// An executable of `size` bytes, "MZ" and then a pattern, as an XEX2 with this
// compression and encryption. For normal compression its LZX stream is one of
// uncompressed blocks, in chunks over two of the file's blocks.
static std::vector<uint8_t> Program(size_t size)
{
    std::vector<uint8_t> out(size);
    for (size_t i = 0; i < size; i++) out[i] = uint8_t(i * 7 + i / 256);
    out[0] = 'M'; out[1] = 'Z';
    return out;
}
static std::vector<uint8_t> File(const std::vector<uint8_t>& program, int compression, int encryption)
{
    std::vector<uint8_t> f(0x400);
    const auto put = [&](size_t at, uint32_t v, int bytes = 4) { while (bytes--) f[at++] = uint8_t(v >> 8 * bytes); };
    put(0, 0x58455832); put(8, 0x400); put(0x10, 0x100); put(0x14, 1);
    put(0x18, 0x3FF); put(0x1C, 0x300);
    put(0x104, uint32_t(program.size()));
    put(0x304, uint32_t(encryption), 2); put(0x306, uint32_t(compression), 2);
    if (compression == 0) { put(0x300, 8); f.insert(f.end(), program.begin(), program.end()); }
    if (compression == 1)
    {
        // The last 100 bytes of each half are zeros in no file.
        put(0x300, 24);
        const uint32_t half = uint32_t(program.size() / 2);
        for (int i = 0; i < 2; i++)
        {
            put(0x308 + i * 8, half - 100); put(0x30C + i * 8, 100);
            f.insert(f.end(), program.begin() + i * half, program.begin() + (i + 1) * half - 100);
        }
    }
    if (compression == 2)
    {
        std::vector<uint8_t> chunks[2];
        for (size_t at = 0, n = 0; at < program.size(); at += 32768, n++)
        {
            const size_t bytes = std::min<size_t>(32768, program.size() - at);
            std::vector<uint8_t> c;
            // No E8 filter (1 bit, the first time), then block type 3 (3
            // bits) and its length (24), padded to sixteen bits: as
            // little-endian words. Then R0, R1, R2, the bytes and, for an
            // odd count, one more.
            uint64_t bits = 0; int count = 0;
            const auto add = [&](uint32_t v, int w) { bits = bits << w | v; count += w; };
            if (!at) add(0, 1);
            add(3, 3); add(uint32_t(bytes), 24);
            while (count % 16) add(0, 1);
            for (int i = count - 16; i >= 0; i -= 16) { c.push_back(uint8_t(bits >> i)); c.push_back(uint8_t(bits >> (i + 8))); }
            for (int r = 0; r < 3; r++) for (int b = 0; b < 4; b++) c.push_back(b == 0);
            c.insert(c.end(), program.begin() + long(at), program.begin() + long(at + bytes));
            if (bytes & 1) c.push_back(0);
            auto& to = chunks[n % 2 && at + bytes == program.size() ? 1 : n < 1 ? 0 : 1];
            to.push_back(uint8_t(c.size() >> 8)); to.push_back(uint8_t(c.size()));
            to.insert(to.end(), c.begin(), c.end());
        }
        const auto length = [&](int i) { return uint32_t(24 + chunks[i].size() + 2); };
        put(0x300, 36); put(0x308, 0x20000); put(0x30C, length(0));
        for (int i = 0; i < 2; i++)
        {
            const size_t at = f.size();
            f.resize(at + 24);
            put(at, i ? 0 : length(1));
            f.insert(f.end(), chunks[i].begin(), chunks[i].end());
            f.resize(f.size() + 2);
        }
    }
    return f;
}

static void Images()
{
    std::vector<uint8_t> image;
    std::string error;
    auto program = Program(80000);
    assert(install::xex::Image(File(program, 0, 0), image, error) && image == program);
    for (size_t half : { 39900, 79900 }) std::fill_n(program.begin() + long(half), 100, 0);
    assert(install::xex::Image(File(program, 1, 0), image, error) && image == program);
    for (int compression : { 0, 1, 2 })
        assert(!install::xex::Image(File(program, compression, 1), image, error) && error.starts_with("This copy is still encrypted"));
    assert(!install::xex::Image(File(program, 3, 0), image, error) && error.find("compression") != error.npos);
#ifdef MW2_HAVE_LZX
    auto packed = File(program, 2, 0);
    assert(install::xex::Image(packed, image, error) && image == program);
    // Cut short, or with a chunk longer than its block: refused, not read past.
    for (size_t left : { packed.size() - 1, packed.size() / 2, size_t(0x410), size_t(0x400) })
        assert(!install::xex::Image({ packed.begin(), packed.begin() + long(left) }, image, error));
    packed[0x400 + 24] = 0xFF;
    assert(!install::xex::Image(packed, image, error));
#endif
}

int main()
{
    Images();
    alignas(16) std::array<uint8_t, 512> memory{};
    constexpr uint32_t headerAddress = 0x40;
    auto* h = reinterpret_cast<be32*>(memory.data() + headerAddress);

    h[0] = 0x58455832; // XEX2
    h[2] = 0x80;       // header size
    h[5] = 3;          // optional-header count

    auto* fields = h + 6;
    fields[0] = 0x00010100; fields[1] = 0x82459E58; // inline entry point
    fields[2] = 0x00010201; fields[3] = 0x00000070; // pointer to value word
    fields[4] = 0x000003FF; fields[5] = 0x00000060; // offset to structured data

    assert(kernel::xex::ImageHeaderField(memory.data(), headerAddress, 0x00010100)
           == 0x82459E58);
    assert(kernel::xex::ImageHeaderField(memory.data(), headerAddress, 0x00010201)
           == headerAddress + 0x18 + 8 + 4);
    assert(kernel::xex::ImageHeaderField(memory.data(), headerAddress, 0x000003FF)
           == headerAddress + 0x60);
    assert(kernel::xex::ImageHeaderField(memory.data(), headerAddress, 0x00040404) == 0);

    // Reject a truncated optional-header table and an offset outside the header.
    h[5] = 100;
    assert(kernel::xex::ImageHeaderField(memory.data(), headerAddress, 0x00010100) == 0);
    h[5] = 3;
    fields[5] = 0x7F;
    assert(kernel::xex::ImageHeaderField(memory.data(), headerAddress, 0x000003FF) == 0);

    // Reject a non-XEX header and a header whose declared size is too small.
    h[0] = 0;
    assert(kernel::xex::ImageHeaderField(memory.data(), headerAddress, 0x00010100) == 0);
    h[0] = 0x58455832;
    h[2] = 0x17;
    assert(kernel::xex::ImageHeaderField(memory.data(), headerAddress, 0x00010100) == 0);

    assert(kernel::xex::ImageHeaderField(memory.data(), 0, 0x00010100) == 0);

    // Build a minimal loaded PE image with one xboxkrnl data-import marker.
    std::array<uint8_t, 0x1000> pe{};
    auto putLe16 = [&](size_t at, uint16_t value) {
        pe[at] = uint8_t(value);
        pe[at + 1] = uint8_t(value >> 8);
    };
    auto putLe32 = [&](size_t at, uint32_t value) {
        for (unsigned i = 0; i < 4; ++i) pe[at + i] = uint8_t(value >> (i * 8));
    };
    auto putBe32 = [&](size_t at, uint32_t value) {
        pe[at] = uint8_t(value >> 24);
        pe[at + 1] = uint8_t(value >> 16);
        pe[at + 2] = uint8_t(value >> 8);
        pe[at + 3] = uint8_t(value);
    };

    pe[0] = 'M'; pe[1] = 'Z';
    putLe32(0x3C, 0x80);
    pe[0x80] = 'P'; pe[0x81] = 'E';
    putLe16(0x86, 2);       // section count
    putLe16(0x94, 0xE0);    // optional-header size
    constexpr size_t sectionTable = 0x80 + 24 + 0xE0;

    // .text: executable, must not be searched for data imports.
    putLe32(sectionTable + 8, 0x100);
    putLe32(sectionTable + 12, 0x400);
    putLe32(sectionTable + 16, 0x100);
    putLe32(sectionTable + 36, 0x60000020);
    putBe32(0x404, 0x00010193);

    // .rdata: non-executable; the single ordinal 0x193 marker is here.
    putLe32(sectionTable + 40 + 8, 0x100);
    putLe32(sectionTable + 40 + 12, 0x600);
    putLe32(sectionTable + 40 + 16, 0x100);
    putLe32(sectionTable + 40 + 36, 0x40000040);
    putBe32(0x604, 0x00010193);

    unsigned matches = 0;
    assert(kernel::xex::FindUniqueDataImportRecord(
               pe.data(), uint32_t(pe.size()), 0x82000000, 0x0193, matches)
           == 0x82000604);
    assert(matches == 1);
    // A unique marker whose absolute guest address would wrap is rejected.
    assert(kernel::xex::FindUniqueDataImportRecord(
               pe.data(), uint32_t(pe.size()), 0xFFFFFA00, 0x0193, matches) == 0);
    assert(matches == 1);

    // Ambiguous matches fail closed; executable-section lookalikes are ignored.
    putBe32(0x608, 0x00010193);
    assert(kernel::xex::FindUniqueDataImportRecord(
               pe.data(), uint32_t(pe.size()), 0x82000000, 0x0193, matches) == 0);
    assert(matches == 2);
    putBe32(0x608, 0);
    pe[0] = 0;
    assert(kernel::xex::FindUniqueDataImportRecord(
               pe.data(), uint32_t(pe.size()), 0x82000000, 0x0193, matches) == 0);
    assert(matches == 0);

    return 0;
}
