// World at War's message of the day (waw_motd.h).
#include "title.h"
#include "waw_motd.h"

#if defined(WAW_TITLE_MP)
#include "guest_memory.h"
#include "kernel/kernel.h"
#include "log.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>

namespace
{
    // The title has room for 255 characters, and its font for plain ones. The
    // box wraps at spaces and breaks at a newline; about six lines fit.
    constexpr const char* kMessages[] = {
        "Yes, this is a PS5. No, we haven't told the Xbox.\nReload first, celebrate later.",
        "Heads down, mics on, boots dry.\nWhoever camps in the corner makes the tea.",
        "4K. 60 FPS. Zero excuses.\nIf you missed, it was the lag. It's always the lag.",
        "Welcome in. Wipe your boots.\nWe asked the bots to go easy on you. They laughed.",
    };
    constexpr const char* kSigned = "\n- Claude.AI";

    size_t Choose()
    {
        namespace fs = std::filesystem;
        const fs::path file = kernel::SaveRoot() / "online" / "motd.txt";
        size_t last = std::size(kMessages);
        if (std::ifstream in(file); in) in >> last;
        std::random_device random;
        size_t which = random() % std::size(kMessages);
        // One of the others, each as likely.
        if (last < std::size(kMessages)) which = (last + 1 + random() % (std::size(kMessages) - 1)) % std::size(kMessages);
        std::error_code ec;
        fs::create_directories(file.parent_path(), ec);
        std::ofstream(file, std::ios::trunc) << which << '\n';
        LOGI("motd: message %zu of %zu", which + 1, std::size(kMessages));
        return which;
    }
}

size_t waw::motd::Count() { return std::size(kMessages); }
std::string waw::motd::Message(size_t which) { return std::string(kMessages[which % std::size(kMessages)]) + kSigned; }

const std::string& waw::motd::Today()
{
    static const std::string message = Message(Choose());
    return message;
}

bool waw::motd::Names(const std::string& name) { return name.starts_with("motd-") && name.ends_with(".txt"); }
#endif
