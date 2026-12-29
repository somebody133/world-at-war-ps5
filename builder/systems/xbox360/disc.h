#pragma once
// Reads one file out of an Xbox 360 disc image (XDVDFS), in place.
#include <cstdint>
#include <string>
#include <vector>

namespace disc
{
    // The file `name` (any case) of the image's root folder. False with a
    // message in error when the image cannot be read, is no such disc, or has
    // no such file. `limit` is the largest size worth reading.
    bool ReadRootFile(const std::string& image, const std::string& name, uint64_t limit,
                      std::vector<uint8_t>& data, std::string& error);
}
