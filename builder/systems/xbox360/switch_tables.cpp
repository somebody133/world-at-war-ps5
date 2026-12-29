// tools/intext_switch_tables.py: the dispatches XenonAnalyse passes over,
// written the same way to the same text. (Black Ops III's own search is not
// here; its titles need it before this builder can make them.)
#include "generate.h"

#include <algorithm>
#include <cstdio>
#include <set>

namespace
{
    std::string Hex(uint32_t value) { char text[16]; std::snprintf(text, sizeof text, "%08X", value); return text; }

    struct Range { uint32_t address, size; };
    struct Added { uint32_t base, index; std::vector<uint32_t> labels; };

    // The addresses the regular expressions ^    0x([0-9A-F]+),$ and
    // ^base = 0x([0-9A-F]+)$ find, a line at a time.
    void KnownLines(const std::string& text, std::set<uint32_t>& labels, std::set<uint32_t>& bases)
    {
        for (size_t at = 0; at < text.size();)
        {
            size_t end = text.find('\n', at);
            if (end == text.npos) end = text.size();
            const std::string line = text.substr(at, end - at);
            at = end + 1;
            const bool label = line.starts_with("    0x") && line.ends_with(",");
            const bool base = line.starts_with("base = 0x");
            if (!label && !base) continue;
            const size_t from = label ? 6 : 9;
            const std::string digits = line.substr(from, line.size() - from - (label ? 1 : 0));
            if (digits.empty() || digits.find_first_not_of("0123456789ABCDEF") != digits.npos) continue;
            (label ? labels : bases).insert(uint32_t(std::stoul(digits, nullptr, 16)));
        }
    }
}

bool generate::AddInTextTables(const std::vector<uint8_t>& image, uint32_t base, std::string& tables, std::string& error)
{
    const auto le16 = [&](size_t o) { return o + 2 <= image.size() ? uint32_t(image[o] | image[o + 1] << 8) : 0u; };
    const auto le32 = [&](size_t o) { return le16(o) | le16(o + 2) << 16; };
    const auto be32 = [&](uint32_t address) -> uint32_t
    {
        const size_t o = size_t(address) - base;
        if (address < base || o + 4 > image.size()) return 0;
        return uint32_t(image[o]) << 24 | image[o + 1] << 16 | image[o + 2] << 8 | image[o + 3];
    };

    const uint32_t pe = le32(0x3C), count = le16(pe + 6), optional = le16(pe + 20);
    std::vector<Range> code;
    std::map<uint32_t, uint32_t> functions;
    for (uint32_t i = 0; i < count; i++)
    {
        const size_t o = size_t(pe) + 24 + optional + i * 40;
        if (o + 40 > image.size()) { error = "the executable's section table is damaged"; return false; }
        const uint32_t size = le32(o + 8), address = base + le32(o + 12);
        if (le32(o + 36) & 0x20) code.push_back({ address, size });
        if (std::string(reinterpret_cast<const char*>(&image[o]), 7).c_str() == std::string(".pdata"))
            for (uint32_t at = address; at + 8 <= address + size; at += 8)
            {
                const uint32_t start = be32(at);
                if (start == 0) break;
                functions[start] = ((be32(at + 4) >> 8) & 0x3FFFFF) * 4;
            }
    }

    std::set<uint32_t> known, bases;
    KnownLines(tables, known, bases);
    std::vector<Added> added;

    for (const Range& range : code)
        for (uint32_t bctr = range.address + 12; int64_t(bctr) < int64_t(range.address) + range.size - 8; bctr += 4)
        {
            if (be32(bctr) != 0x4E800420) continue;
            const Range& own = *std::find_if(code.begin(), code.end(),
                [&](const Range& r) { return r.address <= bctr && bctr < r.address + r.size; });
            const uint32_t from = own.address, to = own.address + own.size;
            std::vector<uint32_t> labels;
            uint32_t at = bctr + 4;
            for (uint32_t label; at < to; labels.push_back(label), at += 4)
            {
                label = be32(at);
                const uint32_t apart = label > bctr ? label - bctr : bctr - label;
                if (label < from || label >= to || label % 4 || apart >= 0x4000) break;
            }
            if (labels.size() < 2 || std::all_of(labels.begin(), labels.end(), [&](uint32_t l) { return known.count(l); })) continue;
            uint32_t start = bctr - 12, index = be32(start);
            const uint32_t load = be32(bctr - 8), move = be32(bctr - 4);
            if ((index & 0xFFFF0000) == 0x398C0000) index = be32(start -= 4);
            if ((index & 0xFC1FFFFF) != 0x5400103A || (load & 0xFFE007FF) != 0x7C00002E || move != 0x7C0903A6)
            {
                error = "an unknown dispatch before the table at " + Hex(bctr + 4);
                return false;
            }
            if (*std::min_element(labels.begin(), labels.end()) < at)
            {
                error = "the table at " + Hex(bctr + 4) + " runs into its own cases";
                return false;
            }
            added.push_back({ start, (index >> 21) & 31, std::move(labels) });
        }

    for (const Range& range : code)
        for (uint32_t bctr = range.address + 36; int64_t(bctr) < int64_t(range.address) + range.size - 8; bctr += 4)
        {
            if (be32(bctr) != 0x4E800420 || be32(bctr - 4) != 0x7D8903A6 || be32(bctr - 8) != 0x7D8C0214 ||
                be32(bctr - 12) != 0x60000000) continue;
            const uint32_t start = bctr - 36;
            uint32_t w[6];
            for (int i = 0; i < 6; i++) w[i] = be32(start + 4 * i);
            if ((w[0] & 0xFFFF0000) != 0x3D800000 || (w[1] & 0xFC1FFFFF) != 0x5400083C || (w[2] & 0xFFFF0000) != 0x398C0000 ||
                w[3] != 0x7C0C022E || (w[4] & 0xFFFF0000) != 0x3D800000 || (w[5] & 0xFFFF0000) != 0x398C0000) continue;
            if (bases.count(start)) continue;
            const auto pair = [](uint32_t high, uint32_t low) { return ((high & 0xFFFF) << 16) + uint32_t(int32_t(int16_t(low))); };
            const uint32_t table = pair(w[0], w[2]), first = pair(w[4], w[5]);
            const auto after = functions.upper_bound(bctr);
            if (after == functions.begin() || bctr >= std::prev(after)->first + std::prev(after)->second)
            {
                error = "the unguarded table's dispatch at " + Hex(start) + " is in no function .pdata describes";
                return false;
            }
            const uint32_t end = std::prev(after)->first + std::prev(after)->second;
            std::vector<uint32_t> labels;
            for (;;)
            {
                const uint32_t label = first + (be32(table + 2 * uint32_t(labels.size())) >> 16);
                if (label % 4 || label <= bctr || label >= end) break;
                labels.push_back(label);
            }
            if (labels.size() < 2)
            {
                error = "the unguarded table at " + Hex(table) + " has no cases in its function";
                return false;
            }
            added.push_back({ start, (w[1] >> 21) & 31, std::move(labels) });
        }

    for (const Added& entry : added)
    {
        tables += "\n# ---- IN-TEXT JUMPTABLE (tools/intext_switch_tables.py) ----\n[[switch]]\nbase = 0x" + Hex(entry.base) +
                  "\nr = " + std::to_string(entry.index) + "\ndefault = 0x" + Hex(entry.labels[0]) + "\nlabels = [\n";
        for (const uint32_t label : entry.labels) tables += "    0x" + Hex(label) + ",\n";
        tables += "]\n";
    }
    return true;
}
