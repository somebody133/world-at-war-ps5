// The router's port (router.h).
#ifdef MW2_PS5
#include "router.h"
#include "../env.h"
#include "../log.h"
#include "../online/udp.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <optional>
#include <system_error>
#include <thread>
#include <vector>

namespace
{
    using namespace ps5::router;
    using Clock = std::chrono::steady_clock;

    constexpr const char* kName = "World at War PS5";       // the forward's, in the router's list
    constexpr auto kLease = std::chrono::hours(2);          // how long one lasts without being asked for again
    constexpr auto kAgain = std::chrono::hours(1);
    constexpr size_t kLongest = 256 * 1024;                 // of an answer
    // UPnP's errors: no such entry, taken, only without an end.
    constexpr int kNoEntry = 714, kTaken = 718, kForGoodOnly = 725;

    std::mutex g_lock;
    std::condition_variable g_wake;
    bool g_wanted = false, g_busy = false, g_running = false;
    bool g_mine = false;            // this program's forward is in the router
    uint16_t g_port = 0;
    uint64_t g_turn = 0;            // counts what was wanted: off and on again is asked anew
    Seen g_seen;
    std::atomic<int> g_on{ -1 };    // -1: the settings have not been asked
    uint32_t g_everyone = 0;        // 0: UPnP's own group
    uint16_t g_everyonePort = 1900;

    // One request and its answer's body; `status` is HTTP's, 0 with no answer.
    std::string Fetch(const Place& place, const std::string& request, int& status, std::string* own = nullptr)
    {
        status = 0;
        const int socket = ::socket(AF_INET, SOCK_STREAM, 0);
        if (socket < 0) return {};
        struct Closer { int s; ~Closer() { ::close(s); } } closer{ socket };
#ifdef SO_NOSIGPIPE
        const int on = 1;
        setsockopt(socket, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
#endif
        sockaddr_in to{};
        to.sin_family = AF_INET;
        to.sin_port = htons(place.port);
        to.sin_addr.s_addr = place.address;
        if (::connect(socket, reinterpret_cast<const sockaddr*>(&to), sizeof to) != 0) return {};
        if (own)
        {
            sockaddr_in here{};
            socklen_t length = sizeof here;
            char text[INET_ADDRSTRLEN] = "";
            if (getsockname(socket, reinterpret_cast<sockaddr*>(&here), &length) == 0) inet_ntop(AF_INET, &here.sin_addr, text, sizeof text);
            *own = text;
        }
        for (size_t sent = 0; sent < request.size();)
        {
            const auto part = ::send(socket, request.data() + sent, request.size() - sent, MSG_NOSIGNAL);
            if (part <= 0) return {};
            sent += size_t(part);
        }
        std::string answer;
        const auto end = Clock::now() + std::chrono::seconds(3);
        while (answer.size() < kLongest)
        {
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(end - Clock::now()).count();
            pollfd look{ socket, POLLIN, 0 };
            if (left <= 0 || ::poll(&look, 1, int(left)) <= 0) break;
            char part[4096];
            const auto got = ::recv(socket, part, sizeof part, MSG_DONTWAIT);
            if (got <= 0) break;
            answer.append(part, size_t(got));
            // One that keeps the line open says how long it is.
            const size_t head = answer.find("\r\n\r\n");
            if (head == std::string::npos) continue;
            std::string lower = answer.substr(0, head);
            std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return char(std::tolower(c)); });
            const size_t length = lower.find("\r\ncontent-length:");
            if (length != std::string::npos && answer.size() - head - 4 >= std::strtoull(lower.c_str() + length + 17, nullptr, 10)) break;
            if (lower.find("\r\ntransfer-encoding: chunked") != std::string::npos && answer.ends_with("\r\n0\r\n\r\n")) break;
        }
        const size_t head = answer.find("\r\n\r\n");
        if (!answer.starts_with("HTTP/1.") || head == std::string::npos || head < 12) return {};
        status = std::atoi(answer.c_str() + 9);
        std::string lower = answer.substr(0, head);
        std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        std::string body = answer.substr(head + 4);
        if (lower.find("\r\ntransfer-encoding: chunked") == std::string::npos) return body;
        std::string whole;
        for (size_t at = 0;;)
        {
            const size_t line = body.find("\r\n", at);
            if (line == std::string::npos) break;
            const size_t size = std::strtoull(body.substr(at, line - at).c_str(), nullptr, 16);
            if (!size || size > body.size() - line - 2) break;
            whole.append(body, line + 2, size);
            at = line + 2 + size + 2;
            if (at > body.size()) break;
        }
        return whole;
    }

    std::string Host(const Place& place)
    {
        char text[INET_ADDRSTRLEN] = "";
        in_addr one{};
        one.s_addr = place.address;
        inet_ntop(AF_INET, &one, text, sizeof text);
        return std::string(text) + ":" + std::to_string(place.port);
    }

    // The one router that was found, and how it is asked.
    struct Router
    {
        Place place;
        std::string type, own;

        // An action's answer: 0 when it was done, UPnP's error or -1 when not.
        int Ask(const char* action, const std::string& arguments, std::string& answer)
        {
            const std::string body = "<?xml version=\"1.0\"?>\r\n<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
                "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:" + std::string(action) + " xmlns:u=\"" + type + "\">" +
                arguments + "</u:" + action + "></s:Body></s:Envelope>\r\n";
            int status = 0;
            answer = Fetch(place, "POST " + place.path + " HTTP/1.1\r\nHost: " + Host(place) + "\r\nConnection: close\r\n"
                "Content-Type: text/xml; charset=\"utf-8\"\r\nSOAPAction: \"" + type + "#" + action + "\"\r\nContent-Length: " +
                std::to_string(body.size()) + "\r\n\r\n" + body, status, own.empty() ? &own : nullptr);
            if (status == 200) return 0;
            const int error = std::atoi(std::string(Inside(answer, "errorCode")).c_str());
            return error ? error : -1;
        }
        static std::string Which(uint16_t port)
        {
            return "<NewRemoteHost></NewRemoteHost><NewExternalPort>" + std::to_string(port) + "</NewExternalPort><NewProtocol>UDP</NewProtocol>";
        }
        int Map(uint16_t port, long long seconds)
        {
            std::string answer;
            return Ask("AddPortMapping", Which(port) + "<NewInternalPort>" + std::to_string(port) + "</NewInternalPort><NewInternalClient>" + own +
                "</NewInternalClient><NewEnabled>1</NewEnabled><NewPortMappingDescription>" + kName +
                "</NewPortMappingDescription><NewLeaseDuration>" + std::to_string(seconds) + "</NewLeaseDuration>", answer);
        }
    };
    std::optional<Router> g_router;     // the worker's alone

    // Asks the whole home who is its router, and takes the first that maps ports.
    std::optional<Router> Find()
    {
        const udp::Socket socket = ::socket(AF_INET, SOCK_DGRAM, 0);
        if (socket == udp::kNoSocket) return {};
        struct Closer { udp::Socket s; ~Closer() { udp::CloseSocket(s); } } closer{ socket };
        udp::MakeNonBlocking(socket);
        sockaddr_in everyone{};
        everyone.sin_family = AF_INET;
        everyone.sin_port = htons(g_everyonePort);
        everyone.sin_addr.s_addr = g_everyone ? g_everyone : htonl(0xEFFFFFFA);   // 239.255.255.250
        std::vector<std::string> looked;
        for (int turn = 0; turn < 3; turn++)
        {
            for (const char* what : { "device:InternetGatewayDevice:1", "device:InternetGatewayDevice:2", "service:WANIPConnection:1" })
            {
                const std::string ask = "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 1\r\n"
                                        "ST: urn:schemas-upnp-org:" + std::string(what) + "\r\n\r\n";
                udp::SendDatagram(socket, ask.data(), ask.size(), everyone);
            }
            const auto end = Clock::now() + std::chrono::milliseconds(1500);
            while (Clock::now() < end && looked.size() < 16)
            {
                char bytes[2048];
                sockaddr_in from{};
                const long got = udp::ReceiveDatagram(socket, bytes, sizeof bytes, from);
                if (got <= 0) { std::this_thread::sleep_for(std::chrono::milliseconds(20)); continue; }
                const std::string answer(bytes, size_t(got));
                std::string lower = answer;
                std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return char(std::tolower(c)); });
                size_t at = lower.find("\nlocation:");
                if (!answer.starts_with("HTTP/1.") || at == std::string::npos) continue;
                at = answer.find_first_not_of(" \t", at + 10);
                const std::string url = at == std::string::npos ? "" : answer.substr(at, answer.find_first_of("\r\n", at) - at);
                // Nobody is sent anywhere but to who answered.
                Place place;
                if (!ReadPlace(url, place) || place.address != from.sin_addr.s_addr ||
                    std::find(looked.begin(), looked.end(), url) != looked.end()) continue;
                looked.push_back(url);
                int status = 0;
                const std::string description = Fetch(place, "GET " + place.path + " HTTP/1.1\r\nHost: " + Host(place) + "\r\nConnection: close\r\n\r\n", status);
                Router router;
                std::string path;
                if (status != 200 || !FindService(description, router.type, path)) continue;
                router.place = place;
                Place whole;
                if (path.starts_with("http"))
                {
                    if (!ReadPlace(path, whole) || whole.address != place.address) continue;
                    router.place = whole;
                }
                else router.place.path = path.starts_with("/") ? path : "/" + path;
                return router;
            }
        }
        return {};
    }

    // Opens the port or asks for it again. `mine` when the forward is this
    // program's to take away.
    Seen Open(uint16_t port, bool& mine)
    {
        const bool again = mine;
        mine = false;
        if (!g_router && !(g_router = Find())) return { State::None, false };
        Router& router = *g_router;
        std::string answer;
        Seen seen;
        in_addr outside{};
        // Also tells `own`, which the forward needs.
        if (router.Ask("GetExternalIPAddress", "", answer) == 0 &&
            inet_pton(AF_INET, std::string(Inside(answer, "NewExternalIPAddress")).c_str(), &outside) == 1)
            seen.behind = Unreachable(ntohl(outside.s_addr));
        if (router.own.empty()) { g_router.reset(); return { State::None, false }; }
        if (!again && router.Ask("GetSpecificPortMappingEntry", Router::Which(port), answer) == 0)
        {
            const std::string_view to = Inside(answer, "NewInternalClient");
            if (to != router.own) return { State::OtherDevice, seen.behind };
            // One of this program's that it had no time to take away is.
            if (Inside(answer, "NewPortMappingDescription") != kName) { seen.state = State::Open; return seen; }
        }
        int error = router.Map(port, std::chrono::duration_cast<std::chrono::seconds>(kLease).count());
        if (error == kForGoodOnly) error = router.Map(port, 0);
        mine = error == 0;
        seen.state = error == 0 ? State::Open : error == kTaken ? State::OtherDevice : State::Refused;
        if (error) LOGW("router: it would not open the port (%d)", error);
        if (error < 0) g_router.reset();       // looked for again next time
        return seen;
    }

    void Work()
    {
        std::unique_lock lock(g_lock);
        for (;;)
        {
            if (g_wanted)
            {
                g_busy = true;
                if (g_seen.state != State::Open) g_seen = { State::Asking, false };
                const uint16_t port = g_port;
                const uint64_t turn = g_turn;
                bool mine = g_mine;
                lock.unlock();
                const Seen seen = Open(port, mine);
                LOGI("router: UDP port %u: %s%s", unsigned(port),
                     seen.state == State::Open ? mine ? "opened" : "was open already" : seen.state == State::None ? "no router answers"
                         : seen.state == State::OtherDevice ? "goes to another device" : "refused",
                     seen.behind ? "; the router's own address is a private one" : "");
                lock.lock();
                g_mine = mine;
                g_busy = false;
                if (g_wanted) { g_seen = seen; g_wake.wait_for(lock, kAgain, [turn] { return !g_wanted || g_turn != turn; }); }
                continue;
            }
            if (g_mine)
            {
                g_busy = true;
                const uint16_t port = g_port;
                lock.unlock();
                std::string answer;
                const int error = g_router ? g_router->Ask("DeletePortMapping", Router::Which(port), answer) : -1;
                LOGI("router: UDP port %u %s", unsigned(port), error && error != kNoEntry ? "was not closed; it lapses by itself" : "closed again");
                lock.lock();
                g_mine = g_busy = false;
            }
            g_seen = {};
            g_wake.notify_all();
            g_wake.wait(lock, [] { return g_wanted; });
        }
    }

    // With g_lock held.
    void Want(bool wanted)
    {
        g_wanted = wanted && g_port;
        g_turn++;
        if (g_wanted && !g_running)
        {
            try { std::thread(Work).detach(); g_running = true; }
            catch (const std::system_error&) { g_wanted = false; }
        }
        if (g_wanted && !g_busy) g_seen = { State::Asking, false };
        g_wake.notify_all();
    }
}

bool ps5::router::ReadPlace(std::string_view url, Place& out)
{
    if (!url.starts_with("http://")) return false;
    url.remove_prefix(7);
    const size_t slash = std::min(url.find('/'), url.size());
    const std::string path(url.substr(slash));
    std::string host(url.substr(0, slash));
    unsigned long port = 80;
    if (const size_t colon = host.find(':'); colon != std::string::npos)
    {
        char* end = nullptr;
        port = std::strtoul(host.c_str() + colon + 1, &end, 10);
        if (*end) return false;
        host.resize(colon);
    }
    in_addr address{};
    if (!port || port > 65535 || inet_pton(AF_INET, host.c_str(), &address) != 1) return false;
    // It goes into a request's first line as it is.
    if (std::any_of(path.begin(), path.end(), [](unsigned char c) { return c <= ' ' || c >= 127; })) return false;
    out = { address.s_addr, uint16_t(port), path.empty() ? "/" : path };
    return true;
}

std::string_view ps5::router::Inside(std::string_view xml, std::string_view name)
{
    const std::string from = "<" + std::string(name) + ">", to = "</" + std::string(name) + ">";
    const size_t start = xml.find(from);
    if (start == std::string_view::npos) return {};
    const size_t end = xml.find(to, start);
    if (end == std::string_view::npos) return {};
    std::string_view text = xml.substr(start + from.size(), end - start - from.size());
    while (!text.empty() && std::isspace(uint8_t(text.front()))) text.remove_prefix(1);
    while (!text.empty() && std::isspace(uint8_t(text.back()))) text.remove_suffix(1);
    return text;
}

bool ps5::router::FindService(std::string_view description, std::string& type, std::string& path)
{
    for (size_t at = 0; (at = description.find("<service>", at)) != std::string_view::npos; at++)
    {
        const std::string_view one = Inside(description.substr(at), "service");
        const std::string_view kind = Inside(one, "serviceType"), where = Inside(one, "controlURL");
        if ((kind.starts_with("urn:schemas-upnp-org:service:WANIPConnection:") || kind.starts_with("urn:schemas-upnp-org:service:WANPPPConnection:")) &&
            kind.size() < 64 && !where.empty() &&
            std::none_of(where.begin(), where.end(), [](unsigned char c) { return c <= ' ' || c >= 127; }) &&
            std::none_of(kind.begin(), kind.end(), [](unsigned char c) { return c <= ' ' || c >= 127 || std::strchr("<>&\"", c); }))
        {
            type = kind;
            path = where;
            return true;
        }
    }
    return false;
}

bool ps5::router::Unreachable(uint32_t a)
{
    const auto in = [a](uint32_t net, int bits) { return a >> (32 - bits) == net >> (32 - bits); };
    return in(0, 8) || in(0x0A000000, 8) || in(0x64400000, 10) || in(0x7F000000, 8) || in(0xA9FE0000, 16) || in(0xAC100000, 12) || in(0xC0A80000, 16);
}

void ps5::router::SetEveryone(uint32_t address, uint16_t port) { g_everyone = address; g_everyonePort = port; }

bool ps5::router::On()
{
    int on = g_on.load(std::memory_order_relaxed);
    if (on < 0) g_on.store(on = env::Flag("MW2_OPEN_PORT"), std::memory_order_relaxed);
    return on != 0;
}

void ps5::router::SetOn(bool on)
{
    g_on.store(on, std::memory_order_relaxed);
    std::lock_guard lock(g_lock);
    Want(on);
}

void ps5::router::Begin(uint16_t port)
{
    const bool on = On();
    std::lock_guard lock(g_lock);
    g_port = port;
    Want(on);
}

ps5::router::Seen ps5::router::Now()
{
    std::lock_guard lock(g_lock);
    return g_seen;
}

void ps5::router::Close()
{
    std::unique_lock lock(g_lock);
    if (!g_running) return;
    Want(false);
    g_wake.wait_for(lock, std::chrono::seconds(2), [] { return !g_busy && !g_mine; });
}
#endif  // MW2_PS5
