#include "link.h"
#include "../log.h"

#include <algorithm>

namespace
{
    // Not one of the title's: those are 1000 and up a few, 3074 and what a
    // socket picks.
    constexpr uint16_t kPort = 57;
    // An announcement: 'R', the version, the count of tags, a zero, the tags.
    constexpr uint8_t kMark = 'R', kVersion = 1;
    constexpr size_t kHeader = 4, kMostRooms = 4, kMostOthers = 31;
    constexpr auto kSayEvery = std::chrono::seconds(1);
    constexpr auto kGoneAfter = std::chrono::seconds(6);
}

void voice::Link::Announce(online::Service& service, Clock::time_point now)
{
    said_ = now;
    std::vector<uint8_t> packet{ kMark, kVersion, uint8_t(rooms_.size()), 0 };
    for (const uint64_t room : rooms_)
        for (int shift = 56; shift >= 0; shift -= 8) packet.push_back(uint8_t(room >> shift));
    service.Broadcast(kPort, kPort, packet.data(), packet.size());
}

void voice::Link::Step(online::Service& service, Listener& listener, const std::vector<uint64_t>& rooms, bool on, Clock::time_point now)
{
    std::vector<uint64_t> wanted = on ? rooms : std::vector<uint64_t>{};
    if (wanted.size() > kMostRooms) wanted.erase(wanted.begin(), wanted.end() - kMostRooms);
    const bool changed = wanted != rooms_;
    if (changed)
    {
        // Who was in the old ones and is in these says so again.
        for (const auto& [id, heard] : others_) listener.Forget(id);
        others_.clear();
        rooms_ = std::move(wanted);
    }
    online::Datagram datagram;
    bool answers = changed;
    // As many as a full match says in the time: the rest is for the next turn.
    for (int i = 0; i < 256 && service.Receive(kPort, datagram); i++)
    {
        const std::vector<uint8_t>& bytes = datagram.bytes;
        if (datagram.fromPort != kPort || bytes.empty() || rooms_.empty()) continue;
        const auto known = others_.find(datagram.from);
        if (bytes[0] != kMark)
        {
            if (known != others_.end()) listener.Hear(datagram.from, bytes.data(), bytes.size());
            continue;
        }
        if (bytes.size() < kHeader || bytes[1] != kVersion || bytes[2] > kMostRooms || bytes.size() != kHeader + bytes[2] * 8u) continue;
        bool here = false;
        for (size_t at = kHeader; at < bytes.size(); at += 8)
        {
            uint64_t room = 0;
            for (size_t k = 0; k < 8; k++) room = room << 8 | bytes[at + k];
            here = here || std::find(rooms_.begin(), rooms_.end(), room) != rooms_.end();
        }
        if (here && known != others_.end()) known->second = now;
        else if (here && others_.size() < kMostOthers)
        {
            others_[datagram.from] = now;
            answers = true;                        // it hears of this copy at once
            LOGI("voice: %012llx has voice chat on in this session, %zu here", static_cast<unsigned long long>(datagram.from), others_.size());
        }
        else if (!here && known != others_.end())
        {
            LOGI("voice: %012llx left the session", static_cast<unsigned long long>(datagram.from));
            others_.erase(known);
            listener.Forget(datagram.from);
        }
    }
    for (auto it = others_.begin(); it != others_.end();)
    {
        if (now - it->second < kGoneAfter) { ++it; continue; }
        LOGI("voice: %012llx went quiet", static_cast<unsigned long long>(it->first));
        listener.Forget(it->first);
        it = others_.erase(it);
    }
    if ((!rooms_.empty() || changed) && (answers || now - said_ >= kSayEvery)) Announce(service, now);
}

void voice::Link::Say(online::Service& service, const std::vector<uint8_t>& packet)
{
    for (const auto& [id, heard] : others_) sent_ += service.Send(id, kPort, kPort, packet.data(), packet.size());
}
