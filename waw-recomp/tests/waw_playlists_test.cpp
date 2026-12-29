// relay/playlists_waw.info against what World at War's own parser takes: its
// limits, its order, and a picture for everything Find Match shows.
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>

int main()
{
    std::ifstream file(MW2_PLAYLISTS);
    assert(file);
    struct Row { std::string category, icon, name; int maps = 0; size_t rules = 0; };
    std::set<std::string> gametypes, categories, pictured;
    std::map<int, Row> rows;
    std::string line, block, key;
    int coopIcons = 0;
    while (std::getline(file, line))
    {
        if (line.empty() || line.rfind("//", 0) == 0) continue;
        std::istringstream words(line);
        std::string word, value;
        words >> word;
        std::getline(words >> std::ws, value);
        if (word == "version") { assert(std::stoi(value) >= 2); continue; }
        if (word == "gametype" || word == "category" || word == "playlist" || word == "categoryCoop" || word == "playlistCoop")
        {
            block = word;
            key = value;
            if (word == "gametype") assert(key.size() < 16 && gametypes.insert(key).second);
            if (word == "category") assert(key.size() < 32 && rows.empty() && categories.insert(key).second);
            if (word == "playlist") assert(std::stoi(key) == int(rows.size()) && rows.size() < 32 && (rows[std::stoi(key)], true));
            continue;
        }
        assert(word != "minparty");
        if (block == "categoryCoop" || block == "playlistCoop") { coopIcons += word == "icon"; continue; }   // the campaign's
        const size_t quote = value.find('"');
        const std::string text = quote == std::string::npos ? "" : value.substr(quote + 1, value.size() - quote - 2);
        if (word == "name") { assert(!text.empty() && text.size() < 64); if (block == "playlist") rows[std::stoi(key)].name = text; }
        else if (word == "description") assert(text.size() < 256);
        else if (word == "icon") { assert(value.size() < 32 && block != "gametype"); if (block == "playlist") rows[std::stoi(key)].icon = value; else pictured.insert(key); }
        else if (word == "script") assert(value.size() < 16 && block == "gametype");
        else if (word == "teambased") assert(block == "gametype");
        else if (word == "categories") { assert(categories.count(value)); rows[std::stoi(key)].category = value; }
        else if (word == "rule") assert(!value.empty() && block == "playlist" && (rows[std::stoi(key)].rules += value.size() + 1) < 1024);
        else if (word == "maxparty") assert(std::stoi(value) >= 1 && std::stoi(value) <= 9);
        else
        {
            // A map: its name, the game type and how often.
            const size_t first = line.find(','), second = line.find(',', first + 1);
            assert(line.rfind("mp_", 0) == 0 && second != std::string::npos && block == "playlist");
            assert(gametypes.count(line.substr(first + 1, second - first - 1)));
            assert(++rows[std::stoi(key)].maps <= 128);
        }
    }
    assert(gametypes.size() <= 32 && categories.size() <= 32 && pictured == categories);
    for (const auto& [number, row] : rows) assert(row.maps && !row.icon.empty() && !row.category.empty());
    assert(coopIcons == 3);
    // Players' settings hold these two numbers.
    assert(rows[0].name == "Team Deathmatch" && rows[1].name == "Free-for-all" && rows.size() == 12);
    std::puts("waw playlists: ok");
}
