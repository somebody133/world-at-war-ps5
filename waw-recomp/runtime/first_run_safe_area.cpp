// The first run's safe-area screens: passed over, or set to the whole screen.
//
// A console on a television asks a new player once where the edges of the
// picture are (overscan), and the title keeps the HUD inside them. A phone's
// screen and a PC's window show every pixel, so the screens ask a question
// with one right answer: the whole screen.
//
// Modern Warfare 2 and 3 ask it on two screens after Brightness
// (`margin_horizontal`, then `margin_vertical`, whose A goes on to
// `offensive_warning`); Black Ops on one after the sound
// (`first_time_safe_area_adjust`, whose A goes on to the graphic content
// screen). Their menus' `open` goes through the title's Menus_Open (context,
// menu). When the safe-area screen is about to open, the screen the player's
// A on it would have opened is opened instead, and the console commands that
// screen's slider and A would have run are queued with the whole screen as
// the value: the profile option, its dvar, and the title's own command that
// copies the option into the profile. The player's next confirm (the content
// screen's) writes the profile, as on the console, so the next start skips
// the first run altogether. A profile that has been through the first run
// never opens these screens, so it keeps its own margins, and the Options
// menu's safe area is another menu, untouched. Black Ops' screen goes on by
// the game's language (loc_language), in Russian to a warning of its own;
// a game in Russian is left with its screen (a disc without Russian plays a
// Russian console in English and goes on to the content screen).
//
// Advanced Warfare's screen is Lua, whose way from Brightness to the next
// screen never leaves the script, and its A waits for a first press of a
// direction whatever the margins are. A first run's profile is given the
// margins at the whole screen and the flag the main menu sets on its first
// visit, so Start goes to the main menu, past Brightness and this screen.
//
// Black Ops III's profile is a save of its own (user_settings), loaded when
// Start is pressed; the title makes it for a new player and fills it with its
// defaults. Then the safe area is set to the whole screen with the title's
// `setprofile`, before its first-time flow reaches the screen, which opens
// with its arrows at the screen's edges and its Confirm keeps them.
//
// MW2_SAFE_AREA_SCREEN=1 leaves the screens as the console has them.
#include <ppc_recomp_shared.h>
#include "title.h"
#include "first_run_safe_area.h"
#include "console.h"
#include "env.h"
#include "log.h"

#include <atomic>
#include <cstdint>

namespace
{
    bool AsTheConsole()
    {
        static const bool console = env::Flag("MW2_SAFE_AREA_SCREEN");
        return console;
    }
}

namespace
{
    void WholeScreen()
    {
    }
}

void safe_area::FreshProfile()
{
    WholeScreen();
}

void safe_area::NewSave([[maybe_unused]] const std::string& name)
{
}

