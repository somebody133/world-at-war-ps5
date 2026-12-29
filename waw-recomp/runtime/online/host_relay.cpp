// The relay a copy hosts (host_relay.h). Everything that arrives is a
// stranger's until it carries its copy's token, and every table has a size it
// does not pass: this port is open to the internet.
#include "host_relay.h"
#include "siphash.h"
#include "udp.h"
#include "../log.h"
#include "../../relay/protocol.h"
#include "../ps5/password.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <map>
#include <optional>
#include <random>
#include <system_error>
#include <vector>

namespace
{
    using namespace relay;
    using Clock = std::chrono::steady_clock;
    using Bytes = std::vector<uint8_t>;

    constexpr auto kSearchEvery = std::chrono::milliseconds(900);
    constexpr auto kStrangerKept = std::chrono::seconds(10);
    constexpr size_t kStrangers = 1024;
    constexpr int kLines = 200;      // of the log, about strangers and refusals, in a run

    uint64_t Random()
    {
        uint64_t value = 0;
#ifdef MW2_PS5
        ps5::Random(&value, sizeof value);
#else
        std::random_device source;
        value = uint64_t(source()) << 32 | source();
#endif
        return value;
    }

    using online::Sip;

    // As many packets at once as come in two seconds, then the rate.
    struct Bucket
    {
        double tokens = -1;
        Clock::time_point filled{};
        bool Take(double rate, double cost, Clock::time_point now)
        {
            const double most = rate * 2;
            tokens = tokens < 0 ? most : std::min(most, tokens + std::chrono::duration<double>(now - filled).count() * rate);
            filled = now;
            if (tokens < cost) return false;
            tokens -= cost;
            return true;
        }
    };

    struct Realm
    {
        uint32_t title = 0, version = 0;
        bool operator==(const Realm&) const = default;
    };

    struct Listing
    {
        Advert advert{};                                 // as it came
        std::vector<std::pair<uint32_t, uint32_t>> numbers;
    };

    struct Copy
    {
        sockaddr_in address{};
        uint64_t id = 0, token = 0;
        Realm realm;
        Clock::time_point heard{}, searched{};
        Bucket packets, adverts;
        std::optional<uint32_t> sequence;
        std::optional<Listing> listing;
    };

    struct Stranger
    {
        Bucket hellos, others;
        Clock::time_point seen{};
        // Its game's first Hello, until the challenge to that has an answer.
        Clock::time_point knocked{};
        bool answered = false, told = false;
    };

    uint64_t Key(const sockaddr_in& a) { return uint64_t(ntohl(a.sin_addr.s_addr)) << 16 | ntohs(a.sin_port); }

    // The front of `bytes` as a T, which it is long enough for or not.
    template <typename T> bool Read(const uint8_t* bytes, size_t size, T& out)
    {
        if (size < sizeof out) return false;
        std::memcpy(&out, bytes, sizeof out);
        return true;
    }

    class Host
    {
    public:
        Host(udp::Socket socket, const online::HostRelay::Settings& settings, const online::HostRelay& relay, std::atomic<bool>& reached)
            : socket_(socket), settings_(settings), relay_(relay), reached_(reached), key_{ Random(), Random() }, idKey_{ Random(), Random() } {}
        ~Host() { udp::CloseSocket(socket_); }

        void Run(const std::atomic<bool>& stop)
        {
            Bytes packet(LARGEST);
            auto swept = Clock::now();
            while (!stop)
            {
                pollfd look{ socket_, POLLIN, 0 };
                ::poll(&look, 1, 100);
                // So many before the clock and `stop` are looked at again.
                for (int i = 0; i < 256; i++)
                {
                    sockaddr_in from{};
                    const long got = udp::ReceiveDatagram(socket_, packet.data(), packet.size(), from);
                    if (got < 0) break;
                    Heard(packet.data(), size_t(got), from);
                }
                if (const auto now = Clock::now(); now - swept >= std::chrono::seconds(1))
                {
                    swept = now;
                    Sweep(now);
                }
            }
        }

    private:
        void Say(const sockaddr_in& to, Kind kind, uint64_t peer, const void* bytes, size_t size, uint64_t token = 0)
        {
            if (size > LARGEST - sizeof(Header)) return;
            const Header header{ Big32(MAGIC), kind, {}, Big64(peer), Big64(token) };
            out_.resize(sizeof header + size);
            std::memcpy(out_.data(), &header, sizeof header);
            if (size) std::memcpy(out_.data() + sizeof header, bytes, size);
            udp::SendDatagram(socket_, out_.data(), out_.size(), to);
        }

        bool Lets() { return lines_ < kLines && ++lines_; }

        void Refuse(const sockaddr_in& to, const std::string& why)
        {
            if (Lets()) LOGW("host: refused somebody: %s", why.c_str());
            Say(to, Kind_Refused, 0, why.data(), why.size());
        }

        Copy* ById(uint64_t id)
        {
            for (auto& [key, copy] : copies_) if (copy.id == id) return &copy;
            return nullptr;
        }

        size_t From(const sockaddr_in& address, bool listing) const
        {
            size_t count = 0;
            for (const auto& [key, copy] : copies_)
                count += copy.address.sin_addr.s_addr == address.sin_addr.s_addr && (!listing || copy.listing);
            return count;
        }

        void Heard(const uint8_t* bytes, size_t size, const sockaddr_in& from)
        {
            Header header;
            if (!Read(bytes, size, header) || Big32(header.magic) != MAGIC) return;
            const uint8_t* body = bytes + sizeof header;
            size -= sizeof header;
            if (size > settings_.payload) return;
            const auto now = Clock::now();
            const uint64_t token = Big64(header.token);
            const auto found = copies_.find(Key(from));
            if (found == copies_.end() || found->second.token != token)
            {
                const bool hello = header.kind == Kind_Hello;
                if (!Answers(from, hello, now)) return;
                if (hello) Hello_(from, Big64(header.peer) & ID_MASK, token, body, size, now);
                else if (header.kind != Kind_Bye && found == copies_.end()) Say(from, Kind_Unknown, 0, nullptr, 0);
                return;
            }
            Copy& copy = found->second;
            copy.heard = now;
            double cost = 1;
            if (header.kind == Kind_All)
            {
                size_t others = 0;
                for (const auto& [key, other] : copies_) others += other.id != copy.id && other.realm == copy.realm;
                cost = std::clamp(double(others), 1.0, double(settings_.rate));
            }
            if (!copy.packets.Take(settings_.rate, cost, now) || !all_.Take(settings_.totalRate, cost, now))
            {
                if (Lets()) LOGW("host: a packet of %012llx is dropped: too many a second", static_cast<unsigned long long>(copy.id));
                return;
            }
            switch (header.kind)
            {
            case Kind_Hello:
                Hello_(from, copy.id, token, body, size, now);
                break;
            case Kind_To:
                if (const Copy* to = ById(Big64(header.peer)); to && to->realm == copy.realm)
                    Say(to->address, Kind_From, copy.id, body, size);
                break;
            case Kind_All:
                for (const auto& [key, other] : copies_)
                    if (other.id != copy.id && other.realm == copy.realm) Say(other.address, Kind_From, copy.id, body, size);
                break;
            case Kind_Advertise:
                Advertise(copy, body, size, now);
                break;
            case Kind_Search:
                Search_(copy, body, size, now);
                break;
            case Kind_Ping:
                Say(from, Kind_Pong, Big64(header.peer), nullptr, 0);
                break;
            case Kind_FileAsk:
                // No playlists here: the game offers its own.
                if (FileAsk ask; size == sizeof ask && Read(body, size, ask) && !ask.offset)
                {
                    const FileChunk none{};
                    Say(from, Kind_FileChunk, 0, &none, sizeof none);
                }
                break;
            case Kind_Bye:
                LOGI("host: %012llx left, %zu here", static_cast<unsigned long long>(copy.id), copies_.size() - 1);
                copies_.erase(found);
                break;
            default:
                break;
            }
        }

        // Whether what an address with no copy here sent may be answered.
        bool Answers(const sockaddr_in& from, bool hello, Clock::time_point now)
        {
            const uint32_t address = from.sin_addr.s_addr;
            auto it = strangers_.find(address);
            if (it == strangers_.end() && strangers_.size() < kStrangers) it = strangers_.emplace(address, Stranger{}).first;
            bool fits = true;
            if (it != strangers_.end())
            {
                it->second.seen = now;
                fits = hello ? it->second.hellos.Take(20, 1, now) : it->second.others.Take(5, 1, now);
            }
            return fits && allStrangers_.Take(200, 1, now);
        }

        void Hello_(const sockaddr_in& from, uint64_t had, uint64_t token, const uint8_t* body, size_t size, Clock::time_point now)
        {
            // Nothing is kept, and nothing larger than the Hello goes back,
            // until the address has shown that it hears what is sent to it.
            if (size < SHORTEST_HELLO) return;
            uint64_t expected = Sip(key_, Key(from));
            if (!expected) expected = 1;
            const auto stranger = strangers_.find(from.sin_addr.s_addr);
            const bool outside = ntohl(from.sin_addr.s_addr) >> 24 != 127 && stranger != strangers_.end();
            if (outside) reached_ = true;
            if (token != expected)
            {
                if (outside && stranger->second.knocked == Clock::time_point{}) stranger->second.knocked = now;
                Say(from, Kind_Challenge, 0, nullptr, 0, expected);
                return;
            }
            if (outside) stranger->second.answered = true;
            uint16_t protocol;
            std::memcpy(&protocol, body, sizeof protocol);
            protocol = Big16(protocol);
            if (protocol != PROTOCOL)
            {
                Refuse(from, "this relay speaks protocol " + std::to_string(PROTOCOL) + ", the game " + std::to_string(protocol) +
                                 ": they come from different releases");
                return;
            }
            Hello hello;
            if (size != sizeof hello || !Read(body, size, hello)) return;
            const char* given = reinterpret_cast<const char*>(hello.password);
            const std::string password(given, std::find(given, given + sizeof hello.password, '\0'));
            if (password != relay_.Password())
            {
                Refuse(from, password.empty() ? "a password is needed" : "wrong password");
                return;
            }
            const Realm realm{ Big32(hello.title), Big32(hello.version) };
            if (const auto known = copies_.find(Key(from)); known != copies_.end())
            {
                if (known->second.realm == realm)
                {
                    // Its Welcome was lost.
                    known->second.heard = now;
                    Say(from, Kind_Welcome, known->second.id, nullptr, 0);
                    return;
                }
                copies_.erase(known);    // another game on that port
            }
            if (copies_.size() >= settings_.most) { Refuse(from, "the relay is full"); return; }
            if (From(from, false) >= settings_.perAddress) { Refuse(from, "too many players from this address"); return; }
            uint64_t id = had;
            // Not a random number itself: the PS5 SDK's could be worked back
            // from one that a copy has seen.
            while (!id || ById(id)) id = Sip(idKey_, ++ids_) & ID_MASK;
            Copy copy;
            copy.address = from;
            copy.id = id;
            copy.token = expected;
            copy.realm = realm;
            copy.heard = now;
            copies_.emplace(Key(from), std::move(copy));
            LOGI("host: %012llx joined, title %08X version %08X, %zu here", static_cast<unsigned long long>(id), realm.title,
                 realm.version, copies_.size());
            Say(from, Kind_Welcome, id, nullptr, 0);
        }

        void Advertise(Copy& copy, const uint8_t* body, size_t size, Clock::time_point now)
        {
            Advert advert;
            if (!Read(body, size, advert) || !copy.adverts.Take(4, 1, now)) return;
            const uint32_t sequence = Big32(advert.sequence);
            const bool newer = !copy.sequence || sequence > *copy.sequence;
            if (!advert.open)
            {
                if (!newer) return;
                copy.sequence = sequence;
                copy.listing.reset();
                return;
            }
            if (advert.attributes > MOST_ATTRIBUTES || size != sizeof advert + advert.attributes * sizeof(Attribute)) return;
            if (!newer || (!copy.listing && From(copy.address, true) >= settings_.sessions)) return;
            Listing listing;
            listing.advert = advert;
            for (size_t i = 0; i < advert.attributes; i++)
            {
                Attribute one;
                std::memcpy(&one, body + sizeof advert + i * sizeof one, sizeof one);
                listing.numbers.emplace_back(Big32(one.id), Big32(one.value));
            }
            copy.sequence = sequence;
            copy.listing = std::move(listing);
        }

        void Search_(Copy& copy, const uint8_t* body, size_t size, Clock::time_point now)
        {
            Search search;
            if (!Read(body, size, search)) return;
            const size_t count = Big16(search.wants);
            if (count > MOST_ATTRIBUTES || size != sizeof search + count * sizeof(Want)) return;
            if (copy.searched != Clock::time_point{} && now - copy.searched < kSearchEvery) return;
            copy.searched = now;

            std::vector<const Copy*> fits;
            for (const auto& [key, other] : copies_)
            {
                if (other.id == copy.id || other.realm != copy.realm || !other.listing) continue;
                bool fit = Big32(other.listing->advert.open_public) >= Big32(search.room);
                for (size_t i = 0; fit && i < count; i++)
                {
                    Want want;
                    std::memcpy(&want, body + sizeof search + i * sizeof want, sizeof want);
                    const auto& numbers = other.listing->numbers;
                    const auto it = std::find_if(numbers.begin(), numbers.end(), [&](const auto& n) { return n.first == Big32(want.id); });
                    fit = it != numbers.end() && (want.at_least ? it->second >= Big32(want.value) : it->second == Big32(want.value));
                }
                if (fit) fits.push_back(&other);
            }
            std::stable_sort(fits.begin(), fits.end(), [](const Copy* a, const Copy* b) {
                return Big16(a->listing->advert.rtt) < Big16(b->listing->advert.rtt);
            });
            fits.resize(std::min({ fits.size(), size_t(Big16(search.most)), MOST_RESULTS }));

            // Nothing that fits is an answer too.
            size_t first = 0;
            do
            {
                const size_t here = std::min(fits.size() - first, FOUND_PER_PAGE);
                const ResultsPage page{ search.search, Big16(uint16_t(fits.size())), Big16(uint16_t(first)), Big16(uint16_t(here)), {} };
                Bytes bytes(sizeof page + here * sizeof(Found));
                std::memcpy(bytes.data(), &page, sizeof page);
                for (size_t i = 0; i < here; i++)
                {
                    const Copy& host = *fits[first + i];
                    const Advert& advert = host.listing->advert;
                    Found found{};
                    found.host = Big64(host.id);
                    std::memcpy(found.session, advert.session, sizeof found.session);
                    found.open_public = advert.open_public;
                    found.open_private = advert.open_private;
                    found.filled_public = advert.filled_public;
                    found.filled_private = advert.filled_private;
                    found.rtt = advert.rtt;
                    std::memcpy(bytes.data() + sizeof page + i * sizeof found, &found, sizeof found);
                }
                Say(copy.address, Kind_Results, 0, bytes.data(), bytes.size());
                first += here;
            } while (first < fits.size());
        }

        void Sweep(Clock::time_point now)
        {
            for (auto it = copies_.begin(); it != copies_.end();)
            {
                if (now - it->second.heard < std::chrono::seconds(FORGET_AFTER_SECONDS)) { ++it; continue; }
                LOGI("host: %012llx went quiet, %zu here", static_cast<unsigned long long>(it->second.id), copies_.size() - 1);
                it = copies_.erase(it);
            }
            // Hears it and is not heard: the way back is what fails. Said once
            // for an address, and not which.
            for (auto& [address, s] : strangers_)
                if (s.knocked != Clock::time_point{} && !s.answered && !s.told && now - s.knocked >= std::chrono::seconds(5))
                {
                    s.told = true;
                    if (Lets()) LOGW("host: somebody's game reached this one and never answered back: what is sent to it does not arrive");
                }
            std::erase_if(strangers_, [&](const auto& s) { return now - s.second.seen >= kStrangerKept; });
        }

        const udp::Socket socket_;
        const online::HostRelay::Settings settings_;
        const online::HostRelay& relay_;
        std::atomic<bool>& reached_;
        const std::array<uint64_t, 2> key_, idKey_;
        uint64_t ids_ = 0;
        std::map<uint64_t, Copy> copies_;           // by address and port
        std::map<uint32_t, Stranger> strangers_;    // by address
        Bucket all_, allStrangers_;
        Bytes out_;
        int lines_ = 0;
    };
}

bool online::HostRelay::Start(const Settings& settings)
{
    if (thread_.joinable()) return true;
    if (settings.password.empty() || settings.password.size() >= sizeof(relay::Hello::password))
    {
        LOGE("host: hosting needs a password of 1 to %zu characters", sizeof(relay::Hello::password) - 1);
        return false;
    }
    if (!udp::Startup()) return false;
    const udp::Socket socket = udp::OpenSocket(settings.port, false);
    if (socket == udp::kNoSocket)
    {
        LOGE("host: UDP port %u is taken", unsigned(settings.port));
        return false;
    }
    stop_ = reached_ = false;
    {
        std::lock_guard lock(lock_);
        password_ = settings.password;
    }
    try
    {
        thread_ = std::thread([this, socket, settings] { Host(socket, settings, *this, reached_).Run(stop_); });
    }
    catch (const std::system_error&)
    {
        udp::CloseSocket(socket);
        LOGE("host: no thread to run on");
        return false;
    }
    LOGI("host: a private relay on UDP port %u, with a password, for at most %zu copies", unsigned(settings.port), settings.most);
    return true;
}

bool online::HostRelay::SetPassword(const std::string& password)
{
    if (!thread_.joinable() || password.empty() || password.size() >= sizeof(relay::Hello::password)) return false;
    std::lock_guard lock(lock_);
    password_ = password;
    LOGI("host: another password for who joins from now on");
    return true;
}

std::string online::HostRelay::Password() const
{
    std::lock_guard lock(lock_);
    return password_;
}

void online::HostRelay::Stop()
{
    stop_ = true;
    if (thread_.joinable()) thread_.join();
}

online::HostRelay& online::HostedRelay()
{
    static HostRelay hosted;
    return hosted;
}
