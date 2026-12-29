// The relay a copy hosts (runtime/online/host_relay.h), over the loopback: it
// takes nobody without its password, hands packets on between those it took,
// answers a search with what was listed, and outlives nonsense.
// relay/tests/conformance.rs has the protocol in full, for the relay proper.
#include "online/host_relay.h"
#include "online/udp.h"
#include "relay/protocol.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <optional>
#include <random>
#include <string>
#include <vector>

using namespace relay;
using Bytes = std::vector<uint8_t>;

namespace
{
    constexpr uint16_t kPort = 23074;

    struct Packet { Header header; Bytes body; };

    struct Player
    {
        udp::Socket socket = udp::OpenSocket(0, false);
        sockaddr_in to{};
        uint64_t token = 0, id = 0;

        Player()
        {
            to.sin_family = AF_INET;
            to.sin_port = htons(kPort);
            to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        }
        ~Player() { udp::CloseSocket(socket); }

        void Say(Kind kind, uint64_t peer, const void* bytes = nullptr, size_t size = 0)
        {
            const Header header{ Big32(MAGIC), kind, {}, Big64(peer), Big64(token) };
            Bytes packet(sizeof header + size);
            std::memcpy(packet.data(), &header, sizeof header);
            if (size) std::memcpy(packet.data() + sizeof header, bytes, size);
            udp::SendDatagram(socket, packet.data(), packet.size(), to);
        }
        std::optional<Packet> Next(int milliseconds = 1000)
        {
            const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(milliseconds);
            Bytes raw(LARGEST);
            do
            {
                sockaddr_in from{};
                const long got = udp::ReceiveDatagram(socket, raw.data(), raw.size(), from);
                if (got >= long(sizeof(Header)))
                {
                    Packet packet;
                    std::memcpy(&packet.header, raw.data(), sizeof packet.header);
                    packet.body.assign(raw.begin() + sizeof(Header), raw.begin() + got);
                    return packet;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            } while (std::chrono::steady_clock::now() < end);
            return {};
        }
        // What the relay answers to the second Hello, the one with its token.
        Packet Join(const std::string& password, uint32_t title = 1)
        {
            Hello hello{};
            hello.protocol = Big16(PROTOCOL);
            hello.title = Big32(title);
            std::memcpy(hello.password, password.data(), password.size());
            Say(Kind_Hello, 0, &hello, sizeof hello);
            auto answer = Next();
            assert(answer && answer->header.kind == Kind_Challenge);
            token = Big64(answer->header.token);
            Say(Kind_Hello, 0, &hello, sizeof hello);
            answer = Next();
            assert(answer);
            id = Big64(answer->header.peer);
            return *answer;
        }
    };
}

int main()
{
    assert(udp::Startup());
    online::HostRelay host;
    online::HostRelay::Settings settings;
    settings.port = kPort;
    assert(!host.Start(settings) && !host.SetPassword("sesame"));   // no password, no relay
    settings.password = "sesame";
    settings.most = 3;
    assert(host.Start(settings) && host.Start(settings));
    online::HostRelay second;
    assert(!second.Start(settings));           // the port is the first's

    Player a, b, other, none, wrong, late;
    assert(none.Join("").header.kind == Kind_Refused && wrong.Join("sesam").header.kind == Kind_Refused);
    assert(a.Join("sesame").header.kind == Kind_Welcome && b.Join("sesame").header.kind == Kind_Welcome);
    assert(other.Join("sesame", 2).header.kind == Kind_Welcome && a.id && a.id != b.id);
    assert(late.Join("sesame").header.kind == Kind_Refused);

    // Between two of one title, with the sender's id; never to another title.
    a.Say(Kind_To, b.id, "hello", 5);
    auto got = b.Next();
    assert(got && got->header.kind == Kind_From && Big64(got->header.peer) == a.id && got->body == Bytes({ 'h', 'e', 'l', 'l', 'o' }));
    a.Say(Kind_All, 0, "all", 3);
    a.Say(Kind_To, other.id, "no", 2);
    assert(b.Next()->body.size() == 3 && !other.Next(100));

    // A listing, found by who asks for what it has.
    Bytes listing(sizeof(Advert) + sizeof(Attribute));
    Advert advert{};
    advert.sequence = Big32(1);
    advert.open = 1;
    advert.attributes = 1;
    advert.open_public = Big32(8);
    advert.session[0] = 0xA5;
    const Attribute number{ Big32(7), Big32(3) };
    std::memcpy(listing.data(), &advert, sizeof advert);
    std::memcpy(listing.data() + sizeof advert, &number, sizeof number);
    a.Say(Kind_Advertise, 0, listing.data(), listing.size());
    const auto search = [](Player& who, uint32_t least) {
        const relay::Search head{ 5, Big32(1), Big16(50), Big16(1) };
        const Want want{ Big32(7), Big32(least), 1, {} };
        Bytes ask(sizeof head + sizeof want);
        std::memcpy(ask.data(), &head, sizeof head);
        std::memcpy(ask.data() + sizeof head, &want, sizeof want);
        who.Say(Kind_Search, 0, ask.data(), ask.size());
        const auto answer = who.Next();
        assert(answer && answer->header.kind == Kind_Results);
        ResultsPage page;
        std::memcpy(&page, answer->body.data(), sizeof page);
        assert(page.search == 5 && answer->body.size() == sizeof page + Big16(page.count) * sizeof(Found));
        if (Big16(page.count)) assert(answer->body[sizeof page + offsetof(Found, session)] == 0xA5);
        return int(Big16(page.total));
    };
    assert(search(b, 3) == 1 && search(other, 3) == 0);
    std::this_thread::sleep_for(std::chrono::seconds(1));
    assert(search(b, 4) == 0);

    // Nonsense from a stranger and from one it took in.
    std::mt19937 random(7);
    for (int i = 0; i < 4000; i++)
    {
        Bytes body(random() % 300);
        for (uint8_t& byte : body) byte = uint8_t(random());
        (i % 2 ? other : wrong).Say(Kind(random() % 20 == Kind_Bye ? 0 : random() % 9), random() % 4, body.data(), body.size());
        if (i % 50 == 0) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    while (b.Next(50)) {}
    a.Say(Kind_To, b.id, "still", 5);
    assert(b.Next()->body.size() == 5);

    // Another password: who is here stays, and who comes needs the new one.
    assert(host.Password() == "sesame" && !host.SetPassword("") && !host.SetPassword(std::string(200, 'x')));
    assert(host.SetPassword("barley") && host.Password() == "barley");
    Player old, fresh;
    std::this_thread::sleep_for(std::chrono::seconds(1));     // the nonsense used up what a stranger may ask
    assert(old.Join("sesame").header.kind == Kind_Refused);
    a.Say(Kind_To, b.id, "still", 5);
    assert(b.Next()->body.size() == 5);
    b.Say(Kind_Bye, 0);                        // leaves a place
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    assert(fresh.Join("barley").header.kind == Kind_Welcome);

    // Gone and back: it starts again on the same port.
    host.Stop();
    assert(host.Start(settings));
    a.Say(Kind_Alive, 0);
    assert(a.Next()->header.kind == Kind_Unknown);

    // Another machine's first word shows that the way here is open. This one
    // by its own address on a network, where it has one, is as good.
    assert(!host.Reached());
    Player away;
    const udp::Socket way = ::socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in out{}, own{};
    out.sin_family = AF_INET;
    out.sin_port = htons(9);
    out.sin_addr.s_addr = htonl(0xC0000201);
    socklen_t length = sizeof own;
    if (::connect(way, reinterpret_cast<sockaddr*>(&out), sizeof out) == 0 && getsockname(way, reinterpret_cast<sockaddr*>(&own), &length) == 0 &&
        ntohl(own.sin_addr.s_addr) >> 24 != 127)
    {
        away.to.sin_addr = own.sin_addr;
        Hello hello{};
        hello.protocol = Big16(PROTOCOL);
        away.Say(Kind_Hello, 0, &hello, sizeof hello);
        assert(away.Next()->header.kind == Kind_Challenge && host.Reached());
        std::this_thread::sleep_for(std::chrono::seconds(7));      // for the log, by eye
        host.Stop();
        assert(host.Start(settings) && !host.Reached());
    }
    udp::CloseSocket(way);
    std::puts("hosted relay: ok");
}
