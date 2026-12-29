#pragma once
#include <cstdint>

// The weapon a bot names in its command (bots.cpp, Think).
//
// The game puts a player's weapon away by itself: on a ladder, for some climbs,
// when a script switches weapons off or takes the one in hand, and perhaps when
// a gun is swapped for one on the ground. The player's console then names a
// weapon again and gets it back. A command that names none while none is in hand
// changes nothing, for ever, so a bot that only repeats what it has in hand
// stays without a gun until its next life. This names one the bot holds.
//
// A script that wants another weapon in hand, and the game after a swap, only
// tell the player's console, which then names it. No console is behind a bot,
// so what it is told is remembered here and named for it.
namespace bots
{
    enum class WeaponKind { Other, Main, Side };    // Other: grenades, items used once, second modes

    struct Arms
    {
        uint32_t gun = 0;           // the last main weapon this life
        int32_t emptySince = -1;    // since when its hands are empty, -1 while they are not
        bool told = false;          // the log has a line about it
        uint32_t asked = 0;         // the one the game told it to take, 0 for none
        int patience = 0;           // frames it goes on naming that one
        uint32_t script = 0;        // the last one it was told, which a side arm in hand may be for a reason

        void Ask(uint32_t number)
        {
            asked = script = number;
            patience = 60;          // three seconds: a change takes one or two
        }

        // The main gun it has: the last one it used, else the first, else 0.
        template <class Holds, class Kind>
        uint32_t MainHeld(uint32_t last, Holds&& holds, Kind&& kind) const
        {
            if (gun && holds(gun)) return gun;
            for (uint32_t number = 1; number <= last; ++number)
                if (kind(number) == WeaponKind::Main && holds(number)) return number;
            return 0;
        }

        // Which weapon to name, 0 only when it holds nothing it could.
        //   inHand            the player state's weapon
        //   last              the highest weapon number
        //   upright           it moves as players do: not in last stand
        //   holds(number)     whether the player has it
        //   kind(number)      what it is
        //   empty(number)     whether there is no round for it, loaded or not
        template <class Holds, class Kind, class Empty>
        uint32_t Name(uint32_t inHand, uint32_t last, bool upright, Holds&& holds, Kind&& kind, Empty&& empty)
        {
            const WeaponKind is = inHand ? kind(inHand) : WeaponKind::Other;
            if (is == WeaponKind::Main) gun = inHand;
            if (asked == inHand || patience <= 0) asked = 0;
            else --patience;
            if (asked && asked <= last && holds(asked)) return asked;

            // The game goes to the side arm when a gun is empty, and a player goes
            // back. One a script put there stays, unless it was for want of rounds.
            if (is == WeaponKind::Side && upright) {
                const uint32_t main = MainHeld(last, holds, kind);
                if (main && (script != inHand || empty(main))) { script = 0; return main; }
            }
            if (inHand) return inHand;
            if (const uint32_t main = MainHeld(last, holds, kind)) return main;
            for (uint32_t number = 1; number <= last; ++number)
                if (kind(number) == WeaponKind::Side && holds(number)) return number;
            return 0;
        }

        enum class Say { Nothing, Empty, Again };
        // What the log is to be told: once when the hands have been empty for a
        // second, once when they are not any more.
        Say Watch(uint32_t inHand, int32_t time)
        {
            if (inHand) {
                const bool again = told;
                emptySince = -1;
                told = false;
                return again ? Say::Again : Say::Nothing;
            }
            if (emptySince < 0) emptySince = time;
            if (told || time - emptySince < 1000) return Say::Nothing;
            told = true;
            return Say::Empty;
        }
    };

    // A new class for every life. The scripts keep an answer to the class menu for
    // the next spawn when the player is alive, so a bot answers once in each life,
    // soon after it starts. Only before the fighting do they hand the new guns out
    // at once instead: then it answers again later, for the next life.
    struct Classes
    {
        static constexpr int kCount = 5;
        static constexpr int32_t kAfter = 1000, kAgain = 10000, kAtOnce = 300;     // ms
        int last = -1;              // the one it answered last
        int32_t due = -1;           // when to answer next, -1 for not in this life
        int32_t answered = -1;

        void Alive(int32_t time) { due = time + kAfter; answered = -1; }
        void Dead() { due = answered = -1; }
        // A weapon was put in its hands by a script.
        void Given(int32_t time)
        {
            if (answered >= 0 && time - answered <= kAtOnce) { due = time + kAgain; answered = -1; }
        }
        bool Due(int32_t time) const { return due >= 0 && time >= due; }
        // The class to answer, any but the last; `random` is any number.
        int Answer(int32_t time, uint32_t random)
        {
            due = -1;
            answered = time;
            if (last < 0) return last = int(random % kCount);
            return last = int((uint32_t(last) + 1 + random % (kCount - 1)) % kCount);
        }
    };
}
