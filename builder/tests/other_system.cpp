// That a game of another console needs nothing of the shared part changed: a
// made-up system, whose image is one file with the C of the game in it, built
// by the same core. other-system KIT IMAGE TITLE_FOLDER (tests/sample_kit.sh's kit, and what this prints with no arguments as the image)
#include "../core/build.h"
#include "../core/recipe.h"
#include "../core/system.h"

#include <cstdio>
#include <unistd.h>

// In place of systems/systems.cpp's.
const std::vector<System>& Systems()
{
    static const std::vector<System> all = [] {
        System s;
        s.name = "made-up";
        s.console = "made-up console";
        s.maker = "Nobody";
        s.media = "your own made-up cartridge";
        s.endings = { ".rom" };
        s.options = { "name" };
        s.read = [](const std::string& image, const Program&, std::vector<uint8_t>& data, std::string& error) {
            std::string text;
            if (!ReadFile(image, text)) { error = "cannot read " + image; return false; }
            data.assign(text.begin(), text.end());
            return true;
        };
        s.identify = [](const std::vector<uint8_t>&) { return std::string("made up"); };
        s.translate = [](const std::string&, const Program& program, const std::vector<uint8_t>& data, Translation& out, std::string&) {
            out.tree["game.h"] = "#define NAME \"" + program.Option("name") + "\"\n";
            out.tree["game.c"] = "#include \"game.h\"\n" + std::string(data.begin(), data.end());
            out.summary = "made up";
            return true;
        };
        return std::vector<System>{ s };
    }();
    return all;
}

int main(int count, char** arguments)
{
    // The runtime of the sample kit is World at War's, which wants these of a game.
    const char* const game = "extern \"C\" { extern const struct { unsigned long long guest; void* host; } PPCFuncMappings[1] = {}; const char* made_up_name = NAME; }\n";
    if (count == 1) { std::fputs(game, stdout); return 0; }
    if (count != 4) return 2;
    const std::string title = arguments[3];
    build::Request request;
    request.kit = arguments[1], request.image = arguments[2], request.title = title, request.jobs = 1;
    request.log = [](const std::string& line) { std::puts(line.c_str()); };
    std::string error;
    if (!build::Check(request.kit, request.image, error) || !build::Run(request, error)) { std::printf("FAILED %s\n", error.c_str()); return 1; }
    const auto there = [&](const char* name) { return access((title + "/" + name).c_str(), F_OK) == 0; };
    const bool good = there("eboot.bin") && !there("game");
    std::printf("%s a game of another system\n", good ? "ok    " : "FAILED");
    return !good;
}
