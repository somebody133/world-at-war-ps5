#pragma once
// A relay inside the game, for friends who play with each other and nobody
// else: MW2_HOST=1. It speaks what relay/ does (relay/protocol.h), so any copy
// joins it as it joins that one, with MW2_SERVER this machine's address and
// MW2_SERVER_PASSWORD the password. The copy that hosts it joins over the
// loopback. The others need UDP port 3074 of this machine to be reachable:
// over the internet the router has to forward it, and whoever joins knows this
// machine's address, though not each other's.
//
// It is the relay without what a public one needs: no status page, no
// playlists (a copy then offers the release's own), no anonymous copies. A
// password is not optional. relay/src/relay.rs has the reasons for the limits;
// they are smaller here.
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

namespace online
{
    class HostRelay
    {
    public:
        HostRelay() = default;
        ~HostRelay() { Stop(); }
        HostRelay(const HostRelay&) = delete;
        HostRelay& operator=(const HostRelay&) = delete;

        struct Settings
        {
            uint16_t port = 3074;
            std::string password;
            size_t most = 18;          // copies
            size_t perAddress = 8;     // of them behind one router
            size_t sessions = 4;       // listed from one address
            uint32_t rate = 1000;      // packets a second handed on for one copy
            uint32_t totalRate = 8000; // and for all
            size_t payload = 2048;     // bytes after the header
        };

        // True when it runs, which it then does until Stop. Again while it
        // runs changes nothing.
        bool Start(const Settings& settings);
        void Stop();
        // Another password, for who joins from now on: who is here stays.
        // False for one it cannot be, and with no relay running.
        bool SetPassword(const std::string& password);
        std::string Password() const;
        // Whether another machine's game has been heard, let in or not: the
        // way here is open then.
        bool Reached() const { return reached_; }

    private:
        std::thread thread_;
        mutable std::mutex lock_;
        std::string password_;     // what Hellos are held against
        std::atomic<bool> stop_{ false };
        std::atomic<bool> reached_{ false };
    };

    // The run's one.
    HostRelay& HostedRelay();
}
