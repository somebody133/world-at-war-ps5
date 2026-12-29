// The builder's screens without a console: a whole run from the search to the
// build on a made-up disc (make_sample.py), with a picture of each page.
//   screens-test KIT IMAGES TITLE_FOLDER PICTURES      (IMAGES has right/, copy/ and wrong/: the game twice, and another disc; IMAGES-encrypted has it encrypted, -short with a file missing,
//   -own only its programs, in game/)
#include "../title/screens.h"

#include <cstdio>
#include <cstdlib>
#include <unistd.h>

namespace
{
    std::string g_pictures;
    void Picture(Screens& screens, const char* name)
    {
        Pen pen;
        screens.Draw(pen);
        Canvas canvas;
        canvas.width = 1920, canvas.height = 1080;
        pen.Draw(canvas);
        std::vector<unsigned char> pixels;
        for (const uint32_t p : canvas.pixels) for (const int shift : { 16, 8, 0 }) pixels.push_back((unsigned char)(p >> shift));
        std::FILE* file = std::fopen((g_pictures + "/" + name + ".ppm").c_str(), "wb");
        std::fprintf(file, "P6\n%d %d\n255\n", canvas.width, canvas.height);
        std::fwrite(pixels.data(), 1, pixels.size(), file);
        std::fclose(file);
    }

    // Frames until the page is another one than `from`.
    void Leave(Screens& screens, Screens::Page from)
    {
        for (int i = 0; i < 60000 && screens.Current() == from; i++) { screens.Update(0); usleep(5000); }
    }
    bool Press(Screens& screens, Screens::Button button) { screens.Update(0); return screens.Update(button); }
    void Expect(Screens& screens, Screens::Page page, const char* what)
    {
        const bool good = screens.Current() == page;
        std::printf("%s %s\n", good ? "ok    " : "FAILED", what);
        if (!good) { Picture(screens, "failed"); std::exit(1); }
    }
}

int main(int count, char** arguments)
{
    if (count != 5) return 2;
    using Page = Screens::Page;
    using enum Screens::Button;
    g_pictures = arguments[4];
    const std::string images = arguments[2];
    {
        Screens empty({ arguments[3], arguments[1], { "/nowhere" } });
        for (int i = 0; i < 100; i++) empty.Update(i % 2 ? Up : Square);
        Expect(empty, Page::Notice, "nothing starts before the notice is accepted");
        Picture(empty, "notice");
        Press(empty, Cross);
        Leave(empty, Page::Looking);
        Expect(empty, Page::Choose, "no image found");
        Picture(empty, "none");
        Press(empty, Cross);
        Expect(empty, Page::Choose, "cross does nothing without an image");
        Press(empty, Triangle);
        Press(empty, Cross);
        Expect(empty, Page::Browse, "with no place there is nothing to open");
        Press(empty, Circle);
        Expect(empty, Page::Choose, "and circle leaves");
    }
    {
        Screens wrong({ arguments[3], arguments[1], { images + "/wrong" } });
        Press(wrong, Cross);
        Leave(wrong, Page::Looking);
        Expect(wrong, Page::Choose, "a disc of something else is not offered");
        Picture(wrong, "wrong");
        Press(wrong, Cross);
        Expect(wrong, Page::Choose, "and cannot be built");
        Press(wrong, Triangle);
        Press(wrong, Cross);
        Press(wrong, Cross);
        Leave(wrong, Page::Checking);
        Expect(wrong, Page::Failed, "nor when the player points at it");
        Picture(wrong, "failed-disc");
        Press(wrong, Cross);
        Expect(wrong, Page::Choose, "after which there is a choice again");
    }
    {
        Screens locked({ arguments[3], arguments[1], { images + "-encrypted" } });
        Press(locked, Cross);
        Leave(locked, Page::Looking);
        Expect(locked, Page::Choose, "a copy that is still encrypted is not offered");
        Picture(locked, "encrypted");
        Press(locked, Triangle);
        Press(locked, Cross);
        Press(locked, Cross);
        Leave(locked, Page::Checking);
        Expect(locked, Page::Failed, "nor built when the player points at it");
        Picture(locked, "encrypted-failed");
        Press(locked, Cross);
    }
    {
        Screens part({ arguments[3], arguments[1], { images + "-short" } });
        Press(part, Cross);
        Leave(part, Page::Looking);
        Expect(part, Page::Choose, "a folder that is not all there is not offered");
        Picture(part, "short");
        // What a build leaves in the title's own folder is no copy, and not worth a word.
        const std::string own = images + "-own";
        Screens built({ own, arguments[1], { own } });
        Press(built, Cross);
        Leave(built, Page::Looking);
        Expect(built, Page::Choose, "the built game's own programs are not a copy");
        Picture(built, "own");
    }
    {
        Screens both({ arguments[3], arguments[1], { images + "/right", images + "/copy" } });
        Press(both, Cross);
        Leave(both, Page::Looking);
        Expect(both, Page::Choose, "two copies are there to choose from");
        Picture(both, "choose");
        Press(both, Triangle);
        Picture(both, "drives");
        Press(both, Circle);
        Expect(both, Page::Choose, "circle goes back");
        Press(both, Up);
        Press(both, Square);
        Leave(both, Page::Looking);
        Expect(both, Page::Choose, "square looks again");
        Press(both, Circle);
    }
    {
        Places places{ arguments[3], arguments[1], { images } };
        Screens deep(places);
        Press(deep, Cross);
        Leave(deep, Page::Looking);
        Press(deep, Triangle);
        Press(deep, Cross);
        Picture(deep, "folder");
        Press(deep, Down);
        Press(deep, Cross);
        Picture(deep, "file");
        Press(deep, Circle);
        Press(deep, Circle);
        Expect(deep, Page::Browse, "each folder has its way up");
        Press(deep, Circle);
        Expect(deep, Page::Choose, "which ends at the places searched");
    }
    {
        // The title's own folder has the name the player gave it.
        Places places{ images, arguments[1], { images } };
        places.shown = "/data/homebrew/PPSA99242";
        Screens named(places);
        Press(named, Cross);
        Leave(named, Page::Looking);
        Picture(named, "named");
        Expect(named, Page::Choose, "two in one place");
        Press(named, Triangle);
        Press(named, Cross);
        Press(named, Up);
        Press(named, Cross);
        Press(named, Cross);
        Leave(named, Page::Checking);
        Expect(named, Page::Failed, "a wrong disc there is refused");
        Picture(named, "named-failed");
    }
    {
        Screens declined({ arguments[3], arguments[1], { images } });
        declined.Update(0);
        std::printf("%s circle at the notice closes\n", declined.Update(Circle) ? "FAILED" : "ok    ");
    }
    Screens screens({ arguments[3], arguments[1], { images + "/right", images + "/wrong" } });
    Press(screens, Cross);
    Leave(screens, Page::Looking);
    // The folder has another disc too, which is not offered.
    Expect(screens, Page::Choose, "one right disc is shown too");
    Picture(screens, "one");
    Press(screens, Cross);
    Leave(screens, Page::Checking);
    Expect(screens, Page::Building, "cross checks it and builds");
    Press(screens, Circle);
    Expect(screens, Page::Stopping, "circle asks first");
    Press(screens, Circle);
    Expect(screens, Page::Building, "circle again goes on");
    for (int i = 0; i < 2000; i++) { screens.Update(0); usleep(5000); }
    Picture(screens, "building");
    Press(screens, Circle);
    Press(screens, Cross);
    Leave(screens, Page::Stopping);
    Expect(screens, Page::Choose, "a stopped build goes back to the images");
    Expect(screens, access((std::string(arguments[3]) + "/eboot.bin").c_str(), F_OK) != 0 ? Page::Choose : Page::Done, "and leaves no program");
    Press(screens, Cross);
    Leave(screens, Page::Checking);
    Leave(screens, Page::Building);
    Expect(screens, Page::Done, "a build finishes");
    Picture(screens, "done");
    screens.Update(0);
    const bool goesOn = screens.Update(Cross);
    std::printf("%s cross asks for the game\n", !goesOn && screens.Play() ? "ok    " : "FAILED");
    return goesOn || !screens.Play();
}
