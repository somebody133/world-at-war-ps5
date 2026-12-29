// Invitations between copies (runtime/online/players.cpp): one waits for its
// answer, says which of the title's programs it is to, and goes when what it
// was to does. Over a stand-in for the relay.
#include "runtime/online/service.h"
#include "runtime/online/transport.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <deque>
#include <memory>
#include <thread>
#include <utility>
#include <vector>

namespace online { std::unique_ptr<Service> MakePlayers(std::unique_ptr<Transport> transport); }

namespace
{
    std::deque<std::pair<uint64_t, std::vector<uint8_t>>> g_mail[3];
    online::StartInputs g_inputs;

    class Room final : public online::Transport
    {
    public:
        explicit Room(uint64_t id) : id_(id) {}
        bool Open() override { return true; }
        const char* Name() const override { return "test"; }
        uint64_t LocalId() const override { return id_; }
        bool Public() const override { return true; }
        bool SendTo(uint64_t peer, const void* bytes, size_t size) override
        {
            const auto* p = static_cast<const uint8_t*>(bytes);
            g_mail[peer].push_back({ id_, { p, p + size } });
            return true;
        }
        bool SendAll(const void* bytes, size_t size) override
        {
            for (uint64_t peer = 1; peer < 3; peer++) if (peer != id_) SendTo(peer, bytes, size);
            return true;
        }
        long Next(void* bytes, size_t size, uint64_t& from) override
        {
            auto& mail = g_mail[id_];
            if (mail.empty()) return -1;
            const auto [who, packet] = mail.front();
            mail.pop_front();
            assert(packet.size() <= size);
            std::memcpy(bytes, packet.data(), packet.size());
            from = who;
            return long(packet.size());
        }
    private:
        uint64_t id_;
    };
}

const online::StartInputs& online::Inputs() { return g_inputs; }
bool online::Trace() { return false; }

int main()
{
    g_inputs.account = 101;
    g_inputs.profileName = "one";
    auto host = online::MakePlayers(std::make_unique<Room>(1));
    assert(host->Start());
    g_inputs.account = 102;
    g_inputs.profileName = "two";
    auto guest = online::MakePlayers(std::make_unique<Room>(2));
    assert(guest->Start());

    online::Invite none;
    online::Invitation asks;
    const auto frames = [&] { for (int i = 0; i < 2; i++) { host->NextInvite(none); guest->NextInvite(none); } };
    frames();
    assert(guest->PeerCount() == 1 && host->PeerCount() == 1);
    assert(!host->InviteFriend(2) && !guest->Waiting(asks));      // nothing to invite to
    online::Joinable lobby;
    for (size_t i = 0; i < sizeof lobby.session; i++) lobby.session[i] = uint8_t(i + 1);
    host->SetJoinable(&lobby);
    frames();
    assert(!guest->Waiting(asks));                                // that there is a lobby invites nobody
    assert(host->InviteFriend(2));
    frames();
    assert(guest->Waiting(asks) && asks.id == 1 && asks.name == "one" && asks.program == online::Program::Campaign);
    assert(asks.invite.inviter == 101 && !std::memcmp(asks.invite.session, lobby.session, sizeof lobby.session));
    online::Invite taken;
    assert(!guest->NextInvite(taken));                            // not accepted by itself
    guest->Answer(1, true);
    assert(!guest->Waiting(asks) && guest->NextInvite(taken) && taken.fromInvite && taken.inviter == 101 && !guest->NextInvite(taken));

    // Declined, and for a while not asked again.
    host->InviteFriend(2);
    frames();
    assert(guest->Waiting(asks));
    guest->Answer(1, false);
    host->InviteFriend(2);
    frames();
    assert(!guest->Waiting(asks) && !guest->NextInvite(taken));

    // The lobby closes under an invitation. The other way round, as the
    // guest's own asking is not declined.
    guest->SetJoinable(&lobby);
    assert(guest->InviteFriend(1));
    frames();
    assert(host->Waiting(asks) && asks.invite.inviter == 102);
    guest->SetJoinable(nullptr);
    frames();
    assert(!host->Waiting(asks));
    host->Answer(2, true);
    assert(!host->NextInvite(taken));

    // Taken up from the other program.
    host->Take(asks.invite);
    assert(host->NextInvite(taken) && taken.inviter == 102);

    std::puts("invitations: ok");
}
