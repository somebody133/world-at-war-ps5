#pragma once
// Asks the home's router to send the port this console hosts on to it (UPnP's
// Internet Gateway Device), so that a player who hosts for friends has no
// router to set up. Only when the player has it on in the debug menu
// (MW2_OPEN_PORT=1): what it opens is closed again when the game goes, and
// lapses by itself where it could not be. A forward somebody made by hand is
// left as it is, and so is another device's.
#ifdef MW2_PS5
#include <cstdint>
#include <string>
#include <string_view>

namespace ps5::router
{
    enum class State
    {
        Off,            // not asked for
        Asking,
        Open,
        None,           // no router answers: UPnP is off there, or not in it
        Refused,        // it answers, and would not
        OtherDevice,    // the port goes to somebody else in the home
    };
    struct Seen
    {
        State state = State::Off;
        // The router's own address is not one of the internet's: there is
        // another router before it, or the provider shares one address out.
        bool behind = false;
        bool operator==(const Seen&) const = default;
    };

    // Whether the player wants it, as the settings have it.
    bool On();
    void SetOn(bool on);
    // This run hosts on this UDP port, from now until Close.
    void Begin(uint16_t port);
    Seen Now();
    // Closes what was opened, in two seconds or not at all.
    void Close();

    // The parts of the talk, for the test.
    struct Place { uint32_t address = 0; uint16_t port = 0; std::string path; };   // network order, host order
    // http://192.168.1.1:1234/x, whose host is an address.
    bool ReadPlace(std::string_view url, Place& out);
    // What stands in the first <name>..</name> of `xml`.
    std::string_view Inside(std::string_view xml, std::string_view name);
    // The service that maps ports in a router's description of itself: its
    // type, and where it is asked.
    bool FindService(std::string_view description, std::string& type, std::string& path);
    // An address nobody outside the home can reach (host order).
    bool Unreachable(uint32_t address);
    // Where the question to every device goes, which a test has here.
    void SetEveryone(uint32_t address, uint16_t port);
}
#endif  // MW2_PS5
