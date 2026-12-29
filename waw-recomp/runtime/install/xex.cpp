#include "xex.h"

#include <cstring>
#include <map>
#ifdef MW2_HAVE_LZX
#include <mspack.h>
#include <lzx.h>
#include <algorithm>
#include <cstdlib>
#endif

namespace
{
    constexpr uint32_t kFileFormatInfo = 0x000003FF;
    constexpr uint32_t kExecutionInfo = 0x00040006;

    uint32_t Be32(const std::vector<uint8_t>& d, size_t at)
    {
        return uint32_t(d[at]) << 24 | uint32_t(d[at + 1]) << 16 | uint32_t(d[at + 2]) << 8 | d[at + 3];
    }
    uint16_t Be16(const std::vector<uint8_t>& d, size_t at) { return uint16_t(d[at] << 8 | d[at + 1]); }

    // The optional headers, by key: a value, or the offset of the data.
    bool Headers(const std::vector<uint8_t>& d, std::map<uint32_t, uint32_t>& out)
    {
        if (d.size() < 0x18 || std::memcmp(d.data(), "XEX2", 4) != 0) return false;
        const uint32_t count = Be32(d, 0x14);
        if (0x18 + size_t(count) * 8 > d.size()) return false;
        for (uint32_t i = 0; i < count; i++) out[Be32(d, 0x18 + i * 8)] = Be32(d, 0x18 + i * 8 + 4);
        return true;
    }

#ifdef MW2_HAVE_LZX
    // Normal compression: blocks, each { the next one's size, its hash, then
    // chunks of a size and data up to an empty one }, whose chunks together
    // are one LZX stream. libmspack reads and writes it through these.
    struct Stream { mspack_file file; const uint8_t* from; uint8_t* to; size_t left; };
    int Read(mspack_file* file, void* out, int bytes)
    {
        auto* s = reinterpret_cast<Stream*>(file);
        const size_t count = std::min(s->left, size_t(bytes));
        std::memcpy(out, s->from, count);
        s->from += count; s->left -= count;
        return int(count);
    }
    int Write(mspack_file* file, void* in, int bytes)
    {
        auto* s = reinterpret_cast<Stream*>(file);
        if (size_t(bytes) > s->left) return -1;
        std::memcpy(s->to, in, size_t(bytes));
        s->to += bytes; s->left -= size_t(bytes);
        return bytes;
    }

    bool Unpack(const std::vector<uint8_t>& file, size_t at, uint32_t block, uint32_t window, uint32_t size, std::vector<uint8_t>& image)
    {
        int bits = 15;
        while (bits < 21 && 1u << bits < window) bits++;
        if (1u << bits != window || !size || size > 512u << 20) return false;
        std::vector<uint8_t> packed;
        while (block)
        {
            const size_t end = at + block;
            if (block < 26 || end > file.size()) return false;
            const uint32_t next = Be32(file, at);
            for (at += 24; ; )
            {
                if (at + 2 > end) return false;
                const uint16_t chunk = Be16(file, at);
                at += 2;
                if (!chunk) break;
                if (at + chunk > end) return false;
                packed.insert(packed.end(), file.begin() + long(at), file.begin() + long(at + chunk));
                at += chunk;
            }
            at = end;
            block = next;
        }
        image.assign(size, 0);
        mspack_system system{};
        system.read = Read;
        system.write = Write;
        system.alloc = [](mspack_system*, size_t bytes) { return std::calloc(1, bytes); };
        system.free = std::free;
        system.copy = [](void* from, void* to, size_t bytes) { std::memcpy(to, from, bytes); };
        Stream in{ {}, packed.data(), nullptr, packed.size() }, out{ {}, nullptr, image.data(), size };
        lzxd_stream* lzx = lzxd_init(&system, &in.file, &out.file, bits, 0, 0x8000, off_t(size), 0);
        if (!lzx) return false;
        const bool whole = lzxd_decompress(lzx, off_t(size)) == MSPACK_ERR_OK && !out.left;
        lzxd_free(lzx);
        return whole;
    }
#endif
}

bool install::xex::ReadInfo(const std::vector<uint8_t>& file, Info& info)
{
    std::map<uint32_t, uint32_t> headers;
    if (!Headers(file, headers)) return false;
    const auto it = headers.find(kExecutionInfo);
    if (it == headers.end() || it->second + 24 > file.size()) return false;
    // { media id, version, base version, title id, ... }
    info.version = Be32(file, it->second + 4);
    info.titleId = Be32(file, it->second + 12);
    return true;
}

bool install::xex::Header(const std::vector<uint8_t>& file, std::vector<uint8_t>& header, std::string& error)
{
    std::map<uint32_t, uint32_t> headers;
    if (!Headers(file, headers)) { error = "not an XEX2 file"; return false; }

    const uint32_t headerSize = Be32(file, 0x08);
    const uint32_t count = Be32(file, 0x14);
    const uint64_t directoryEnd = 0x18ull + uint64_t(count) * 8;
    if (headerSize < directoryEnd || headerSize > file.size())
    {
        error = "the XEX header size is invalid";
        return false;
    }

    header.assign(file.begin(), file.begin() + headerSize);
    return true;
}


bool install::xex::Image(const std::vector<uint8_t>& file, std::vector<uint8_t>& image, std::string& error)
{
    std::map<uint32_t, uint32_t> headers;
    if (!Headers(file, headers)) { error = "not an XEX2 file"; return false; }
    const uint32_t dataOffset = Be32(file, 0x08);
    const uint32_t security = Be32(file, 0x10);
    const auto format = headers.find(kFileFormatInfo);
    if (format == headers.end() || dataOffset > file.size() || size_t(security) + 352 > file.size())
    {
        error = "the XEX header is damaged";
        return false;
    }
    const uint32_t at = format->second;
    if (size_t(at) + 8 > file.size()) { error = "the XEX header is damaged"; return false; }
    const uint32_t formatSize = Be32(file, at);
    const uint16_t encryption = Be16(file, at + 4);
    const uint16_t compression = Be16(file, at + 6);
    if (size_t(at) + formatSize > file.size()) { error = "the XEX header is damaged"; return false; }
    if (encryption != 0) { error = "This copy is still encrypted. Only decrypted game files can be used."; return false; }

    image.clear();
    if (compression == 0) image.assign(file.begin() + dataOffset, file.end());
    // Basic compression: runs of data, each followed by a run of zeros.
    else if (compression == 1)
    {
        size_t read = dataOffset;
        for (uint32_t block = 8; block + 8 <= formatSize; block += 8)
        {
            const uint32_t size = Be32(file, at + block), zeros = Be32(file, at + block + 4);
            if (read + size > file.size()) { error = "the XEX is shorter than its blocks say"; return false; }
            image.insert(image.end(), file.begin() + long(read), file.begin() + long(read + size));
            image.insert(image.end(), zeros, 0);
            read += size;
        }
    }
#ifdef MW2_HAVE_LZX
    else if (compression == 2)
    {
        if (formatSize < 16 || !Unpack(file, dataOffset, Be32(file, at + 12), Be32(file, at + 8), Be32(file, security + 4), image))
        {
            error = "the XEX is damaged: it does not unpack";
            return false;
        }
    }
#endif
    else { error = "the XEX uses a compression this build does not read (" + std::to_string(compression) + ")"; return false; }
    if (image.size() < 2 || image[0] != 'M' || image[1] != 'Z')
    {
        error = "the XEX holds no executable";
        return false;
    }
    return true;
}
