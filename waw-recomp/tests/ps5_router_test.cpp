// Asking the router for the port (runtime/ps5/router.h), against one that
// stands on the loopback: what it is asked, and what each answer comes to.
#include "runtime/online/udp.h"
#include "runtime/ps5/router.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <random>
#include <string>
#include <thread>

using namespace ps5::router;

namespace
{
    // What the router is this time.
    struct Kind
    {
        const char* outside = "203.0.113.9";
        std::string to, name;          // a forward it has already
        int error = 0;                 // for a lease, UPnP's
        bool chunked = false, keepsOpen = false;
    } g_kind;
    std::mutex g_lock;
    std::string g_mapped, g_lease;     // the port's client, and for how long
    std::atomic<int> g_deleted{ 0 };
    uint16_t g_web = 0;

    std::string Reply(int status, const std::string& body)
    {
        std::string head = "HTTP/1.1 " + std::to_string(status) + " X\r\nContent-Type: text/xml\r\n";
        if (!g_kind.chunked) return head + "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
        char size[16];
        std::string out = head + "Transfer-Encoding: chunked\r\n\r\n";
        for (size_t at = 0; at < body.size(); at += 7)
        {
            const std::string part = body.substr(at, 7);
            std::snprintf(size, sizeof size, "%zx\r\n", part.size());
            out += size + part + "\r\n";
        }
        return out + "0\r\n\r\n";
    }

    std::string Fault(int error) { return Reply(500, "<s:Envelope><errorCode>" + std::to_string(error) + "</errorCode></s:Envelope>"); }

    std::string Answer(const std::string& ask)
    {
        std::lock_guard lock(g_lock);
        if (ask.starts_with("GET /root.xml "))
            return Reply(200, "<root><serviceList><service><serviceType>urn:schemas-upnp-org:service:Layer3Forwarding:1</serviceType>"
                "<controlURL>/no</controlURL></service><service>\n<serviceType>urn:schemas-upnp-org:service:WANIPConnection:1</serviceType>"
                "<controlURL> ctl/IPConn </controlURL></service></serviceList></root>");
        if (!ask.starts_with("POST /ctl/IPConn ")) return Reply(404, "");
        const auto has = [&](const char* action) { return ask.find("\"urn:schemas-upnp-org:service:WANIPConnection:1#" + std::string(action) + "\"") != std::string::npos; };
        if (has("GetExternalIPAddress")) return Reply(200, "<a><NewExternalIPAddress>" + std::string(g_kind.outside) + "</NewExternalIPAddress></a>");
        assert(Inside(ask, "NewExternalPort") == "3074" && Inside(ask, "NewProtocol") == "UDP");
        if (has("GetSpecificPortMappingEntry"))
            return g_kind.to.empty() ? Fault(714) : Reply(200, "<a><NewInternalClient>" + g_kind.to + "</NewInternalClient><NewPortMappingDescription>" +
                                                                  g_kind.name + "</NewPortMappingDescription></a>");
        if (has("AddPortMapping"))
        {
            const std::string lease(Inside(ask, "NewLeaseDuration"));
            if (g_kind.error && (lease != "0" || g_kind.error != 725)) return Fault(g_kind.error);
            assert(Inside(ask, "NewInternalPort") == "3074");
            g_mapped = Inside(ask, "NewInternalClient");
            g_lease = lease;
            return Reply(200, "<a/>");
        }
        assert(has("DeletePortMapping"));
        g_mapped.clear();
        g_deleted++;
        return Reply(200, "<a/>");
    }

    void Web(int listener)
    {
        for (;;)
        {
            const int one = ::accept(listener, nullptr, nullptr);
            if (one < 0) return;
            std::string ask;
            char part[4096];
            while (true)
            {
                const long got = ::recv(one, part, sizeof part, 0);
                if (got <= 0) break;
                ask.append(part, size_t(got));
                const size_t head = ask.find("\r\n\r\n"), length = ask.find("Content-Length: ");
                if (head != std::string::npos && (length == std::string::npos || ask.size() - head - 4 >= std::strtoul(ask.c_str() + length + 16, nullptr, 10))) break;
            }
            const std::string answer = Answer(ask);
            // In two parts, as a slow one would.
            ::send(one, answer.data(), answer.size() / 2, MSG_NOSIGNAL);
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            ::send(one, answer.data() + answer.size() / 2, answer.size() - answer.size() / 2, MSG_NOSIGNAL);
            if (g_kind.keepsOpen) std::this_thread::sleep_for(std::chrono::milliseconds(300));
            ::close(one);
        }
    }

    void Everyone(udp::Socket socket)
    {
        for (;;)
        {
            char bytes[2048];
            sockaddr_in from{};
            const long got = udp::ReceiveDatagram(socket, bytes, sizeof bytes, from);
            if (got <= 0) { std::this_thread::sleep_for(std::chrono::milliseconds(2)); continue; }
            assert(std::string(bytes, size_t(got)).starts_with("M-SEARCH * HTTP/1.1\r\n"));
            // Somebody who would send this console elsewhere, nonsense, and the router.
            for (const std::string& answer : { std::string("HTTP/1.1 200 OK\r\nLOCATION: http://192.0.2.7:80/root.xml\r\n\r\n"), std::string("HTTP/1.1 200 OK\r\nLocation:"),
                                               "HTTP/1.1 200 OK\r\nST: x\r\nLocation: http://127.0.0.1:" + std::to_string(g_web) + "/root.xml\r\n\r\n" })
                udp::SendDatagram(socket, answer.data(), answer.size(), from);
        }
    }

    Seen Until()
    {
        for (int i = 0; i < 1000; i++)
        {
            if (const Seen seen = Now(); seen.state != State::Asking) return seen;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return {};
    }
}

int main()
{
    // The parts.
    Place place;
    assert(ReadPlace("http://192.168.1.1:5000/a/b.xml", place) && place.port == 5000 && place.path == "/a/b.xml" && place.address == htonl(0xC0A80101));
    assert(ReadPlace("http://10.0.0.1", place) && place.port == 80 && place.path == "/");
    for (const char* bad : { "", "https://10.0.0.1/", "http://router.home/", "http://10.0.0.1:0/", "http://10.0.0.1:99999/", "http://10.0.0.1:8x/", "http://10.0.0.1/a b", "http://" })
        assert(!ReadPlace(bad, place));
    for (const uint32_t inside : { 0x0A000001u, 0xC0A80101u, 0xAC1F0001u, 0x64400001u, 0x647FFFFFu, 0u }) assert(Unreachable(inside));
    for (const uint32_t outside : { 0x08080808u, 0xAC200001u, 0x64800001u, 0xC0A70001u }) assert(!Unreachable(outside));
    std::string type, path;
    std::mt19937 random(5);
    const std::string whole = "<service><serviceType>urn:schemas-upnp-org:service:WANPPPConnection:1</serviceType><controlURL>/c</controlURL></service>";
    assert(FindService(whole, type, path) && path == "/c");
    for (size_t size = 0; size < whole.size(); size++) assert(!FindService(whole.substr(0, size), type, path));
    for (int i = 0; i < 20000; i++)
    {
        std::string spoilt = whole;
        for (int n = 0; n < 3; n++) spoilt[random() % spoilt.size()] = char(random());
        FindService(spoilt, type, path);
        ReadPlace(spoilt.substr(random() % spoilt.size()), place);
    }

    const int listener = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in here{};
    here.sin_family = AF_INET;
    here.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    assert(::bind(listener, reinterpret_cast<sockaddr*>(&here), sizeof here) == 0 && ::listen(listener, 8) == 0);
    socklen_t length = sizeof here;
    getsockname(listener, reinterpret_cast<sockaddr*>(&here), &length);
    g_web = ntohs(here.sin_port);
    const udp::Socket everyone = ::socket(AF_INET, SOCK_DGRAM, 0);
    here.sin_port = 0;
    assert(::bind(everyone, reinterpret_cast<sockaddr*>(&here), sizeof here) == 0);
    udp::MakeNonBlocking(everyone);
    getsockname(everyone, reinterpret_cast<sockaddr*>(&here), &length);
    std::thread(Web, listener).detach();
    std::thread(Everyone, everyone).detach();

    // Nothing is asked of the router until the player has it on.
    unsetenv("MW2_OPEN_PORT");
    SetEveryone(htonl(INADDR_LOOPBACK), ntohs(here.sin_port));
    Begin(3074);
    assert(!On() && Now().state == State::Off);
    Close();
    const auto with = [](const Kind& kind) {
        { std::lock_guard lock(g_lock); g_kind = kind; g_mapped.clear(); g_deleted = 0; }
        SetOn(true);
        return Until();
    };
    // Opened for a while, and closed again.
    assert(with({}) == (Seen{ State::Open, false }) && g_mapped == "127.0.0.1" && g_lease == "7200");
    SetOn(false);
    Close();
    assert(g_mapped.empty() && g_deleted == 1 && Now().state == State::Off && !On());
    // One that knows no such thing as a while, and answers in pieces.
    Kind kind;
    kind.error = 725;
    kind.chunked = kind.keepsOpen = true;
    assert(with(kind).state == State::Open && g_lease == "0");
    Close();
    assert(g_deleted == 1);
    // Another router stands before it.
    kind = {};
    kind.outside = "100.64.3.1";
    assert(with(kind) == (Seen{ State::Open, true }));
    Close();
    // A forward made by hand is neither made again nor taken away.
    kind = {};
    kind.to = "127.0.0.1";
    kind.name = "my own";
    assert(with(kind).state == State::Open && g_mapped.empty());
    Close();
    assert(!g_deleted);
    kind.to = "192.168.1.77";
    assert(with(kind).state == State::OtherDevice && g_mapped.empty());
    Close();
    assert(!g_deleted);
    // This program's, which it had no time to take away.
    kind.to = "127.0.0.1";
    kind.name = "World at War PS5";
    assert(with(kind).state == State::Open && !g_mapped.empty());
    Close();
    assert(g_deleted == 1);
    kind = {};
    kind.error = 606;
    assert(with(kind).state == State::Refused);
    Close();
    kind.error = 718;
    assert(with(kind).state == State::OtherDevice);
    Close();
    assert(!g_deleted);
    std::puts("ps5 router: ok");
    std::fflush(nullptr);
    std::_Exit(0);
}
