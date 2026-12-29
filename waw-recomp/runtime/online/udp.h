#pragma once
// The few places the two socket APIs differ, for the transports that use the
// host's UDP (lan.cpp, server.cpp).
#include <cstddef>
#include <cstdint>
#include <cstdlib>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace udp
{
    using Socket = int;
    inline const Socket kNoSocket = -1;
    inline void CloseSocket(Socket s) { ::close(s); }
    inline void MakeNonBlocking(Socket s) { fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK); }
    inline bool Startup() { return true; }

    inline bool SendDatagram(Socket s, const void* data, size_t size, const sockaddr_in& to)
    {
        return ::sendto(s, static_cast<const char*>(data), int(size), 0,
                        reinterpret_cast<const sockaddr*>(&to), sizeof to) >= 0;
    }

    // -1 when nothing is waiting.
    inline long ReceiveDatagram(Socket s, void* data, size_t size, sockaddr_in& from)
    {
        socklen_t length = sizeof from;
        int flags = 0;
#ifdef MW2_PS5
        // O_NONBLOCK does not keep recvfrom from waiting there
        // (runtime/kernel/net.cpp), so it is asked for only what has come.
        pollfd look{ s, POLLIN, 0 };
        if (::poll(&look, 1, 0) <= 0 || !(look.revents & POLLIN)) return -1;
        flags = MSG_DONTWAIT;
#endif
        return long(::recvfrom(s, static_cast<char*>(data), int(size), flags,
                               reinterpret_cast<sockaddr*>(&from), &length));
    }

    // A non-blocking socket on `port` of every address; broadcasts allowed,
    // and the port shared with other copies when `shared`.
    inline Socket OpenSocket(uint16_t port, bool shared)
    {
        Socket s = ::socket(AF_INET, SOCK_DGRAM, 0);
        if (s == kNoSocket) return kNoSocket;
        int on = 1;
        setsockopt(s, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&on), sizeof on);
        if (shared) setsockopt(s, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&on), sizeof on);
        MakeNonBlocking(s);
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_ANY);
        address.sin_port = htons(port);
        if (::bind(s, reinterpret_cast<sockaddr*>(&address), sizeof address) != 0)
        {
            CloseSocket(s);
            return kNoSocket;
        }
        return s;
    }

    // A port of a copy's own, the first free one above `base`; `slot` is how
    // far above, 0 for the first copy on this machine to start.
    inline Socket OpenOwnSocket(uint16_t base, uint32_t& slot)
    {
        for (slot = 0; slot < 64; slot++)
            if (Socket s = OpenSocket(uint16_t(base + 1 + slot), false); s != kNoSocket) return s;
        return kNoSocket;
    }
}
