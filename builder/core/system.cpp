#include "system.h"

extern "C"
{
#include "../vendor/ps5link/sha256.h"
}

const System* FindSystem(const std::string& name)
{
    for (const System& system : Systems()) if (system.name == name) return &system;
    return nullptr;
}

std::string FileHash(const void* data, size_t size)
{
    uint8_t digest[32];
    pl_sha256(static_cast<const uint8_t*>(data), size, digest);
    std::string text;
    for (const uint8_t byte : digest) (text += "0123456789abcdef"[byte >> 4]) += "0123456789abcdef"[byte & 15];
    return text;
}

std::string TreeHash(const Tree& tree)
{
    std::string lines;
    for (const auto& [name, text] : tree)
    {
        std::string plain;
        const std::string* from = &text;
        if (text.find('\r') != text.npos)
        {
            plain = text;
            std::erase(plain, '\r');
            from = &plain;
        }
        lines += FileHash(from->data(), from->size()) + "  " + name + "\n";
    }
    return FileHash(lines.data(), lines.size());
}
