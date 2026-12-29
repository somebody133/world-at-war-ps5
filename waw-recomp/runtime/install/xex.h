#pragma once
// An XEX2 as the disc carries it, or as a title update leaves it, turned into
// the memory image the recompiled code was made from: its compression undone,
// at every launch instead of kept on disk. It has to be decrypted already.
#include <cstdint>
#include <string>
#include <vector>

namespace install::xex
{
    struct Info
    {
        uint32_t titleId = 0;
        uint32_t version = 0;       // XEX version, 0x0000000A on the disc
    };

    // The header fields a wrong disc is told apart by; false if it is not an XEX2.
    bool ReadInfo(const std::vector<uint8_t>& file, Info& info);

    // Copies the complete XEX2 header (through header_size / PE data offset),
    // preserving the optional-header records for guest-side RTL lookups.
    bool Header(const std::vector<uint8_t>& file, std::vector<uint8_t>& header, std::string& error);

    // False, with `error` saying why, for one that is encrypted, damaged,
    // or of a compression other than none, basic and (with MW2_HAVE_LZX) normal.
    bool Image(const std::vector<uint8_t>& file, std::vector<uint8_t>& image, std::string& error);
}
