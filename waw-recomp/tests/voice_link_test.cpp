// Voice chat's way to the other players (runtime/voice/link.h): who is found,
// who is spoken to, and who is no longer.
#include "runtime/voice/link.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cmath>
#include <cstdio>
#include <deque>
#include <memory>

namespace
{
    struct Net;
    struct Wire final : online::Service
    {
        Net& net; uint64_t id;
        std::deque<online::Datagram> in;
        size_t sent = 0;
        Wire(Net& n, uint64_t i) : net(n), id(i) {}
        bool Start() override { return true; }
        uint64_t LocalId() override { return id; }
        uint64_t Account() override { return id; }
        std::string LocalName() override { return "x"; }
        bool Send(uint64_t peer, uint16_t from, uint16_t to, const void* bytes, size_t size) override;
        bool Broadcast(uint16_t from, uint16_t to, const void* bytes, size_t size) override;
        bool Receive(uint16_t port, online::Datagram& out) override
        {
            if (in.empty()) return false;
            assert(in.front().toPort == port);
            out = in.front(); in.pop_front();
            return true;
        }
    };
    struct Net { std::vector<Wire*> all; };
    bool Wire::Send(uint64_t peer, uint16_t from, uint16_t to, const void* bytes, size_t size)
    {
        const auto* b = static_cast<const uint8_t*>(bytes);
        for (Wire* w : net.all) if (w->id == peer) w->in.push_back({ id, from, to, { b, b + size } });
        sent++;
        return true;
    }
    bool Wire::Broadcast(uint16_t from, uint16_t to, const void* bytes, size_t size)
    {
        for (Wire* w : net.all) if (w->id != id) Send(w->id, from, to, bytes, size);
        return true;
    }
}

int main()
{
    using namespace std::chrono_literals;
    Net net;
    Wire a(net, 1), b(net, 2), c(net, 3);
    net.all = { &a, &b, &c };
    voice::Link la, lb, lc;
    voice::Listener ea, eb, ec;
    auto now = voice::Link::Clock::now();
    bool bOn = true;
    std::vector<uint64_t> ra{ 100, 7 }, rb{ 7 }, rc{ 8 };
    const auto turn = [&] { la.Step(a, ea, ra, true, now); lb.Step(b, eb, rb, bOn, now); lc.Step(c, ec, rc, true, now); now += 10ms; };
    turn(); turn(); turn();
    // The two of one session, at once, and not the third.
    assert(la.Others() == 1 && lb.Others() == 1 && lc.Others() == 0);

    std::vector<int16_t> tone(960);
    for (size_t i = 0; i < 960; i++) tone[i] = int16_t(9000 * std::sin(i * 2 * 3.14159265 * 300 / 48000));
    const std::vector<int16_t> silence(960);
    voice::Talker talker;
    talker.Bundle(la.Bundle());
    std::vector<uint8_t> packet;
    float block[960];
    bool heardB = false, heardC = false;
    for (int i = 0; i < 50; i++)
    {
        // In syllables: a tone that goes on is a noise to the codec, and not sent.
        if (talker.Take((i % 10 < 7 ? tone : silence).data(), 960, packet)) { la.Say(a, packet); c.Send(2, 57, 57, packet.data(), packet.size()); }   // c speaks out of turn
        turn();
        heardB = eb.Mix(block, 960, 1) || heardB;
        heardC = ec.Mix(block, 960, 1) || heardC;
    }
    std::printf("sent %llu, heard %d %d\n", (unsigned long long)la.Sent(), heardB, heardC);
    assert(heardB && !heardC && la.Sent() > 20);
    assert(eb.Totals().packets <= la.Sent());

    // Off tells the others at once.
    bOn = false;
    turn(); turn();
    assert(la.Others() == 0 && lb.Others() == 0);
    bOn = true;
    turn(); turn(); turn();
    assert(la.Others() == 1);
    // Another session.
    rb = { 9 };
    turn(); turn();
    assert(la.Others() == 0 && lb.Others() == 0);
    rb = { 7 };
    turn(); turn(); turn();
    assert(la.Others() == 1);
    // Gone without a word.
    net.all = { &a, &c };
    for (int i = 0; i < 700; i++) { la.Step(a, ea, ra, true, now); now += 10ms; }
    assert(la.Others() == 0);
    // What is said of itself is a word a second.
    a.sent = 0;
    for (int i = 0; i < 1000; i++) { la.Step(a, ea, ra, true, now); now += 10ms; }
    assert(a.sent >= 9 && a.sent <= 11);
    // Bytes that are not a word.
    for (size_t size = 0; size < 40; size++)
    {
        std::vector<uint8_t> bytes(size, 'R');
        if (size > 2) { bytes[1] = 1; bytes[2] = uint8_t(size); }
        a.in.push_back({ 3, 57, 57, bytes });
    }
    la.Step(a, ea, ra, true, now);
    assert(la.Others() == 0);
    std::printf("voice link ok\n");
}
