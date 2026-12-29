#include "recipe.h"
#include "system.h"

#include <algorithm>
#include <cstdlib>
#include <cstdio>
#include <sstream>

bool ReadFile(const std::string& path, std::string& text)
{
    std::FILE* file = std::fopen(path.c_str(), "rb");
    if (!file) return false;
    text.clear();
    char part[1 << 16];
    while (const size_t got = std::fread(part, 1, sizeof part, file)) text.append(part, got);
    const bool whole = !std::ferror(file);
    std::fclose(file);
    return whole;
}

bool Recipe::Load(const std::string& kit, std::string& error)
{
    std::string text;
    if (!ReadFile(kit + "/recipe.txt", text)) { error = "the kit has no recipe.txt"; return false; }
    std::istringstream lines(text);
    for (std::string line; std::getline(lines, line);)
    {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        const size_t space = line.find(' ');
        const std::string key = line.substr(0, space), value = space == line.npos ? "" : line.substr(space + 1);
        if (key == "game") game = value;
        else if (key == "edition") edition = value;
        else if (key == "short") shortName = value;
        else if (key == "year") year = value;
        else if (key == "id") id = value;
        else if (key == "companies") companies = value;
        else if (key == "takes") takes = value;
        else if (key == "system")
        {
            if (!(system = FindSystem(value))) { error = "this builder makes no games of the system " + value; return false; }
        }
        else if (key == "test") test = value == "yes";
        else if (key == "files") files = std::strtoull(value.c_str(), nullptr, 10);
        else if (key == "bytes") bytes = std::strtoull(value.c_str(), nullptr, 10);
        else if (key == "settings") settings = value;
        else if (key == "image-setting") imageSetting = value;
        else if (key == "program") { programs.emplace_back(); programs.back().name = value; }
        else if (programs.empty()) { error = "recipe.txt: \"" + key + "\" comes before any program"; return false; }
        else if (Program& p = programs.back(); key == "executable") p.executable = value;
        else if (key == "sha256") p.sha256 = value;
        else if (key == "library") p.library = value;
        else if (key == "output") p.output = value;
        else if (key == "code") p.code = value;
        else if (key == "place") p.place = value;
        else if (key == "define") p.defines.push_back(value);
        else if (system && std::count(system->options.begin(), system->options.end(), key)) p.options[key] = value;
        else { error = "recipe.txt: unknown line \"" + key + "\""; return false; }
    }
    if (!system) { error = "recipe.txt names no system"; return false; }
    for (const auto& [key, value] : std::map<std::string, std::string>{ { "game", game }, { "short", shortName }, { "year", year }, { "edition", edition },
                                                                       { "id", id }, { "companies", companies } })
        if (value.empty()) { error = "recipe.txt has no line \"" + key + "\""; return false; }
    if (programs.empty()) { error = "recipe.txt names no program"; return false; }
    for (const Program& p : programs)
        if (p.executable.empty() || p.sha256.empty() || p.library.empty() || p.output.empty())
        {
            error = "recipe.txt: the program " + p.name + " is not complete";
            return false;
        }
    return true;
}
