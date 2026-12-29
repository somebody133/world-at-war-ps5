#include "build.h"
#include "recipe.h"
#include "system.h"

#include "../vendor/ps5build/compile.h"
#include "../vendor/ps5build/link.h"
extern "C"
{
#include "../vendor/ps5link/module.h"
#include "../vendor/ps5link/self.h"
}

#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <pthread.h>
#include <set>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>

namespace
{
    using Clock = std::chrono::steady_clock;
    using Bytes = std::unique_ptr<uint8_t, decltype(&std::free)>;

    constexpr const char* kStep[] = { "Reading the game", "Translating the game's code", "Compiling", "Linking", "Installing" };
    // Where the generated files are, for the compiler: a folder there is none of.
    const std::string kGenerated = "/mem/gen";
    // clang goes as deep as an expression does, and the recompiler's functions are long. The console takes stacks from
    // a title's flexible memory, of which there are some 400 MB in all.
    constexpr size_t kStack = 16u << 20;

    std::string Format(const char* format, ...) __attribute__((format(printf, 1, 2)));
    std::string Format(const char* format, ...)
    {
        char text[2048];
        va_list args;
        va_start(args, format);
        std::vsnprintf(text, sizeof text, format, args);
        va_end(args);
        return text;
    }

    std::string Replace(std::string text, const std::string& what, const std::string& with)
    {
        for (size_t at = 0; (at = text.find(what, at)) != text.npos; at += with.size()) text.replace(at, what.size(), with);
        return text;
    }

    std::string BaseName(const std::string& path) { return path.substr(path.rfind('/') + 1); }

    // An argument a line. A line "{name}" alone stands for a list.
    bool Arguments(const std::string& kit, const char* file, std::vector<std::string>& out, std::string& error)
    {
        std::string text;
        if (!ReadFile(kit + "/" + file, text)) { error = std::string("the kit has no ") + file; return false; }
        std::istringstream lines(text);
        for (std::string line; std::getline(lines, line);)
            if (!line.empty()) out.push_back(Replace(line, "{kit}", kit));
        return true;
    }

    std::vector<const char*> Pointers(const std::vector<std::string>& strings)
    {
        std::vector<const char*> out;
        for (const std::string& s : strings) out.push_back(s.c_str());
        return out;
    }

    // Written beside its place first; a title's files are 0666, and the console
    // starts no program that is not executable.
    bool WritePart(const std::string& path, const void* data, size_t size, std::string& error)
    {
        const std::string part = path + ".part";
        std::FILE* file = std::fopen(part.c_str(), "wb");
        bool good = file && std::fwrite(data, 1, size, file) == size;
        if (file && std::fclose(file) != 0) good = false;
        if (!good) { std::remove(part.c_str()); error = "cannot write " + part + ": is the storage full?"; return false; }
        chmod(part.c_str(), 0777);
        return true;
    }

    bool Place(const std::string& path, std::string& error)
    {
        if (std::rename((path + ".part").c_str(), path.c_str()) == 0) return true;
        error = "cannot put " + path + " in its place";
        return false;
    }

    // The names of an ELF's dynamic symbols: those it defines, or those it wants.
    void DynamicNames(const uint8_t* d, size_t size, bool defined, std::set<std::string>& out)
    {
        const auto u16 = [&](uint64_t o) { return o + 2 <= size ? uint32_t(d[o] | d[o + 1] << 8) : 0u; };
        const auto u32 = [&](uint64_t o) { return u16(o) | u16(o + 2) << 16; };
        const auto u64 = [&](uint64_t o) { return u32(o) | uint64_t(u32(o + 4)) << 32; };
        if (size < 64 || std::memcmp(d, "\177ELF", 4) != 0) return;
        const uint64_t sections = u64(40);
        const uint32_t each = u16(58), count = u16(60);
        for (uint32_t i = 0; i < count; i++)
        {
            const uint64_t h = sections + uint64_t(i) * each;
            if (u32(h + 4) != 11) continue;     // SHT_DYNSYM
            const uint64_t names = sections + uint64_t(u32(h + 40)) * each, text = u64(names + 24), length = u64(names + 32);
            if (text > size || length > size - text) continue;
            for (uint64_t at = u64(h + 24), end = at + u64(h + 32); at + 24 <= end && at + 24 <= size; at += 24)
            {
                const uint32_t name = u32(at);
                if (name == 0 || name >= length || (u16(at + 6) != 0) != defined) continue;
                const char* s = reinterpret_cast<const char*>(d) + text + name;
                const std::string whole(s, strnlen(s, length - name));
                out.insert(whole.substr(0, whole.find('@')));
            }
        }
    }

    std::string Another(const Recipe& recipe, const std::vector<uint8_t>& file)
    {
        const std::string id = recipe.system->identify(file);
        return "This is not the version this builder works with.\nIt needs disc ID " + recipe.id + " (" + recipe.edition + "). " +
               (id.empty() ? "This one has none." : id == recipe.id ? "This one has that ID, but its program was changed." : "This one is " + id + ".");
    }

    // Whether it is the program this kit was made for.
    bool Right(const Recipe& recipe, const Program& p, const std::vector<uint8_t>& file, std::string& error)
    {
        std::string hash;
        if (!recipe.system->fingerprint) hash = FileHash(file.data(), file.size());
        else if (!recipe.system->fingerprint(file, hash, error)) return false;
        if (hash == p.sha256) return true;
        error = Another(recipe, file);
        return false;
    }

    struct Object { std::string name; Bytes data{ nullptr, &std::free }; size_t size = 0; };

    class Builder
    {
    public:
        Builder(const build::Request& request, std::string& error) : r(request), error(error) {}
        ~Builder() { for (Ps5Stub& stub : stubs) stub_free(&stub); }

        bool Run()
        {
            if (!recipe.Load(r.kit, error) || !Arguments(r.kit, "cc1.txt", compileLine, error) ||
                !Arguments(r.kit, "link.txt", linkLine, error) || !LoadStubs()) return false;
            std::vector<const Program*> wanted;
            for (const Program& p : recipe.programs) if (r.only.empty() || r.only == p.name) wanted.push_back(&p);
            if (wanted.empty()) { error = "the recipe has no program " + r.only; return false; }

            programs = int(wanted.size());
            std::vector<std::string> made;
            const bool good = std::all_of(wanted.begin(), wanted.end(), [&](const Program* p) { return One(*p, made) && ++current; });
            if (!good || !Install(made))
            {
                for (const std::string& path : made) std::remove((path + ".part").c_str());
                return false;
            }
            Log(Format("done in %.0f s", Seconds()));
            return true;
        }

    private:
        const build::Request& r;
        std::string& error;
        Recipe recipe;
        std::vector<std::string> compileLine, linkLine;
        std::vector<Ps5Stub> stubs;
        std::set<std::string> exported;
        Clock::time_point began = Clock::now();
        int current = 0, programs = 1;      // which program of how many

        double Seconds() const { return std::chrono::duration<double>(Clock::now() - began).count(); }
        void Log(const std::string& line) const { if (r.log) r.log(line); }
        bool Cancelled() { return r.cancel && *r.cancel; }
        bool Begin(int step, const Program* p = nullptr)
        {
            if (Cancelled()) { error = "cancelled"; return false; }
            Show(step, p, 0, 0);
            return true;
        }
        // `part` is how much of the step is done. Every program counts the same, and in it compiling is most of the time.
        void Show(int step, const Program* p, int done, int total, double part = 0)
        {
            static constexpr double kEnds[] = { 0, 0.01, 0.05, 0.94, 1 };      // where in a program each step starts
            const double whole = p ? (current + kEnds[step] + (kEnds[step + 1] - kEnds[step]) * part) / programs : 1;
            if (r.progress) r.progress(kStep[step] + (p ? " (" + p->name + ")" : std::string()), done, total, whole);
        }

        // stubs.txt: the console's modules as the link sees them, in the order they are looked up.
        bool LoadStubs()
        {
            std::vector<std::string> paths;
            if (!Arguments(r.kit, "stubs.txt", paths, error)) return false;
            for (const std::string& path : paths)
            {
                std::string file;
                char why[256] = "";
                Ps5Stub stub{};
                if (!ReadFile(path, file)) { error = "cannot read " + path; return false; }
                if (!stub_read(reinterpret_cast<const uint8_t*>(file.data()), file.size(), &stub, why, sizeof why))
                {
                    error = path + ": " + why;
                    return false;
                }
                stubs.push_back(stub);
                // A title loads neither of these: what only they have is null when it runs.
                const std::string name = BaseName(path);
                if (name != "libkernel_sys.so" && name != "libScePosixForWebKit.so")
                    DynamicNames(reinterpret_cast<const uint8_t*>(file.data()), file.size(), true, exported);
            }
            return true;
        }

        bool One(const Program& p, std::vector<std::string>& made)
        {
            std::vector<uint8_t> file;
            if (!Begin(0, &p) || !recipe.system->read(r.image, p, file, error)) return false;
            if (!Right(recipe, p, file, error)) return false;

            if (!Begin(1, &p)) return false;
            Translation code;
            if (!recipe.system->translate(r.kit, p, file, code, error)) return false;
            const std::string hash = TreeHash(code.tree);
            if (!r.keep.empty()) Keep(p, code);
            if (!p.code.empty() && hash != p.code)
            {
                error = "the translated code is not the code this port was tested with: " + hash;
                return false;
            }
            Log(Format("%s: %zu files translated, %s, %.0f s", p.name.c_str(), code.tree.size(), code.summary.c_str(), Seconds()));

            std::vector<Object> objects;
            if (!Begin(2, &p) || !Compile(p, code.tree, objects)) return false;
            Log(Format("%s: %zu files compiled, %.0f s", p.name.c_str(), objects.size(), Seconds()));

            if (!Begin(3, &p)) return false;
            const std::string program = r.title + "/" + p.output;
            Bytes self{ nullptr, &std::free };
            size_t size = 0;
            if (!Link(p, objects, self, size)) return false;
            made.push_back(program);
            if (!WritePart(program, self.get(), size, error)) return false;
            if (!p.place.empty())
            {
                const std::string place = r.title + "/" + p.place;
                for (size_t at = r.title.size() + 1; (at = place.find('/', at)) != place.npos; at++) mkdir(place.substr(0, at).c_str(), 0777);
                made.push_back(place);
                if (!WritePart(place, file.data(), file.size(), error)) return false;
            }
            Log(Format("%s: linked and signed, %zu bytes, %.0f s", p.name.c_str(), size, Seconds()));
            return true;
        }

        struct Work
        {
            Builder* self;
            const Program* program;
            Tree* tree;
            std::vector<CompileFile> headers;
            std::vector<std::string> names;     // the longest first
            std::vector<Object>* objects;
            pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
            size_t next = 0;
            int done = 0;
            std::vector<size_t> sizes;          // of the text of each, and what is compiled of all of it
            size_t compiled = 0, all = 1;
            std::string failed;
        };

        static void* Compiler(void* argument)
        {
            Work& w = *static_cast<Work*>(argument);
            for (;;)
            {
                pthread_mutex_lock(&w.lock);
                if (w.self->Cancelled() && w.failed.empty()) w.failed = "cancelled";
                const size_t i = w.failed.empty() && w.next < w.names.size() ? w.next++ : w.names.size();
                pthread_mutex_unlock(&w.lock);
                if (i == w.names.size()) return nullptr;

                const std::string& name = w.names[i];
                const std::string path = kGenerated + "/" + name;
                std::vector<std::string> line;
                for (const std::string& argument : w.self->compileLine)
                    if (argument == "{defines}") for (const std::string& define : w.program->defines) line.insert(line.end(), { "-D", define });
                    else line.push_back(Replace(Replace(Replace(argument, "{src}", path), "{name}", name), "{obj}", path + ".o"));
                const std::string text = std::move(w.tree->at(name));   // each is this thread's alone, and done with here
                size_t size = 0;
                char* said = nullptr;
                void* object = cc1_compile_with(Pointers(line).data(), int(line.size()), path.c_str(), text.data(), text.size(),
                                                w.headers.data(), int(w.headers.size()), &size, &said);
                pthread_mutex_lock(&w.lock);
                Object& out = (*w.objects)[i];
                out.name = name + ".o";
                out.data.reset(static_cast<uint8_t*>(object));
                out.size = size;
                if (!object && w.failed.empty()) w.failed = name + " did not compile: " + std::string(said ? said : "").substr(0, 1500);
                w.compiled += w.sizes[i];
                w.self->Show(2, w.program, ++w.done, int(w.names.size()), double(w.compiled) / double(w.all));
                pthread_mutex_unlock(&w.lock);
                std::free(said);
            }
        }

        bool Compile(const Program& p, Tree& tree, std::vector<Object>& objects)
        {
            Work w;
            w.self = this, w.program = &p, w.tree = &tree, w.objects = &objects;
            std::vector<std::string> paths;
            paths.reserve(tree.size());
            for (const auto& [name, text] : tree)
            {
                if (name.ends_with(".cpp") || name.ends_with(".c")) { w.names.push_back(name); continue; }
                paths.push_back(kGenerated + "/" + name);
                w.headers.push_back({ paths.back().c_str(), text.data(), text.size() });
            }
            std::stable_sort(w.names.begin(), w.names.end(), [&](const std::string& a, const std::string& b) { return tree.at(a).size() > tree.at(b).size(); });
            objects.resize(w.names.size());
            for (const std::string& name : w.names) { w.sizes.push_back(tree.at(name).size()); w.all += w.sizes.back(); }
            Show(2, &p, 0, int(w.names.size()));
            char* said = nullptr;
            const bool set = cc1_options(Pointers(compileLine).data(), int(compileLine.size()), &said);
            const std::string why = said ? said : "";
            std::free(said);
            if (!set) { error = "the compiler's options were not taken: " + why; return false; }
            const long processors = sysconf(_SC_NPROCESSORS_ONLN);
            const int jobs = std::clamp(r.jobs > 0 ? r.jobs : int(processors), 1, 16);

            pthread_attr_t attributes;
            pthread_attr_init(&attributes);
            pthread_attr_setstacksize(&attributes, kStack);
            std::vector<pthread_t> threads;
            for (int i = 0; i < jobs; i++)
            {
                pthread_t thread;
                if (pthread_create(&thread, &attributes, &Compiler, &w) == 0) threads.push_back(thread);
            }
            pthread_attr_destroy(&attributes);
            if (threads.empty()) { error = "no thread to compile on"; return false; }
            for (const pthread_t thread : threads) pthread_join(thread, nullptr);
            if (!w.failed.empty()) { error = w.failed; return false; }
            return true;
        }

        bool Link(const Program& p, std::vector<Object>& objects, Bytes& self, size_t& size)
        {
            // The order of the PC's link, which is that of the names.
            std::sort(objects.begin(), objects.end(), [](const Object& a, const Object& b) { return a.name < b.name; });
            const std::string output = "/mem/" + p.output + ".elf";
            std::vector<std::string> line;
            for (const std::string& argument : linkLine)
                if (argument == "{objects}")
                    for (const Object& object : objects)
                    {
                        const std::string path = kGenerated + "/" + object.name;
                        lld_mem_input(path.c_str(), object.data.get(), object.size);
                        line.push_back(path);
                    }
                else line.push_back(Replace(Replace(argument, "{library}", r.kit + "/" + p.library), "{out}", output));
            lld_mem_output(output.c_str());
            char* said = nullptr;
            const int code = lld_link(Pointers(line).data(), int(line.size()), &said);
            const std::string messages = said ? said : "";
            std::free(said);
            size_t linkedSize = 0;
            Bytes linked(static_cast<uint8_t*>(lld_take_output(output.c_str(), &linkedSize)), &std::free);
            lld_mem_clear();
            objects.clear();
            if (code != 0 || !linked) { error = "the link failed: " + messages.substr(0, 1500); return false; }
            if (!r.keep.empty()) WriteWhole(r.keep + "/" + p.name + ".elf", linked.get(), linkedSize);

            // An import that no module a title loads exports is null when it runs.
            std::set<std::string> wanted, own;
            DynamicNames(linked.get(), linkedSize, false, wanted);
            DynamicNames(linked.get(), linkedSize, true, own);
            std::string missing;
            for (const std::string& name : wanted) if (!exported.count(name) && !own.count(name)) missing += " " + name;
            if (wanted.empty() || !missing.empty())
            {
                error = "the program imports what nothing exports:" + (missing.empty() ? " nothing was read" : missing.substr(0, 800));
                return false;
            }

            char why[512] = "";
            const ModuleOptions options{ "eboot.elf", 0x02000009, 0x08050001, nullptr, 0 };
            size_t moduleSize = 0;
            Bytes module(module_write(linked.get(), linkedSize, stubs.data(), stubs.size(), &options, &moduleSize, why, sizeof why), &std::free);
            if (!module) { error = std::string("the console's module could not be made: ") + why; return false; }
            linked.reset();
            const SelfOptions selfOptions{ SELF_DEFAULT_AUTHORITY, 0, 0 };
            self.reset(self_write(module.get(), moduleSize, &selfOptions, &size, why, sizeof why));
            if (!self) { error = std::string("the program could not be signed: ") + why; return false; }
            return true;
        }

        // The image stays where it is and the title's settings say where, on a
        // line of their own among whatever the player has there.
        bool Install(std::vector<std::string>& made)
        {
            if (!Begin(4)) return false;
            std::string settingsPath;
            if (!recipe.settings.empty() && !recipe.imageSetting.empty())
            {
                settingsPath = r.title + "/" + recipe.settings;
                std::string before, after;
                if (access(settingsPath.c_str(), F_OK) == 0 && !ReadFile(settingsPath, before)) { error = "cannot read " + settingsPath; return false; }
                std::istringstream lines(before);
                for (std::string line; std::getline(lines, line);)
                    if (!line.starts_with(recipe.imageSetting + "=")) after += line + "\n";
                after += recipe.imageSetting + "=" + r.image + "\n";
                made.push_back(settingsPath);
                if (!WritePart(settingsPath, after.data(), after.size(), error)) return false;
            }
            if (!KeepBuilder()) return false;
            // eboot.bin last: until then the folder still starts what it started before.
            std::stable_partition(made.begin(), made.end(), [](const std::string& path) { return BaseName(path) != "eboot.bin"; });
            for (const std::string& path : made) if (!Place(path, error)) return false;
            return true;
        }

        // The builder is the folder's eboot.bin until the game takes that name. It is kept in the kit's folder: moved back
        // over eboot.bin it builds again. In a copy for testing it stays beside the game as builder.bin, which is what makes
        // the game's debug menu offer "Build again"; a release has no such line. builder.id in the kit says which eboot.bin is a builder: the next time it is the game, and stays out of this.
        bool KeepBuilder()
        {
            const std::string program = r.title + "/eboot.bin";
            std::string id, file;
            if (!ReadFile(r.kit + "/builder.id", id) || !ReadFile(program, file)) return true;
            if (FileHash(file.data(), file.size()) != id.substr(0, 64)) return true;
            if (std::rename(program.c_str(), (recipe.test ? r.title + "/builder.bin" : r.kit + "/builder.bin").c_str()) == 0) return true;
            error = "cannot move the builder out of the game's place";
            return false;
        }

        static void WriteWhole(const std::string& path, const void* data, size_t size)
        {
            if (std::FILE* file = std::fopen(path.c_str(), "wb")) { std::fwrite(data, 1, size, file); std::fclose(file); }
        }
        void Keep(const Program& p, const Translation& code) const
        {
            const std::string folder = r.keep + "/" + p.name;
            mkdir(r.keep.c_str(), 0777);
            mkdir(folder.c_str(), 0777);
            for (const auto& [name, text] : code.tree) WriteWhole(folder + "/" + name, text.data(), text.size());
            for (const auto& [name, text] : code.notes) WriteWhole(folder + "/" + name, text.data(), text.size());
        }
    };
}

// On a thread of its own, since a caller's may have a small stack.
bool build::Run(const Request& request, std::string& error)
{
    struct Whole { const Request& request; std::string& error; bool good; } whole{ request, error, false };
    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes, kStack);
    pthread_t thread;
    const int made = pthread_create(&thread, &attributes, [](void* argument) -> void* {
        Whole& w = *static_cast<Whole*>(argument);
        w.good = Builder(w.request, w.error).Run();
        return nullptr;
    }, &whole);
    pthread_attr_destroy(&attributes);
    if (made != 0) { error = "no thread to build on"; return false; }
    pthread_join(thread, nullptr);
    return whole.good;
}

bool build::Check(const std::string& kit, const std::string& image, std::string& error)
{
    Recipe recipe;
    if (!recipe.Load(kit, error)) return false;
    for (const Program& p : recipe.programs)
    {
        std::vector<uint8_t> file;
        if (!recipe.system->read(image, p, file, error)) return false;
        if (!Right(recipe, p, file, error)) return false;
    }
    return !recipe.system->whole || !recipe.files || recipe.system->whole(image, recipe.files, recipe.bytes, error);
}
