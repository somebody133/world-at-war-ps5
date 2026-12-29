#include "folder.h"

#include <cstdio>
#include <dirent.h>
#include <strings.h>
#include <sys/stat.h>

namespace
{
    void Count(const std::string& folder, int depth, uint64_t& files, uint64_t& bytes)
    {
        DIR* open = opendir(folder.c_str());
        if (!open) return;
        std::vector<std::string> folders;
        while (const dirent* entry = readdir(open))
        {
            const std::string name = entry->d_name;
            if (name[0] == '.' || name[0] == '$') continue;
            struct stat info{};
            if (stat((folder + "/" + name).c_str(), &info) != 0) continue;
            if (S_ISDIR(info.st_mode)) folders.push_back(folder + "/" + name);
            // The programs' own sizes depend on how they were decrypted.
            else if (depth || name.size() < 4 || strcasecmp(name.c_str() + name.size() - 4, ".xex") != 0) files++, bytes += uint64_t(info.st_size);
        }
        closedir(open);
        if (depth < 16) for (const std::string& next : folders) Count(next, depth + 1, files, bytes);
    }
}

bool folder::ReadRootFile(const std::string& folder, const std::string& name, uint64_t limit, std::vector<uint8_t>& data, std::string& error)
{
    std::string path;
    if (DIR* open = opendir(folder.c_str()))
    {
        while (const dirent* entry = readdir(open)) if (strcasecmp(entry->d_name, name.c_str()) == 0) path = folder + "/" + entry->d_name;
        closedir(open);
    }
    if (path.empty()) { error = "The folder has no " + name + "."; return false; }
    std::FILE* file = std::fopen(path.c_str(), "rb");
    struct stat info{};
    const bool good = file && fstat(fileno(file), &info) == 0 && uint64_t(info.st_size) <= limit &&
                      (data.resize(size_t(info.st_size)), std::fread(data.data(), 1, data.size(), file) == data.size());
    if (file) std::fclose(file);
    if (!good) error = path + " cannot be read, or is too large to be the game's.";
    return good;
}

bool folder::Whole(const std::string& folder, uint64_t files, uint64_t bytes, std::string& error)
{
    uint64_t has = 0, size = 0;
    Count(folder, 0, has, size);
    if (has >= files && size >= bytes) return true;
    error = "This folder is not complete.\nIt has " + std::to_string(has) + " files (" + std::to_string(size >> 20) + " MB) of the game's " +
            std::to_string(files) + " (" + std::to_string(bytes >> 20) + " MB). Copy all of it again.";
    return false;
}
