// The builder as a command, on a PC: the same code the console runs.
#include "../core/build.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

int main(int argc, char** argv)
{
    build::Request request;
    for (int i = 1; i + 1 < argc; i += 2)
    {
        const std::string value = argv[i + 1];
        if (!std::strcmp(argv[i], "--kit")) request.kit = value;
        else if (!std::strcmp(argv[i], "--image")) request.image = value;
        else if (!std::strcmp(argv[i], "--title")) request.title = value;
        else if (!std::strcmp(argv[i], "--jobs")) request.jobs = std::atoi(argv[i + 1]);
        else if (!std::strcmp(argv[i], "--keep")) request.keep = value;
        else if (!std::strcmp(argv[i], "--program")) request.only = value;
        else { request.kit.clear(); break; }
    }
    if (request.kit.empty() || request.image.empty() || request.title.empty())
    {
        std::fprintf(stderr, "usage: port-builder --kit DIR --image DISC.iso --title DIR [--jobs N] [--keep DIR] [--program NAME]\n");
        return 2;
    }
    request.log = [](const std::string& line) { std::printf("%s\n", line.c_str()); std::fflush(stdout); };
    std::string error;
    if (build::Run(request, error)) return 0;
    std::fprintf(stderr, "port-builder: %s\n", error.c_str());
    return 1;
}
