// The players' leaderboards (boards.h).
#include "boards.h"
#include "../kernel/kernel.h"
#include "../log.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>

namespace
{
    namespace fs = std::filesystem;
    using namespace online::boards;
    using Clock = std::chrono::steady_clock;
    using Bytes = std::vector<uint8_t>;
    using Boards = std::map<uint32_t, Numbers>;

    // ---- the title's boards ---------------------------------------------------
    // Four kinds, each with a board over every mode and one for each of sixteen.
    constexpr uint32_t kScore = 0x20000001, kDeaths = 0x10000003, kKillRatio = 0x10000018, kKillStreak = 0x1000001B;
    constexpr uint32_t kWins = 0x2000001C, kLosses = 0x1000001D, kWinRatio = 0x1000001E, kWinStreak = 0x1000001F;
    constexpr uint32_t kTime = 0x10000020, kExperience = 0x20000021, kPrestige = 0x10000026;
    // The first is what orders the board, the rest its columns from 1. Kills
    // stand under the same number as the score.
    constexpr uint32_t kKinds[4][6] = {
        { kScore, kDeaths, kKillRatio, kKillStreak, kExperience, kPrestige },
        { kWins, kLosses, kWinRatio, kWinStreak, kExperience, kPrestige },
        { kScore, kTime, kPrestige, kExperience, 0, 0 },
        { kWins, kWinStreak, kTime, kExperience, kPrestige, 0 },
    };
    constexpr size_t kMostBoards = 4 * 17;

    const uint32_t* KindOf(uint32_t board)
    {
        if (board == 0x0A || (board >= 0x38 && board <= 0x47)) return kKinds[0];
        if (board == 0x0B || (board >= 0x48 && board <= 0x57)) return kKinds[1];
        if (board == 0x0C || (board >= 0x58 && board <= 0x67)) return kKinds[2];
        if (board >= 0x27 && board <= 0x37) return kKinds[3];
        return nullptr;
    }

    bool Belongs(uint32_t board, uint32_t id, int64_t value)
    {
        const uint32_t* kind = KindOf(board);
        if (!kind || !id || std::find(kind, kind + 6, id) == kind + 6) return false;
        return id >> 28 != 1 || value == int32_t(value);
    }

    // ---- bytes ------------------------------------------------------------------
    template <typename T> void Put(Bytes& out, T value)
    {
        for (int i = int(sizeof value) - 1; i >= 0; i--) out.push_back(uint8_t(uint64_t(value) >> (i * 8)));
    }
    struct Reader
    {
        const uint8_t* at;
        size_t left;
        bool good = true;
        template <typename T> T Get()
        {
            if (left < sizeof(T)) { good = false; left = 0; return 0; }
            uint64_t value = 0;
            for (size_t i = 0; i < sizeof(T); i++) value = value << 8 | at[i];
            at += sizeof(T);
            left -= sizeof(T);
            return T(value);
        }
    };

    uint64_t Sum(const Bytes& bytes)
    {
        uint64_t sum = 14695981039346656037ull;
        for (const uint8_t byte : bytes) sum = (sum ^ byte) * 1099511628211ull;
        return sum;
    }

    void PutBoard(Bytes& out, uint32_t board, const Numbers& numbers)
    {
        Put(out, board);
        Put(out, uint8_t(numbers.size()));
        for (const auto& [id, value] : numbers) { Put(out, id); Put(out, value); }
    }
    bool GetBoard(Reader& in, uint32_t& board, Numbers& numbers)
    {
        board = in.Get<uint32_t>();
        const uint8_t count = in.Get<uint8_t>();
        if (!in.good || !KindOf(board) || count > 6) return false;
        for (uint8_t i = 0; i < count; i++)
        {
            const uint32_t id = in.Get<uint32_t>();
            const int64_t value = in.Get<int64_t>();
            if (!in.good || !Belongs(board, id, value) || !numbers.emplace(id, value).second) return false;
        }
        return true;
    }
    uint64_t SumOf(const Boards& boards)
    {
        Bytes bytes;
        for (const auto& [board, numbers] : boards) PutBoard(bytes, board, numbers);
        return Sum(bytes);
    }

    // ---- who is kept ----------------------------------------------------------------
    struct Player
    {
        std::string name;
        int64_t met = 0;        // when his scores last changed here, in seconds
        Boards boards;
        uint64_t sum = 0;       // of `boards`
    };
    constexpr size_t kMostOthers = 100;
    constexpr size_t kMostName = 31;
    constexpr uint32_t kFile = 0x57415742, kFormat = 1;   // "WAWB"

    std::mutex g_lock;
    bool g_loaded = false;
    std::map<uint64_t, Player> g_players;
    Boards g_written;           // this player's, until Keep

    fs::path File() { return kernel::SaveRoot() / "online" / "boards.bin"; }

    bool Parse(const Bytes& bytes, std::map<uint64_t, Player>& players)
    {
        if (bytes.size() < 8) return false;
        const Bytes body(bytes.begin(), bytes.end() - 8);
        Reader end{ bytes.data() + body.size(), 8 };
        if (end.Get<uint64_t>() != Sum(body)) return false;
        Reader in{ body.data(), body.size() };
        if (in.Get<uint32_t>() != kFile || in.Get<uint32_t>() != kFormat) return false;
        const uint16_t count = in.Get<uint16_t>();
        for (uint16_t i = 0; i < count; i++)
        {
            const uint64_t account = in.Get<uint64_t>();
            Player player;
            player.met = in.Get<int64_t>();
            const uint8_t length = in.Get<uint8_t>();
            if (length > kMostName || in.left < length) return false;
            player.name.assign(reinterpret_cast<const char*>(in.at), length);
            in.at += length;
            in.left -= length;
            const uint8_t boards = in.Get<uint8_t>();
            for (uint8_t j = 0; j < boards; j++)
            {
                uint32_t board = 0;
                Numbers numbers;
                if (!GetBoard(in, board, numbers)) return false;
                player.boards[board] = std::move(numbers);
            }
            if (!in.good) return false;
            player.sum = SumOf(player.boards);
            players[account] = std::move(player);
        }
        return in.good && !in.left;
    }

    void LoadLocked()
    {
        if (g_loaded) return;
        g_loaded = true;
        const fs::path file = File();
        std::ifstream in(file, std::ios::binary);
        if (!in) return;
        const Bytes bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        in.close();
        std::map<uint64_t, Player> players;
        if (Parse(bytes, players))
        {
            g_players = std::move(players);
            LOGI("boards: the scores of %zu players are kept here", g_players.size());
            return;
        }
        // Set aside and not written over: it may be a newer version's.
        fs::path aside = file;
        aside += ".unread";
        std::error_code ec;
        fs::rename(file, aside, ec);
        LOGE("boards: boards.bin could not be read and is now boards.bin.unread; the boards start empty");
    }

    void SaveLocked()
    {
        Bytes bytes;
        Put(bytes, kFile);
        Put(bytes, kFormat);
        Put(bytes, uint16_t(g_players.size()));
        for (const auto& [account, player] : g_players)
        {
            Put(bytes, account);
            Put(bytes, player.met);
            Put(bytes, uint8_t(player.name.size()));
            bytes.insert(bytes.end(), player.name.begin(), player.name.end());
            Put(bytes, uint8_t(player.boards.size()));
            for (const auto& [board, numbers] : player.boards) PutBoard(bytes, board, numbers);
        }
        Put(bytes, Sum(bytes));
        const fs::path file = File();
        fs::path made = file;
        made += ".new";
        std::error_code ec;
        fs::create_directories(file.parent_path(), ec);
        std::ofstream out(made, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
        out.close();
        // A run that ends halfway leaves the file it had.
        if (out) fs::rename(made, file, ec);
        if (!out || ec) LOGE("boards: the scores could not be saved");
    }

    // A name for a screen: printable, and no longer than one may be.
    std::string Tidy(std::string name)
    {
        for (char& c : name) if (uint8_t(c) < ' ' || c == 0x7F) c = ' ';
        if (name.size() > kMostName) name.resize(kMostName);
        return name;
    }

    // ---- between copies ---------------------------------------------------------------
    // offer: `count` boards, whose sum is `sum`. ask: send them, please. rows:
    // `count` of them from `first` on, after the header.
    enum : uint8_t { kOffer, kAsk, kRows };
    constexpr size_t kHeader = 4 + 4 + 4 + 8;
    // For the other's log, which build this is: 0 from one before build 19.
    constexpr uint8_t kVersion = 38;
    constexpr size_t kMostPacket = 1000;     // fits a datagram the internet does not split
    constexpr auto kOfferEvery = std::chrono::seconds(5);
    constexpr auto kAskEvery = std::chrono::seconds(4);
    constexpr auto kAnswerEvery = std::chrono::seconds(2);
    constexpr size_t kMostTalks = 256;

    struct Talk
    {
        uint64_t account = 0, sum = 0;
        uint8_t count = 0;
        int said = -1;       // the boards he offered, as last logged
        std::map<uint8_t, std::pair<uint32_t, Numbers>> got;
        Clock::time_point heard{}, asked{}, answered{};
    };
    std::map<uint64_t, Talk> g_talks;        // by the service's id
    Clock::time_point g_offered{};

    Bytes Begin(const Envelope& envelope, uint8_t kind, uint8_t first, uint8_t count, uint64_t sum)
    {
        Bytes out(8);
        std::memcpy(out.data(), &envelope.magic, 4);
        std::memcpy(out.data() + 4, &envelope.instance, 4);
        out.insert(out.end(), { kind, first, count, kVersion });
        Put(out, sum);
        return out;
    }

    void MakeRoomLocked(uint64_t own)
    {
        for (;;)
        {
            const size_t others = g_players.size() - g_players.count(own);
            if (others <= kMostOthers) return;
            auto oldest = g_players.end();
            for (auto it = g_players.begin(); it != g_players.end(); ++it)
                if (it->first != own && (oldest == g_players.end() || it->second.met < oldest->second.met)) oldest = it;
            g_players.erase(oldest);
        }
    }
}

uint32_t online::boards::RatingOf(uint32_t board)
{
    const uint32_t* kind = KindOf(board);
    return kind ? kind[0] : 0;
}

uint32_t online::boards::ColumnOf(uint32_t board, uint32_t column)
{
    const uint32_t* kind = KindOf(board);
    return kind && column >= 1 && column < 6 ? kind[column] : 0;
}

bool online::boards::Write(uint32_t board, const Numbers& numbers)
{
    if (!KindOf(board)) return false;
    Numbers kept;
    for (const auto& [id, value] : numbers) if (Belongs(board, id, value)) kept[id] = value;
    if (kept.empty()) return false;
    std::lock_guard g(g_lock);
    g_written[board] = std::move(kept);
    return true;
}

void online::boards::Keep(uint64_t account, const std::string& name)
{
    std::lock_guard g(g_lock);
    if (g_written.empty()) return;
    LoadLocked();
    Player& player = g_players[account];
    player.name = Tidy(name);
    player.met = int64_t(std::time(nullptr));
    // A number the title left out of this write is what it was.
    for (auto& [board, numbers] : g_written)
        for (const auto& [id, value] : numbers) player.boards[board][id] = value;
    g_written.clear();
    player.sum = SumOf(player.boards);
    g_offered = {};       // said at once
    SaveLocked();
}

std::vector<Row> online::boards::Read(uint32_t board)
{
    const uint32_t rating = RatingOf(board);
    std::vector<Row> rows;
    if (!rating) return rows;
    std::lock_guard g(g_lock);
    LoadLocked();
    for (const auto& [account, player] : g_players)
    {
        const auto kept = player.boards.find(board);
        if (kept == player.boards.end()) continue;
        Row row{ account, player.name, 0, 0, kept->second };
        if (const auto value = row.numbers.find(rating); value != row.numbers.end()) row.rating = value->second;
        rows.push_back(std::move(row));
    }
    std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) {
        return a.rating != b.rating ? a.rating > b.rating : a.account < b.account;
    });
    for (size_t i = 0; i < rows.size(); i++) rows[i].rank = uint32_t(i + 1);
    return rows;
}

std::vector<Known> online::boards::Others(uint64_t account)
{
    std::vector<Known> others;
    std::lock_guard g(g_lock);
    LoadLocked();
    for (const auto& [id, player] : g_players) if (id != account) others.push_back({ id, player.name });
    std::sort(others.begin(), others.end(), [](const Known& a, const Known& b) {
        return a.name != b.name ? a.name < b.name : a.account < b.account;
    });
    return others;
}

void online::boards::Move(uint64_t from, uint64_t to)
{
    std::lock_guard g(g_lock);
    LoadLocked();
    const auto it = g_players.find(from);
    if (from == to || it == g_players.end() || g_players.count(to)) return;
    g_players[to] = std::move(it->second);
    g_players.erase(from);
    SaveLocked();
}

std::vector<uint8_t> online::boards::Offer(const Envelope& envelope, uint64_t account)
{
    std::lock_guard g(g_lock);
    const auto now = Clock::now();
    if (g_offered != Clock::time_point{} && now - g_offered < kOfferEvery) return {};
    g_offered = now;
    LoadLocked();
    const auto own = g_players.find(account);
    // No scores yet is said too (a count of 0, which nobody asks for): silence
    // then means a copy that does not know the boards.
    if (own == g_players.end() || own->second.boards.empty()) return Begin(envelope, kOffer, 0, 0, 0);
    return Begin(envelope, kOffer, 0, uint8_t(own->second.boards.size()), own->second.sum);
}

void online::boards::Heard(const Envelope& envelope, uint64_t own, uint64_t from, uint64_t account, const std::string& name,
                           const uint8_t* bytes, size_t size, const std::function<void(const std::vector<uint8_t>&)>& answer)
{
    // The words of this copy's own player are this copy's alone.
    if (size < kHeader || !account || account == own) return;
    Reader in{ bytes + 8, size - 8 };
    const uint8_t kind = in.Get<uint8_t>(), first = in.Get<uint8_t>(), count = in.Get<uint8_t>();
    const uint8_t version = in.Get<uint8_t>();
    const uint64_t sum = in.Get<uint64_t>();
    const auto now = Clock::now();

    std::lock_guard g(g_lock);
    LoadLocked();
    std::erase_if(g_talks, [&](const auto& entry) { return now - entry.second.heard > std::chrono::seconds(30); });
    if (!g_talks.count(from) && g_talks.size() >= kMostTalks) return;
    Talk& talk = g_talks[from];
    talk.heard = now;

    if (kind == kAsk)
    {
        const auto mine = g_players.find(own);
        if (mine == g_players.end() || (talk.answered != Clock::time_point{} && now - talk.answered < kAnswerEvery)) return;
        talk.answered = now;
        const Player& player = mine->second;
        Bytes packet;
        uint8_t index = 0, held = 0;
        const auto send = [&] {
            if (!held) return;
            packet[10] = held;
            answer(packet);
            held = 0;
        };
        for (const auto& [board, numbers] : player.boards)
        {
            Bytes one;
            PutBoard(one, board, numbers);
            if (held && packet.size() + one.size() > kMostPacket) send();
            if (!held) packet = Begin(envelope, kRows, index, 0, player.sum);
            packet.insert(packet.end(), one.begin(), one.end());
            held++;
            index++;
        }
        send();
        return;
    }
    if (kind == kOffer)
    {
        const auto kept = g_players.find(account);
        if (talk.said != count)
        {
            talk.said = count;
            LOGI("boards: another player's game (build %u) offers %u boards%s", version, count,
                 kept != g_players.end() && kept->second.sum == sum ? ", kept here already" : "");
        }
        if (!count || count > kMostBoards || (kept != g_players.end() && kept->second.sum == sum)) return;
        if (talk.account != account || talk.sum != sum || talk.count != count)
        {
            // Other scores than the ones asked for before: asked for at once.
            talk.account = account;
            talk.sum = sum;
            talk.count = count;
            talk.got.clear();
            talk.asked = {};
        }
        if (talk.asked != Clock::time_point{} && now - talk.asked < kAskEvery) return;
        talk.asked = now;
        answer(Begin(envelope, kAsk, 0, 0, sum));
        return;
    }
    if (kind != kRows || talk.account != account || talk.sum != sum || !talk.count) return;
    if (size_t(first) + count > talk.count) return;
    for (uint8_t i = 0; i < count; i++)
    {
        uint32_t board = 0;
        Numbers numbers;
        if (!GetBoard(in, board, numbers)) return;
        talk.got[uint8_t(first + i)] = { board, std::move(numbers) };
    }
    if (talk.got.size() != talk.count) return;
    Boards boards;
    for (auto& [index, one] : talk.got) boards[one.first] = std::move(one.second);
    talk.got.clear();
    talk.count = 0;
    if (SumOf(boards) != sum) return;     // the next offer asks again
    Player& player = g_players[account];
    player.name = Tidy(name);
    player.met = int64_t(std::time(nullptr));
    player.boards = std::move(boards);
    player.sum = sum;
    LOGI("boards: another player's scores arrived, %zu boards", player.boards.size());
    MakeRoomLocked(own);
    SaveLocked();
}

void online::boards::ForgetForTest()
{
    std::lock_guard g(g_lock);
    g_loaded = false;
    g_players.clear();
    g_written.clear();
    g_talks.clear();
    g_offered = {};
}
