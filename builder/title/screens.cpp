#include "screens.h"

#include "../core/build.h"
#include "../core/system.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <dirent.h>
#include <sstream>
#include <strings.h>
#include <sys/stat.h>

namespace
{
    // The look and the wording of the first page are one template for every builder.
    constexpr Colour kGround = 0x0D0F0E, kInk = 0xF2F4F3, kSoft = 0x9BA29F, kLine = 0x393F3D, kPanel = 0x1D2120, kRing = 0x95A09C, kLit = 0xE7A33E, kRow = 0x181C1B,
                     kGood = 0x5FCF86, kBad = 0xF0705E;
    constexpr int kLeft = 242, kRight = 3840 - kLeft, kAcross = kRight - kLeft;
    constexpr int kBig = 88, kBody = 54, kSub = 41, kSmall = 40;       // the heights of capital letters
    constexpr size_t kShown = 8;
    constexpr int kDeepest = 4;
    constexpr size_t kMostEntries = 40000;

    using Clock = std::chrono::steady_clock;

    bool Ends(const std::string& name, const System& system)
    {
        return std::any_of(system.endings.begin(), system.endings.end(), [&](const std::string& ending) {
            return name.size() > ending.size() && strcasecmp(name.c_str() + name.size() - ending.size(), ending.c_str()) == 0;
        });
    }

    // Whether a folder is a game unpacked: it has the file that says so.
    bool Unpacked(const std::string& folder, const System& system)
    {
        DIR* open = system.folder.empty() ? nullptr : opendir(folder.c_str());
        bool has = false;
        while (const dirent* entry = open ? readdir(open) : nullptr)
            if (strcasecmp(entry->d_name, system.folder.c_str()) == 0) { has = true; break; }
        if (open) closedir(open);
        return has;
    }

    // A folder for a USB drive is there without one too: with a drive it is another device than the folder it is in.
    bool There(const std::string& place)
    {
        struct stat own{}, above{};
        if (stat(place.c_str(), &own) != 0 || !S_ISDIR(own.st_mode)) return false;
        if (!place.starts_with("/mnt/usb")) return true;
        return stat("/mnt", &above) != 0 || own.st_dev != above.st_dev;
    }

    void Search(const std::string& folder, int depth, size_t& entries, const std::atomic<bool>& stop, const System& system, const auto& found)
    {
        if (Unpacked(folder, system)) { found(folder, uint64_t(0)); return; }      // nothing further down is another game
        DIR* open = opendir(folder.c_str());
        if (!open) return;
        std::vector<std::string> folders;
        while (const dirent* entry = readdir(open))
        {
            if (stop || ++entries > kMostEntries) break;
            const std::string name = entry->d_name;
            if (name[0] == '.' || name[0] == '$') continue;
            const std::string path = folder + "/" + name;
            struct stat info{};
            if (stat(path.c_str(), &info) != 0) continue;
            if (S_ISDIR(info.st_mode)) folders.push_back(path);
            else if (uint64_t(info.st_size) >= system.smallest && Ends(name, system))
                found(path, uint64_t(info.st_size));
        }
        closedir(open);
        if (depth < kDeepest) for (const std::string& next : folders) if (!stop) Search(next, depth + 1, entries, stop, system, found);
    }

    std::vector<std::string> Wrapped(const std::string& text, int capital, int width = kAcross)
    {
        std::vector<std::string> lines;
        std::istringstream given(text);
        for (std::string whole; std::getline(given, whole);)
        {
            std::string line;
            std::istringstream words(whole);
            for (std::string word; words >> word;)
            {
                const std::string longer = line.empty() ? word : line + " " + word;
                if (!line.empty() && Pen::Width(capital, longer) > width) { lines.push_back(line); line = word; }
                else line = longer;
                // A word that is no word, such as a long path.
                while (Pen::Width(capital, line) > width)
                {
                    size_t fits = line.size() - 1;
                    while (fits > 1 && Pen::Width(capital, line.substr(0, fits)) > width) fits--;
                    lines.push_back(line.substr(0, fits));
                    line = line.substr(fits);
                }
            }
            lines.push_back(line);
        }
        return lines;
    }

    // The end of a path says more than its beginning.
    std::string Fitted(const std::string& text, int capital, int width = kAcross)
    {
        if (Pen::Width(capital, text) <= width) return text;
        size_t from = 1;
        while (from < text.size() && Pen::Width(capital, "..." + text.substr(from)) > width) from++;
        return "..." + text.substr(from);
    }

    std::string Time(double seconds)
    {
        char text[32];
        std::snprintf(text, sizeof text, "%d:%02d", int(seconds) / 60, int(seconds) % 60);
        return text;
    }
}

struct Screens::Shared
{
    std::mutex lock;
    std::atomic<bool> stop{ false }, finished{ false };
    std::vector<Image> images;
    std::vector<std::string> drives;
    std::string others;
    bool good = false;
    std::string error, step;
    std::vector<std::string> log;
    int done = 0, total = 0;
    double whole = 0;
    Clock::time_point began = Clock::now(), ended = began;
};

Screens::Screens(Places where) : places(std::move(where))
{
    if (!recipe.Load(places.kit, error)) page = Page::Failed;
}
Screens::~Screens() { Join(); }

void Screens::Join()
{
    if (shared) shared->stop = true;
    if (work.joinable()) work.join();
}

// A path as the player knows it: the console has another name for the title's own folder.
std::string Screens::Where(const std::string& path) const
{
    if (places.shown.empty() || (path != places.title && !path.starts_with(places.title + "/"))) return path;
    return places.shown + path.substr(places.title.size());
}

// A message with such paths in it.
std::string Screens::Told(std::string text) const
{
    if (places.shown.empty()) return text;
    const std::string own = places.title + "/", known = places.shown + "/";
    for (size_t at = 0; (at = text.find(own, at)) != text.npos; at += known.size()) text.replace(at, own.size(), known);
    return text;
}

// The folder in the title's own that a build puts the programs in.
std::string Screens::Placed() const
{
    const std::string place = recipe.programs.empty() ? "" : recipe.programs[0].place;
    return place.substr(0, place.rfind('/') == place.npos ? 0 : place.rfind('/'));
}

void Screens::Look()
{
    Join();
    page = Page::Looking;
    chosen = 0;
    images.clear();
    others.clear();
    shared = std::make_shared<Shared>();
    work = std::thread([s = shared, folders = places.search, kit = places.kit, system = recipe.system, own = places.title + "/" + Placed()] {
        size_t entries = 0;
        std::vector<Image> found;
        for (const std::string& folder : folders)
            Search(folder, 0, entries, s->stop, *system, [&](const std::string& path, uint64_t size) { found.push_back({ path, size }); });
        std::sort(found.begin(), found.end(), [](const Image& a, const Image& b) { return a.path < b.path; });
        std::string names, why;
        for (const Image& image : found)
        {
            if (s->stop) break;
            std::string wrong;
            if (build::Check(kit, image.path, wrong)) { s->images.push_back(image); continue; }
            if (image.path == own) continue;        // where the game keeps its programs once it is built
            std::fprintf(stderr, "builder: not offered: %s: %s\n", image.path.c_str(), wrong.c_str());
            names += (names.empty() ? "" : ", ") + image.path.substr(image.path.rfind('/') + 1);
            if (why.empty()) why = wrong;
        }
        if (!names.empty()) s->others = "Found, but can't be used: " + names + "\n" + why;
        for (const std::string& place : folders)
            if (There(place) || std::any_of(s->images.begin(), s->images.end(), [&](const Image& image) { return image.path.starts_with(place + "/"); }))
                s->drives.push_back(place);
        s->finished = true;
    });
}

// What the player can open in a folder: the folders in it, then the images. None is the places searched, and
// there is no way out of those.
void Screens::Open(const std::string& next)
{
    page = Page::Browse;
    folder = next;
    entry = 0;
    entries.clear();
    if (folder.empty())
    {
        for (const std::string& place : drives) entries.push_back({ place, Where(place), !Unpacked(place, *recipe.system) });
        return;
    }
    DIR* open = opendir(folder.c_str());
    if (!open) return;
    size_t read = 0;
    while (const dirent* found = readdir(open))
    {
        if (++read > kMostEntries) break;
        const std::string name = found->d_name, path = folder + "/" + name;
        struct stat info{};
        if (name[0] == '.' || name[0] == '$' || stat(path.c_str(), &info) != 0) continue;
        if (S_ISDIR(info.st_mode)) entries.push_back({ path, name, !Unpacked(path, *recipe.system) });
        else if (Ends(name, *recipe.system)) entries.push_back({ path, name, false });
    }
    closedir(open);
    std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) { return a.folder != b.folder ? a.folder : a.name < b.name; });
}

// One folder up, with the one left still picked.
void Screens::Leave()
{
    if (folder.empty()) { page = Page::Choose; return; }
    const std::string left = folder;
    const bool top = std::find(drives.begin(), drives.end(), left) != drives.end();
    Open(top ? "" : left.substr(0, left.rfind('/')));
    for (size_t i = 0; i < entries.size(); i++) if (entries[i].path == left) entry = i;
}

void Screens::Check(const std::string& image)
{
    Join();
    page = Page::Checking;
    taken = image;
    shared = std::make_shared<Shared>();
    work = std::thread([s = shared, kit = places.kit, image] {
        s->good = build::Check(kit, image, s->error);
        s->finished = true;
    });
}

void Screens::Build()
{
    Join();
    page = Page::Building;
    shared = std::make_shared<Shared>();
    work = std::thread([s = shared, where = places, image = taken] {
        build::Request request;
        request.kit = where.kit, request.title = where.title, request.image = image, request.jobs = where.jobs, request.cancel = &s->stop;
        request.log = [&](const std::string& line) {
            std::fprintf(stderr, "builder: %s\n", line.c_str());
            std::lock_guard guard(s->lock);
            s->log.push_back(line);
        };
        request.progress = [&](const std::string& step, int done, int total, double whole) {
            std::lock_guard guard(s->lock);
            s->step = step, s->done = done, s->total = total, s->whole = std::max(s->whole, whole);
        };
        std::string error;
        const bool good = build::Run(request, error);
        if (!good) std::fprintf(stderr, "builder: FAILED: %s\n", error.c_str());
        std::lock_guard guard(s->lock);
        s->good = good, s->error = error, s->ended = Clock::now();
        s->finished = true;
    });
}

bool Screens::Update(uint16_t buttons)
{
    const uint16_t pressed = buttons & ~before;
    before = buttons;
    const bool finished = shared && shared->finished;
    switch (page)
    {
    case Page::Notice:
        if (pressed & Circle) return false;
        if (pressed & Cross) Look();
        break;
    case Page::Looking:
        if (finished)
        {
            images = shared->images, drives = shared->drives, others = Told(shared->others);
            page = Page::Choose;
        }
        else if (pressed & Circle) return false;
        break;
    case Page::Choose:
        if (pressed & Circle) return false;
        if (pressed & Square) Look();
        else if (pressed & Triangle) Open("");
        else if (images.empty()) break;
        else if (pressed & Up) chosen = chosen ? chosen - 1 : images.size() - 1;
        else if (pressed & Down) chosen = (chosen + 1) % images.size();
        else if (pressed & Cross) Check(images[chosen].path);
        break;
    case Page::Browse:
        if (pressed & Circle) Leave();
        else if (entries.empty()) break;
        else if (pressed & Up) entry = entry ? entry - 1 : entries.size() - 1;
        else if (pressed & Down) entry = (entry + 1) % entries.size();
        else if (pressed & Cross)
        {
            const Entry picked = entries[entry];
            if (picked.folder) Open(picked.path);
            else Check(picked.path);
        }
        break;
    case Page::Checking:
        if (!finished) break;
        if (shared->good) Build();
        else { error = Told(shared->error); page = Page::Failed; }
        break;
    case Page::Building:
    case Page::Stopping:
        if (finished)
        {
            error = Told(shared->error);
            page = shared->good ? Page::Done : error == "cancelled" ? Page::Choose : Page::Failed;
        }
        else if (page == Page::Building) { if (pressed & Circle) page = Page::Stopping; }
        else if (pressed & Cross) shared->stop = true;
        else if ((pressed & Circle) && !shared->stop) page = Page::Building;
        break;
    case Page::Done:
        play = pressed & Cross;
        return !(pressed & (Cross | Circle));
    case Page::Failed:
        if ((pressed & (Cross | Circle)) && !recipe.system) return false;
        if (pressed & (Cross | Circle)) page = Page::Choose;
        break;
    }
    return true;
}

void Screens::Draw(Pen& pen)
{
    int y = 440;        // the middle of the next line
    const auto say = [&](Colour colour, const std::string& text, int capital = kBody, bool bold = false) {
        for (const std::string& line : Wrapped(text, capital)) { pen.Text(kLeft, y, capital, line, colour, bold); y += capital * 2; }
    };
    const auto divider = [&](int at) { pen.Box(kLeft, at, kAcross, 4, kLine); };
    // A button of the controller and what it does; gives where the next one starts.
    enum class Sign { Cross, Circle, Square, Triangle };
    const auto button = [&](int x, int middle, Sign sign, const std::string& text, int gap, bool bold = false) {
        constexpr int kSize = 94;
        const int top = middle - kSize / 2;
        pen.Pill(x, top, kSize, kSize, 6, kRing);
        if (sign == Sign::Cross) pen.Strokes(x + 26, top + 26, 42, 8, kInk);
        else if (sign == Sign::Circle) pen.Pill(x + 24, top + 24, 46, 46, 8, kInk);
        else if (sign == Sign::Triangle) pen.Triangle(x + 20, top + 18, 54, 48, 8, kInk);
        else
        {
            pen.Box(x + 27, top + 27, 40, 40, kInk);
            pen.Box(x + 35, top + 35, 24, 24, kGround);
        }
        pen.Text(x + kSize + gap, middle, kBody, text, kInk, bold);
        return x + kSize + gap + Pen::Width(kBody, text, bold) + 130;
    };
    // A line of the first page: a longer name in it makes it a little smaller, not another line.
    const auto line = [&](int middle, int capital, const std::string& text, Colour colour, bool bold = false) {
        while (Pen::Width(capital, text, bold) > kAcross) capital--;
        pen.Text(kLeft, middle, capital, text, colour, bold);
    };
    const auto hints = [&](std::initializer_list<std::pair<Sign, const char*>> all) {
        int x = kLeft;
        for (const auto& [sign, text] : all) x = button(x, 1993, sign, text, 36);
    };
    // A page of paths: what to do, a softer line or two, and the rows with one of them picked.
    const auto list = [&](const std::string& head, const std::string& soft, size_t count, size_t picked, const auto& row) {
        pen.Text(kLeft, 429, 55, head, kInk, true);
        y = 528;
        for (const std::string& each : Wrapped(soft, kSub)) { pen.Text(kLeft, y, kSub, each, kSoft); y += 84; }
        const int top = y - 12;
        const size_t fit = std::min<size_t>(kShown, size_t(1866 - top) / 152), first = picked < fit ? 0 : picked - fit + 1;
        for (size_t i = first; i < count && i < first + fit; i++)
        {
            const int at = top + int(i - first) * 152;
            const auto [text, kind] = row(i);
            if (i == picked) { pen.Round(kLeft - 2, at, kAcross + 4, 136, 20, kRow); pen.Round(kLeft - 2, at, 20, 136, 10, kLit); }
            const int w = Pen::Width(kSub, kind);
            pen.Text(320, at + 66, 55, Fitted(text, 55, 3540 - 320 - w - 80), kInk);
            pen.Text(3540 - w, at + 68, kSub, kind, kSoft);
        }
    };
    const auto kind = [&](const std::string& path) {
        if (!recipe.system->folder.empty() && !Ends(path, *recipe.system)) return std::string("Game folder");
        std::string text = path.substr(path.rfind('.') + 1);
        for (char& c : text) c = char(toupper((unsigned char)c));
        return text;
    };
    const auto frame = [&](const std::string& right) {
        pen.Box(0, 0, 3840, 2160, kGround);
        pen.Box(0, 0, 3840, 16, kLit);
        pen.Text(kLeft, 203, kBig, recipe.shortName.empty() ? "Builder" : recipe.shortName + " Builder", kInk, true);
        pen.Text(kRight - Pen::Width(kBody, right), 203, kBody, right, kSoft);
        divider(322);
        divider(1881);
    };
    const auto now = Clock::now();

    switch (page)
    {
    case Page::Notice:
        // The same for every game; the recipe and the system fill in what is this one's.
        frame("Please read");
        pen.Text(kLeft, 432, kBig, "Before you start", kInk, true);
        line(585, kBody, "This app only works with your own decrypted copy of:", kInk);
        line(690, kBody, recipe.game + " (" + recipe.year + ") for " + recipe.system->console, kLit, true);
        line(795, kBody, recipe.edition + " (disc ID " + recipe.id + ").", kInk);
        line(900, kBody, "It checks your copy, then builds " + recipe.shortName + " for your PS5 from it. No game files come with it.", kInk);
        if (!recipe.takes.empty()) line(1005, kBody, "Average build time: " + recipe.takes + ".", kInk);
        divider(1082);
        y = 1172;
        for (const std::string& text : { "An unofficial fan project made using Claude AI, not made or approved by " + recipe.companies + ", " + recipe.system->maker + " or Sony.",
                                         std::string("Use only a copy you own. Don't share your copy, or the game this app builds from it."),
                                         std::string("Free software (GPL v3) with no warranty: you use it at your own risk."),
                                         std::string("Keep a jailbroken console signed out of PSN.") })
        {
            line(y, kSmall, text, kSoft);
            y += 97;
        }
        {
            const std::string label = "I UNDERSTAND";
            constexpr int kWide = 986, kHigh = 192, kTop = 1568;
            pen.Pill((3840 - kWide) / 2, kTop, kWide, kHigh, 12, kLit);
button((3840 - (94 + 58 + Pen::Width(kBody, label, true))) / 2, kTop + kHigh / 2, Sign::Cross, label, 58, true);
        }
        hints({ { Sign::Circle, "Quit" } });
        break;
    case Page::Looking:
        frame("Choose your game");
        list("Looking for your copy...", "In this app's own folder and on USB drives", 0, 0, [](size_t) { return std::pair<std::string, std::string>(); });
        hints({ { Sign::Circle, "Quit" } });
        break;
    case Page::Choose:
    {
        // The same template for every builder, like the first page.
        frame("Choose your game");
        std::string see = "Drives it can see: ";
        for (size_t i = 0; i < drives.size(); i++) see += (i ? ", " : "") + Where(drives[i]);
        if (images.empty()) see += "\nPut " + recipe.system->media + " there or on an exFAT USB drive, then search again.";
        list(images.empty() ? "No copy was found" : "Which copy should be used?", see, images.size(), chosen,
             [&](size_t i) { return std::pair(Where(images[i].path), kind(images[i].path)); });
        if (images.empty() && !others.empty()) { y += 40; say(kLit, others, kSmall); }
        if (images.empty()) hints({ { Sign::Triangle, "Find it myself" }, { Sign::Square, "Search again" }, { Sign::Circle, "Quit" } });
        else hints({ { Sign::Cross, "Check and build" }, { Sign::Triangle, "Find it myself" }, { Sign::Square, "Search again" }, { Sign::Circle, "Quit" } });
        break;
    }
    case Page::Browse:
    {
        frame("Choose your game");
        const std::string in = folder.empty() ? "Drives it can see" : Fitted(Where(folder), kSub);
        list("Where is your copy?", entries.empty() ? in + (recipe.system->endings.empty() ? "\nThere is no folder here." : "\nThere is no folder or image here.") : in, entries.size(), entry,
             [&](size_t i) { return std::pair(entries[i].name, entries[i].folder ? std::string(folder.empty() ? "Drive" : "Folder") : kind(entries[i].name)); });
        if (entries.empty()) hints({ { Sign::Circle, "Back" } });
        else hints({ { Sign::Cross, entries[entry].folder ? "Open" : "Check and build" }, { Sign::Circle, "Back" } });
        break;
    }
    case Page::Checking:
        frame("Checking");
        say(kInk, "Checking your copy...", kBig, true);
        break;
    case Page::Building:
    case Page::Stopping:
    {
        std::lock_guard guard(shared->lock);
        frame("Building");
        const double all = std::chrono::duration<double>(now - shared->began).count();
        // All of it is 100, and is shown once it is there: the last step puts the game in its place.
        const int percent = std::min(int(shared->whole * 100), 99);
        pen.Text(kLeft, 520, 210, std::to_string(percent) + "%", kLit, true);
        pen.Box(kLeft, 720, kAcross, 90, kPanel);
        pen.Box(kLeft, 720, kAcross * percent / 100, 90, kLit);
        y = 910;
        say(kInk, shared->step.empty() ? "Starting" : shared->step);
        std::string so = Time(all) + " so far";
        if (shared->total > 0) so = std::to_string(shared->done) + " of " + std::to_string(shared->total) + " files,  " + so;
        // Too early on, a rate says little.
        if (shared->whole > 0.1) so += ",  about " + Time(all * (1 - shared->whole) / shared->whole) + " left";
        say(kInk, so);
        divider(1110);
        y = 1210;
        const size_t lines = shared->log.size();
        for (size_t i = lines > 7 ? lines - 7 : 0; i < lines; i++) { pen.Text(kLeft, y, kSmall, Fitted(shared->log[i], kSmall), kSoft); y += 92; }
        if (shared->stop) pen.Text(kLeft, 1993, kBody, "Stopping...", kSoft);
        else if (page == Page::Stopping) hints({ { Sign::Cross, "Stop the build" }, { Sign::Circle, "Go on" } });
        else hints({ { Sign::Circle, "Stop" } });
        if (page == Page::Building && !shared->stop)
        {
            const std::string stay = "Leave the PS5 on, with this screen open, until it finishes.";
            pen.Text(kRight - Pen::Width(kSmall, stay), 1993, kSmall, stay, kSoft);
        }
        break;
    }
    case Page::Done:
        frame("Finished");
        say(kGood, "Your game is built", kBig, true);
        y += 20;
        say(kInk, "It took " + Time(std::chrono::duration<double>(shared->ended - shared->began).count()) + ". From now on it starts from this icon on the home screen.");
        y += 40;
        say(kSoft, "It plays from " + Where(taken) + ", so leave that where it is" + (taken.starts_with("/mnt/") ? " and keep the drive connected." : "."));
        hints({ { Sign::Cross, "Play" }, { Sign::Circle, "Quit" } });
        break;
    case Page::Failed:
        frame("Stopped");
        say(kBad, "That did not work", kBig, true);
        y += 20;
        say(kInk, error.substr(0, 1000));
        y += 40;
        say(kSoft, "Nothing in the game's folder was changed. The log is builder-log.txt there.", kSmall);
        hints({ { Sign::Cross, "Back" } });
        break;
    }
}
