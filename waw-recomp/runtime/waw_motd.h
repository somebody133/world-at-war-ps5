#pragma once
// The message of the day on World at War's multiplayer menu. The title takes
// it from Live's title storage (motd-<language>.txt), where nobody writes one
// any more: this port has its own few, another at each start.
#include <cstddef>
#include <string>

namespace waw::motd
{
    size_t Count();
    // The `which`th message, as the title shows it.
    std::string Message(size_t which);
    // This run's, chosen at the first call, and never the last run's.
    const std::string& Today();
    // Whether title storage's file `name` is the message's.
    bool Names(const std::string& name);
}
