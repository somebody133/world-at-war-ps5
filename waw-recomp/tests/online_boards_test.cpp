// World at War's leaderboards: the players' store (runtime/online/boards.cpp),
// the way two copies hand theirs over (players.cpp, over a stand-in for the
// relay) and the console's structures the title reads them in (waw_boards.cpp).
// The numbers are made up; no game files are involved.
#include "tests/fake_guest.h"
#include "runtime/online/boards.h"
#include "runtime/online/service.h"
#include "runtime/online/transport.h"
#include "runtime/waw_boards.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <random>
#include "runtime/waw_lobby.h"
#include <unistd.h>


namespace fs = std::filesystem;
namespace boards = online::boards;

namespace online { std::unique_ptr<Service> MakePlayers(std::unique_ptr<Transport> transport); }
const online::StartInputs& online::Inputs() { static online::StartInputs in; return in; }
bool online::Trace() { return false; }

namespace
{
    fs::path g_root;
    constexpr uint32_t kWriteAt = 0x1000, kViewsAt = 0x1100, kNumbersAt = 0x2000, kReadAt = 0x4000, kXuidsAt = 0x4100,
                       kSpecsAt = 0x5000, kResultsAt = 0x10000;
    constexpr uint64_t kLive = 0x0009000000000000ull;
    using Packets = std::vector<std::vector<uint8_t>>;
    const boards::Envelope kMine{ 0x01020304, 7 };

    uint32_t Word(uint32_t at) { return *GuestPtr<be32>(at); }
    uint64_t Long(uint32_t at) { return *GuestPtr<be64>(at); }
    void Word(uint32_t at, uint32_t value) { *GuestPtr<be32>(at) = value; }
    void Long(uint32_t at, uint64_t value) { *GuestPtr<be64>(at) = value; }

    // A new run of the copy whose saves are in `name`.
    void Run(const char* name) { boards::ForgetForTest(); g_root = fs::temp_directory_path() / ("boards-" + std::to_string(getpid())) / name; }

    // The title's write of one player's kills board, and a wins one.
    void TitleWrites(uint64_t xuid, int64_t kills, int32_t deaths, int64_t experience, uint32_t board = 0x0A)
    {
        std::memset(guest::Base() + kNumbersAt, 0, 0x400);
        const std::pair<uint32_t, int64_t> numbers[] = { { 0x20000001, kills }, { 0x10000003, deaths },
            { 0x10000018, deaths ? kills * 1000 / deaths : 0 }, { 0x20000021, experience }, { 0x10000099, 5 } };
        uint32_t at = kNumbersAt;
        for (const auto& [id, value] : numbers)
        {
            Word(at, id);
            if (id >> 28 == 2) Long(at + 16, uint64_t(value)); else Word(at + 16, uint32_t(value));
            at += 24;
        }
        Word(kViewsAt, board); Word(kViewsAt + 4, 5); Word(kViewsAt + 8, kNumbersAt);
        Word(kViewsAt + 12, 0x7777); Word(kViewsAt + 16, 5); Word(kViewsAt + 20, kNumbersAt);   // no board of the title's
        Word(kWriteAt, 0x1234); Long(kWriteAt + 8, xuid); Word(kWriteAt + 16, 2); Word(kWriteAt + 20, kViewsAt);
    }
    void Specification(uint32_t board)
    {
        Word(kSpecsAt, board); Word(kSpecsAt + 4, 5);
        for (int i = 0; i < 5; i++) *GuestPtr<be16>(kSpecsAt + 8 + i * 2) = uint16_t(i + 1);
    }
    void Store(uint64_t account, const char* name, int64_t kills, uint32_t board = 0x0A)
    {
        assert(boards::Write(board, { { 0x20000001, kills }, { 0x10000026, 2 }, { 0x20000021, kills * 10 } }));
        boards::Keep(account, name);
    }

    void Structures()
    {
        Run("one");
        TitleWrites(kLive | 101, 30, 12, 4000);
        waw::boards::Write(kWriteAt, 101, "one");
        // Another player's is not kept, nor zeros over what there is.
        TitleWrites(kLive | 102, 99, 1, 1);
        waw::boards::Write(kWriteAt, 101, "one");
        TitleWrites(kLive | 101, 0, 0, 0);
        std::memset(guest::Base() + kNumbersAt + 4 * 24 + 16, 0, 8);
        waw::boards::Write(kWriteAt, 101, "one");
        auto rows = boards::Read(0x0A);
        assert(rows.size() == 1 && rows[0].account == 101 && rows[0].rating == 30 && rows[0].rank == 1 && rows[0].numbers.size() == 4);
        // A newer write is the total from then on, a tie's lost loss with it.
        TitleWrites(kLive | 101, 35, 11, 4500);
        waw::boards::Write(kWriteAt, 101, "one");
        Store(102, "two", 50);
        Store(103, "a very long name of a player's", 20);
        Store(104, "four", 35);

        // By player: those asked for, with the rank each has among all.
        Specification(0x0A);
        Word(kReadAt + 4, 3); Word(kReadAt + 8, kXuidsAt); Word(kReadAt + 12, 1); Word(kReadAt + 16, kSpecsAt);
        Word(kReadAt + 20, 25600); Word(kReadAt + 24, kResultsAt);
        Long(kXuidsAt, kLive | 103); Long(kXuidsAt + 8, kLive | 101); Long(kXuidsAt + 16, kLive | 999);
        assert(waw::boards::ReadPlayers(kReadAt));
        const uint32_t view = Word(kResultsAt + 4);
        assert(Word(kResultsAt) == 1 && Word(view) == 0x0A && Word(view + 4) == 4 && Word(view + 8) == 2);
        const uint32_t row = Word(view + 12);
        assert(Long(row) == (kLive | 101) && Word(row + 8) == 2 && Long(row + 16) == 35 && Word(row + 40) == 5);
        assert(!std::strcmp(GuestPtr<char>(row + 24), "one"));
        const uint32_t cells = Word(row + 44);
        const auto cell = [&](int i) { return cells + i * 24; };
        assert(*GuestPtr<be16>(cell(0)) == 1 && *GuestPtr<uint8_t>(cell(0) + 8) == 1 && Word(cell(0) + 16) == 11);
        assert(Word(cell(1) + 16) == 35 * 1000 / 11);
        assert(*GuestPtr<be16>(cell(3)) == 4 && *GuestPtr<uint8_t>(cell(3) + 8) == 2 && Long(cell(3) + 16) == 4500);
        assert(Long(row + 48) == (kLive | 103) && Word(row + 48 + 8) == 4 && std::strlen(GuestPtr<char>(row + 48 + 24)) == 15);

        // Lists by rank and around a player.
        waw::boards::List list;
        const uint32_t size = waw::boards::Begin(list, 1, 1, 50, 1, kSpecsAt);
        assert(size && size <= 25600 && waw::boards::Read(list, kResultsAt, size));
        assert(Word(view + 4) == 4 && Word(view + 8) == 4);
        for (uint32_t i = 0; i < 4; i++) assert(Word(Word(view + 12) + i * 48 + 8) == i + 1);
        list = {};
        assert(waw::boards::Begin(list, 1, 3, 1, 1, kSpecsAt) && waw::boards::Read(list, kResultsAt, 25600));
        assert(Word(view + 4) == 4 && Word(view + 8) == 1 && Word(Word(view + 12) + 8) == 3);
        list = {};
        assert(waw::boards::Begin(list, 0, kLive | 103, 2, 1, kSpecsAt) && waw::boards::Read(list, kResultsAt, 25600));
        assert(Word(view + 8) == 2 && Word(Word(view + 12) + 8) == 3 && Long(Word(view + 12) + 48) == (kLive | 103));
        list = {};
        assert(waw::boards::Begin(list, 0, kLive | 999, 50, 1, kSpecsAt) && waw::boards::Read(list, kResultsAt, 25600));
        assert(Word(view + 8) == 0 && Word(view + 12) == 0);
        // Nothing past the buffer, and no rows a request makes no sense for.
        std::memset(guest::Base() + kResultsAt, 0xEE, 0x1000);
        assert(waw::boards::Begin(list = {}, 1, 1, 50, 1, kSpecsAt) && waw::boards::Read(list, kResultsAt, 24 + 168 + 100));
        assert(Word(view + 8) == 1);
        for (uint32_t i = 24 + 168; i < 0x1000; i++) assert(*GuestPtr<uint8_t>(kResultsAt + i) == 0xEE);
        assert(!waw::boards::Read(list, kResultsAt, 16));
        assert(!waw::boards::Begin(list = {}, 3, 1, 50, 1, kSpecsAt) && !waw::boards::Begin(list = {}, 1, 1, 0, 1, kSpecsAt));

        // The others are this player's friends.
        size_t next = 0;
        assert(waw::boards::ReadFriends(kResultsAt, 100 * 0xC4, 100, next, 101) == 3);
        assert((Long(kResultsAt) & 0xFFFF) == 103 && !std::strcmp(GuestPtr<char>(kResultsAt + 0xC4 + 8), "four"));
        assert(waw::boards::ReadFriends(kResultsAt, 100 * 0xC4, 100, next, 101) == 0);

        // Another run finds them, one that cannot read the file starts empty and leaves it.
        boards::ForgetForTest();
        assert(boards::Read(0x0A).size() == 4 && boards::Others(101).size() == 3);
        boards::Move(101, 201);
        assert(boards::Read(0x0A)[1].account == 104 && boards::Read(0x0A)[2].account == 201);
        boards::ForgetForTest();
        const fs::path file = g_root / "online" / "boards.bin";
        fs::resize_file(file, fs::file_size(file) - 3);
        assert(boards::Read(0x0A).empty() && fs::exists(g_root / "online" / "boards.bin.unread"));
    }

    // One store at a time here: a copy's scores are written, its packets kept,
    // and the other copy's run then hears them.
    Packets RowsOf(uint64_t own, const std::vector<uint8_t>& ask)
    {
        Packets out;
        boards::Heard(kMine, own, 5, 55, "asker", ask.data(), ask.size(), [&](const auto& packet) { out.push_back(packet); });
        return out;
    }

    void Exchange()
    {
        Run("sender");
        for (uint32_t board = 0x38; board <= 0x67; board++)
            if (board < 0x48 || board > 0x57) Store(102, "two", 100 + board, board);
        const auto offer = boards::Offer(kMine, 102);
        assert(!offer.empty() && boards::Offer(kMine, 102).empty());

        Run("newcomer");
        const auto nothing = boards::Offer(kMine, 102);
        assert(!nothing.empty());              // knows the boards, has no scores

        Run("receiver");
        Packets asked;
        const auto say = [&](uint64_t from, uint64_t account, const std::vector<uint8_t>& packet) {
            asked.clear();
            boards::Heard(kMine, 101, from, account, "two", packet.data(), packet.size(), [&](const auto& p) { asked.push_back(p); });
        };
        say(2, 102, nothing);
        assert(asked.empty());
        say(2, 102, offer);
        assert(asked.size() == 1);
        const auto ask = asked[0];
        say(2, 102, offer);
        assert(asked.empty());                 // asked a moment ago
        say(3, 101, offer);
        assert(asked.empty());                 // no copy speaks for this one's player

        Run("sender");
        const Packets rows = RowsOf(102, ask);
        assert(rows.size() > 1);
        for (const auto& packet : rows) assert(packet.size() <= 1000);
        assert(RowsOf(102, ask).empty());      // answered a moment ago

        Run("receiver");
        say(2, 102, offer);
        say(4, 104, offer);
        for (const auto& packet : rows) say(4, 105, packet);   // not who made the offer
        assert(boards::Read(0x38).empty());
        // Out of order, twice, and one lost at first.
        for (size_t i = rows.size(); i-- > 1;) { say(2, 102, rows[i]); say(2, 102, rows[i]); }
        assert(boards::Read(0x38).empty());
        say(2, 102, rows[0]);
        assert(boards::Read(0x38).size() == 1 && boards::Read(0x38)[0].rating == 100 + 0x38 && boards::Read(0x38)[0].name == "two");
        say(2, 102, offer);
        assert(asked.empty());                 // nothing new to ask for

        // Anything at all may arrive.
        std::mt19937 random(1);
        for (int i = 0; i < 200000; i++)
        {
            auto packet = i & 1 ? rows[random() % rows.size()] : offer;
            for (int k = random() % 4; k >= 0; k--) packet[random() % packet.size()] = uint8_t(random());
            if (random() % 3 == 0) packet.resize(random() % (packet.size() + 1));
            say(6 + random() % 400, 200 + random() % 300, packet);
        }
        assert(boards::Others(101).size() <= 100);
    }
}

namespace
{
    // The packets among a copy's others (players.cpp): an offer is answered,
    // one of a player two copies claim to be is not.
    void Carried()
    {
        struct Room final : online::Transport
        {
            std::deque<std::pair<uint64_t, std::vector<uint8_t>>> in;
            Packets out;
            bool Open() override { return true; }
            const char* Name() const override { return "test"; }
            uint64_t LocalId() const override { return 1; }
            bool SendTo(uint64_t, const void* bytes, size_t size) override
            {
                const auto* p = static_cast<const uint8_t*>(bytes);
                out.push_back({ p, p + size });
                return true;
            }
            bool SendAll(const void* bytes, size_t size) override { return SendTo(0, bytes, size); }
            long Next(void* bytes, size_t, uint64_t& from) override
            {
                if (in.empty()) return -1;
                const auto [who, packet] = in.front();
                in.pop_front();
                std::memcpy(bytes, packet.data(), packet.size());
                from = who;
                return long(packet.size());
            }
        };
        Run("carried");
        auto made = std::make_unique<Room>();
        Room& room = *made;
        auto players = online::MakePlayers(std::move(made));
        assert(players->Start());
        // Its own presence, as another copy with another number would say it.
        online::Invite none;
        players->NextInvite(none);
        std::vector<uint8_t> hello = room.out.at(0);
        hello[4] ^= 0xFF;
        hello[19] = 77;           // the account's last byte
        const std::vector<uint8_t> offer = { 'W', 'A', 'W', 'B', 9, 9, 9, 9, 0, 0, 3, 0, 1, 2, 3, 4, 5, 6, 7, 8 };
        const auto asks = [&](uint64_t from) {
            room.out.clear();
            room.in.push_back({ from, offer });
            players->NextInvite(none);
            size_t count = 0;
            for (const auto& packet : room.out) count += packet.size() == 20 && packet[3] == 'B' && packet[8] == 1;
            return count == 1;
        };
        assert(!asks(8));         // nobody known
        room.in.push_back({ 8, hello });
        assert(asks(8));
        room.in.push_back({ 9, hello });
        assert(!asks(9));
    }
}

namespace kernel { const fs::path& SaveRoot() { return g_root; } }

int main()
{
    Structures();
    Exchange();
    Carried();
    fs::remove_all(g_root.parent_path());
    std::puts("online_boards_test: ok");
}
