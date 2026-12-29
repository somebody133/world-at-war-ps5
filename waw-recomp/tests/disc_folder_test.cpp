// A disc's image and the folder it was unpacked into answer alike
// (runtime/kernel/volume.h): the same names, sizes and bytes, in any case and
// with either separator, for as many files as World at War's disc has.
#include "runtime/kernel/volume.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <map>
#include <sys/resource.h>
#include <unistd.h>

namespace fs = std::filesystem;
using kernel::ReadVolume;

namespace
{
    constexpr size_t kSector = 0x800;
    std::string g_image(33 * kSector, '\0');

    struct Folder { std::map<std::string, std::string> files; std::map<std::string, Folder> folders; };

    void Le32(std::string& to, size_t at, uint32_t v) { for (int i = 0; i < 4; i++) to[at + size_t(i)] = char(v >> 8 * i); }
    uint32_t Put(const std::string& bytes)
    {
        const size_t at = (g_image.size() + kSector - 1) / kSector;
        g_image.resize(at * kSector);
        g_image += bytes;
        g_image.resize((g_image.size() + kSector - 1) / kSector * kSector);
        return uint32_t(at);
    }
    // The folder's table, each entry to the right of the one before.
    std::string Table(const Folder& folder)
    {
        std::string table;
        size_t last = 0;
        const auto add = [&](const std::string& name, uint32_t sector, size_t size, bool directory)
        {
            const size_t at = table.size();
            if (at) { table[last + 2] = char(at / 4); table[last + 3] = char(at / 4 >> 8); }
            table.resize((at + 14 + name.size() + 3) & ~size_t(3));
            Le32(table, at + 4, sector); Le32(table, at + 8, uint32_t(size));
            table[at + 12] = char(directory ? 0x10 : 0x80); table[at + 13] = char(name.size());
            std::memcpy(&table[at + 14], name.data(), name.size());
            last = at;
        };
        for (const auto& [name, inner] : folder.folders) { const std::string t = Table(inner); add(name, Put(t), t.size(), true); }
        for (const auto& [name, bytes] : folder.files) add(name, Put(bytes), bytes.size(), false);
        return table;
    }
    void Unpack(const Folder& folder, const fs::path& to)
    {
        fs::create_directories(to);
        for (const auto& [name, bytes] : folder.files) std::ofstream(to / name, std::ios::binary) << bytes;
        for (const auto& [name, inner] : folder.folders) Unpack(inner, to / name);
    }
    std::string Bytes(const ReadVolume& volume, const ReadVolume::Entry& entry, uint64_t from, size_t size)
    {
        std::string out(size, '\0');
        const int descriptor = volume.Acquire(entry);
        out.resize(volume.Read(descriptor, entry, from, out.data(), size));
        volume.Release(descriptor);
        return out;
    }
    std::string Turned(std::string name)
    {
        for (size_t i = 0; i < name.size(); i++) name[i] = name[i] == '/' ? (i % 2 ? '\\' : '/') : char(i % 3 ? std::toupper(name[i]) : std::tolower(name[i]));
        return name;
    }
    int OpenFiles()
    {
        int count = 0;
        for (int i = 0; i < 1024; i++) count += fcntl(i, F_GETFD) != -1;
        return count;
    }
}

int main()
{
    Folder disc;
    std::vector<std::string> names;
    const auto file = [&](Folder& in, const std::string& folder, const std::string& name, size_t size)
    {
        std::string bytes(size, '\0');
        for (size_t i = 0; i < size; i++) bytes[i] = char(i * 31 + names.size() + i / 251);
        in.files[name] = bytes;
        names.push_back(folder + name);
    };
    for (int i = 0; i < 90; i++) file(disc, "", "Mp_Map" + std::to_string(i) + ".ff", size_t(i) * 977);
    Folder& highmip = disc.folders["HighMip"];
    for (int i = 0; i < 900; i++) file(highmip, "HighMip/", "~Tex-" + std::to_string(i) + ".hi", 100 + size_t(i));
    for (int n = 0; n < 40; n++)
    {
        const std::string mission = "Mission" + std::to_string(n);
        for (int i = 0; i < 393; i++)
            file(disc.folders["voiceovers"].folders[mission].folders["mast"], "voiceovers/" + mission + "/mast/", "Line " + std::to_string(i) + ".wav", size_t(i));
    }
    file(disc.folders["a"].folders["b"].folders["c"].folders["d"].folders["e"].folders["f"], "a/b/c/d/e/f/", "deep.bin", 5000);
    file(disc.folders["a"], "a/", "empty.bin", 0);

    char where[] = "/tmp/disc_folder_XXXXXX";
    const fs::path base = mkdtemp(where);
    const std::string root = Table(disc);
    const uint32_t table = Put(root);
    std::memcpy(&g_image[32 * kSector], "MICROSOFT*XBOX*MEDIA", 20);
    Le32(g_image, 32 * kSector + 0x14, table); Le32(g_image, 32 * kSector + 0x18, uint32_t(root.size()));
    std::ofstream(base / "disc.iso", std::ios::binary) << g_image;
    Unpack(disc, base / "Unpacked game");

    std::string error;
    const auto image = ReadVolume::OpenDisc((base / "disc.iso").string(), error);
    assert(image && !image->IsFolder());
    const auto began = std::chrono::steady_clock::now();
    const auto folder = ReadVolume::OpenDisc((base / "Unpacked game").string(), error);
    const double took = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
    assert(folder && folder->IsFolder());
    std::printf("%zu files listed in %.0f ms\n", folder->Files(), took);
    assert(folder->Files() == names.size() && image->Files() == names.size() && names.size() > 16700);

    auto a = image->RootFiles(), b = folder->RootFiles();
    std::sort(a.begin(), a.end()); std::sort(b.begin(), b.end());
    assert(a == b && a.size() == 90);
    const int open = OpenFiles();
    for (const std::string& name : names)
    {
        const std::string asked = Turned(name);
        const auto *x = image->Find(asked), *y = folder->Find(asked);
        assert(x && y && x->size == y->size && !x->directory && !y->directory);
        const std::string whole = Bytes(*folder, *y, 0, x->size + 10);
        assert(whole.size() == x->size && whole == Bytes(*image, *x, 0, x->size + 10));
        assert(Bytes(*folder, *y, x->size / 2, 40) == Bytes(*image, *x, x->size / 2, 40));
    }
    assert(OpenFiles() == open);
    for (const char* name : { "HighMip", "highmip\\", "voiceovers", "voiceovers\\mission1", "voiceovers/mission1/mast", "a", "a\\b", "a/b/c/d/e", "a/b/c/d/e/f",
                              "absent", "a\\absent.bin", "", "HighMip\\..\\Mp_Map1.ff", "..\\disc.iso", "../disc.iso" })
    {
        const auto *x = image->Find(name), *y = folder->Find(name);
        assert(!x == !y && (!x || (x->directory && y->directory && x->size == y->size)));
        assert(image->FilesIn(name) == folder->FilesIn(name) && !folder->CutOff(name));
    }

    // No descriptors left: a file is opened for each read instead.
    const auto* deep = folder->Find("a\\b\\c\\d\\e\\f\\deep.bin");
    const std::string bytes = Bytes(*folder, *deep, 0, 5000);
    rlimit limit{};
    getrlimit(RLIMIT_NOFILE, &limit);
    const int next = dup(0);
    close(next);
    const rlimit none{ rlim_t(next), limit.rlim_max };
    setrlimit(RLIMIT_NOFILE, &none);
    bool gone = false;
    const int descriptor = folder->Acquire(*deep, &gone);
    setrlimit(RLIMIT_NOFILE, &limit);
    std::string late(5000, '\0');
    assert(descriptor == -1 && !gone && folder->Read(descriptor, *deep, 0, late.data(), 5000) == 5000 && late == bytes);

    // The drive is pulled out: what is open or known answers nothing.
    fs::rename(base / "Unpacked game", base / "gone");
    assert(folder->Acquire(*deep, &gone) == -1 && gone);
    assert(folder->Read(-1, *deep, 0, late.data(), 5000) == 0);
    assert(!ReadVolume::OpenDisc((base / "Unpacked game").string(), error) && !error.empty());
    // Nothing was written to it.
    size_t count = 0;
    for (const auto& entry : fs::recursive_directory_iterator(base / "gone")) count += entry.is_regular_file();
    assert(count == names.size());
    fs::remove_all(base);
}
