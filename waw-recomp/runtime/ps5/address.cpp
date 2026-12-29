// The console's addresses (address.h).
#ifdef MW2_PS5
#include "address.h"
#include "ps5.h"
#include "../log.h"
#include "../online/udp.h"

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <system_error>
#include <thread>

namespace
{
    constexpr struct { const char* host; uint16_t port; } kServers[] = {
        { "stun.cloudflare.com", 3478 }, { "stun.l.google.com", 19302 },
    };
    constexpr uint8_t kCookie[4] = { 0x21, 0x12, 0xA4, 0x42 };

    std::mutex g_lock;
    ps5::address::Seen g_seen;

    std::string Text(uint32_t address)
    {
        char text[INET_ADDRSTRLEN] = "";
        in_addr one{};
        one.s_addr = address;
        return address && inet_ntop(AF_INET, &one, text, sizeof text) ? text : "";
    }

    // What one server says, asked three times: 0 when it says nothing.
    uint32_t Ask(const char* host, uint16_t port, std::string& home)
    {
        sockaddr_in server{};
        server.sin_family = AF_INET;
        server.sin_port = htons(port);
        uint32_t address = 0;
        if (!ps5::Lookup(host, address)) return 0;
        server.sin_addr.s_addr = address;
        const udp::Socket socket = ::socket(AF_INET, SOCK_DGRAM, 0);
        if (socket == udp::kNoSocket) return 0;
        uint32_t found = 0;
        if (::connect(socket, reinterpret_cast<const sockaddr*>(&server), sizeof server) == 0)
        {
            // The way out of the house starts at the console's own address.
            sockaddr_in own{};
            socklen_t length = sizeof own;
            if (getsockname(socket, reinterpret_cast<sockaddr*>(&own), &length) == 0) home = Text(own.sin_addr.s_addr);
            uint8_t question[20] = { 0, 1, 0, 0 };
            std::memcpy(question + 4, kCookie, sizeof kCookie);
            arc4random_buf(question + 8, 12);
            for (int ask = 0; ask < 3 && !found; ask++)
            {
                if (::send(socket, question, sizeof question, 0) < 0) break;
                const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(1);
                while (!found && std::chrono::steady_clock::now() < end)
                {
                    uint8_t answer[1024];
                    sockaddr_in from{};
                    const long size = udp::ReceiveDatagram(socket, answer, sizeof answer, from);
                    if (size > 0) found = ps5::address::InAnswer(answer, size_t(size), question + 8);
                    else std::this_thread::sleep_for(std::chrono::milliseconds(20));
                }
            }
        }
        udp::CloseSocket(socket);
        return found;
    }
}

uint32_t ps5::address::InAnswer(const uint8_t* bytes, size_t size, const uint8_t* id)
{
    const auto word = [&](size_t at) { return size_t(bytes[at]) << 8 | bytes[at + 1]; };
    if (size < 20 || word(0) != 0x0101 || std::memcmp(bytes + 4, kCookie, 4) || std::memcmp(bytes + 8, id, 12)) return 0;
    const size_t end = 20 + word(2);
    if (end > size) return 0;
    uint32_t plain = 0;
    for (size_t at = 20; at + 4 <= end;)
    {
        const size_t kind = word(at), length = word(at + 2);
        at += 4;
        if (at + length > end) return 0;
        // MAPPED-ADDRESS and XOR-MAPPED-ADDRESS, IPv4. The second is the one
        // no router has rewritten.
        if ((kind == 0x0001 || kind == 0x0020) && length == 8 && bytes[at + 1] == 1)
        {
            uint8_t address[4];
            std::memcpy(address, bytes + at + 4, 4);
            if (kind == 0x0020) for (int i = 0; i < 4; i++) address[i] ^= kCookie[i];
            uint32_t value;
            std::memcpy(&value, address, 4);
            if (kind == 0x0020) return value;
            plain = value;
        }
        at += (length + 3) & ~size_t(3);
    }
    return plain;
}

void ps5::address::Look()
{
    {
        std::lock_guard lock(g_lock);
        if (g_seen.looking) return;
        g_seen = {};
        g_seen.looking = true;
    }
    const auto look = [] {
        std::string home;
        uint32_t found = 0;
        for (const auto& server : kServers)
            if ((found = Ask(server.host, server.port, home))) break;
        // Nobody's address goes into the log.
        LOGI("ps5: the console's address on the internet is %s, at home %s", found ? "known" : "not known", home.empty() ? "not known" : "known");
        std::lock_guard lock(g_lock);
        g_seen = { false, Text(found), home };
    };
    try { std::thread(look).detach(); }
    catch (const std::system_error&)
    {
        std::lock_guard lock(g_lock);
        g_seen = {};
    }
}

ps5::address::Seen ps5::address::Now()
{
    std::lock_guard lock(g_lock);
    return g_seen;
}
#endif  // MW2_PS5
