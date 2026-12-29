// A bot asks for a gun it holds whenever its hands are empty
// (runtime/bot_weapon.h), against a small stand-in for how the game treats the
// weapon a command names: a held one is taken, one not held is left, none puts
// the one in hand away, and none with empty hands changes nothing.
#include "bot_weapon.h"

#include <cstdio>
#include <set>

namespace
{
    int g_bad = 0;
    void Check(bool ok, const char* what)
    {
        if (!ok) { std::printf("FAILED: %s\n", what); ++g_bad; }
    }

    // 1 to 9 grenades and items, 10 to 19 side arms, 20 and up guns.
    bots::WeaponKind Kind(uint32_t number)
    {
        return number >= 20 ? bots::WeaponKind::Main : number >= 10 ? bots::WeaponKind::Side : bots::WeaponKind::Other;
    }

    struct Player
    {
        std::set<uint32_t> held;
        uint32_t inHand = 0;
        std::set<uint32_t> noRounds;
        bool down = false;          // last stand
        bool blocked = false;       // on a ladder, climbing, or weapons switched off
        int32_t time = 0;
        int empty = 0, again = 0;   // lines in the log
        bots::Arms arms;

        void Spawn()
        {
            arms = {};
            held = { 3, 11, 25 };
            inHand = 25;
        }
        uint32_t Frame()
        {
            time += 50;
            const uint32_t named = arms.Name(inHand, 40, !down, [&](uint32_t n) { return held.count(n) != 0; }, Kind,
                                             [&](uint32_t n) { return noRounds.count(n) != 0; });
            const auto say = arms.Watch(inHand, time);
            empty += say == bots::Arms::Say::Empty;
            again += say == bots::Arms::Say::Again;
            if (blocked) inHand = 0;
            else if (!named || held.count(named)) inHand = named;
            return named;
        }
        void Frames(int count) { while (count--) Frame(); }
        void Take(uint32_t number)
        {
            held.erase(number);
            if (inHand == number) inHand = 0;
        }
    };
}

int main()
{
    {
        Player p; p.Spawn(); p.Frames(100);
        Check(p.inHand == 25 && !p.empty && !p.again, "a bot left alone keeps its gun, and the log is quiet");
        p.blocked = true; p.Frames(10);
        Check(p.inHand == 0 && p.Frame() == 25, "on a ladder it goes on naming its gun");
        p.blocked = false; p.Frames(2);
        Check(p.inHand == 25 && !p.empty, "off the ladder it has it, and a short climb is not in the log");
        p.blocked = true; p.Frames(200);
        Check(p.empty == 1 && !p.again, "weapons switched off for ten seconds: one line");
        p.blocked = false; p.Frames(20);
        Check(p.inHand == 25 && p.empty == 1 && p.again == 1, "switched on: its gun, and one line more");
    }
    {
        Player p; p.Spawn(); p.Frame();
        p.held.insert(5); p.inHand = 5;     // the bomb, a killstreak's item
        Check(p.Frame() == 5, "an item in hand is left there");
        p.Take(5); p.Frames(2);
        Check(p.inHand == 25, "taken away, the gun comes back");
        // Out of rounds, and the game goes to the side arm by itself.
        p.noRounds = { 25 }; p.inHand = 11; p.Frame();
        Check(p.inHand == 25, "from the side arm back to the gun it has");
        p.inHand = 0; p.arms.Ask(11); p.Frame();
        Check(p.inHand == 11, "told to take the side arm for want of rounds");
        p.Frame(); p.noRounds.clear(); p.Frames(5);
        Check(p.inHand == 25, "the gun again, and it stays once it is filled");
        p.down = true; p.inHand = 11; p.Frames(50);
        Check(p.inHand == 11, "in last stand the side arm stays");
        p.down = false; p.Frame();
        Check(p.inHand == 25, "and goes when it is over");
    }
    {
        Player p; p.Spawn(); p.Frame();
        p.Take(25); p.held.insert(31); p.Frames(2);
        Check(p.inHand == 31, "a gun swapped for another: the new one");
        p.Take(31); p.Frames(2);
        Check(p.inHand == 11, "no gun left: the side arm");
        p.Take(11); p.Frames(100);
        Check(p.inHand == 0 && p.Frame() == 0 && p.empty == 1, "grenades alone: none named, one line");
        p.held.clear(); p.Frames(100);
        Check(p.Frame() == 0 && p.empty == 1, "nothing held: none named, no more lines");
    }
    {
        // What the game tells a console to take in hand.
        Player p; p.Spawn(); p.arms.Ask(25); p.Frame();
        Check(p.inHand == 25 && !p.arms.asked, "the gun it spawned with is told and in hand already");
        p.arms.Ask(11); p.Frame();
        Check(p.inHand == 11, "a script switches to the side arm");
        p.Frames(100);
        Check(p.inHand == 11, "and it stays: a script's choice");
        p.held.erase(25); p.held.insert(31); p.inHand = 0; p.arms.Ask(31); p.Frame();
        Check(p.inHand == 31, "swapped for a gun on the ground: the new one at once");
        p.arms.Ask(38); p.Frames(100);
        Check(p.inHand == 31 && !p.arms.asked, "one it does not hold is let go of");
        p.arms.Ask(99); p.Frames(100);
        Check(p.inHand == 31, "nor one that is no weapon");
        p.held.insert(6); p.arms.Ask(6); p.Frame(); p.Take(6); p.arms.Ask(31); p.Frames(2);
        Check(p.inHand == 31, "an item, and back");
        p.blocked = true; p.arms.Ask(11); p.Frames(100); p.blocked = false; p.Frames(2);
        Check(p.inHand == 31, "told on a long ladder: a gun all the same");
        p.arms.Ask(0); p.Frames(2);
        Check(p.inHand == 31, "none is no weapon to take");
    }
    {
        // Killed with empty hands: the next life starts afresh.
        Player p; p.Spawn(); p.Frame();
        p.held.insert(30); p.inHand = 30; p.Frame();
        p.blocked = true; p.Frames(100);
        p.blocked = false; p.Spawn(); p.held.insert(30); p.Frame();
        Check(p.inHand == 25 && p.arms.gun == 25 && p.again == 0, "nothing of the last life is kept");
        p.Frames(5);
        Check(p.empty == 1 && p.again == 0, "nor said again");
        // Killed with the side arm in hand, and the last life's command, which
        // names its last main gun, read once more after the spawn.
        const auto carried = [&](uint32_t number) { if (!number || p.held.count(number)) p.inHand = number; };
        for (uint32_t gun : { 25u, 31u }) {
            p.Spawn(); carried(gun); p.Frame();
            Check(p.inHand == 25, "a command from before the spawn changes nothing");
        }
        // A new level: other numbers, and the clock starts from nothing.
        p.blocked = true; p.Frames(3); p.blocked = false;
        p.arms = {}; p.time = 0; p.held = { 12, 22 }; p.inHand = 0; p.Frames(2);
        Check(p.inHand == 22 && p.empty == 1, "a new level's gun");
    }
    {
        // A class for the next life, once in each and never the same twice.
        bots::Classes c;
        int32_t time = 5000;
        int seen[5] = {};
        int before = c.Answer(time, 7);
        for (uint32_t life = 0; life < 400; ++life) {
            c.Alive(time);
            Check(!c.Due(time) && !c.Due(time + 950) && c.Due(time + 1000), "a second into the life");
            const int now = c.Answer(time + 1000, life * 2654435761u >> 7);
            Check(now != before && now >= 0 && now < 5, "another class than the last");
            ++seen[before = now];
            c.Given(time + 3000);       // a swap, later
            Check(!c.Due(time + 60000), "once is enough");
            c.Dead();
            c.Given(time + 1000);
            Check(!c.Due(time + 60000), "a dead bot does not answer: it could come back too soon");
            time += 4000;
        }
        for (int n : seen) Check(n > 40, "every class has its turn");
        c.Alive(time); c.Answer(time + 1000, 3); c.Given(time + 1050);
        Check(!c.Due(time + 11000) && c.Due(time + 11050), "handed out at once: again, ten seconds later");
        c.Dead();
        Check(!c.Due(time + 20000), "killed before that: not any more");
    }
    std::puts(g_bad ? "FAILED" : "ok");
    return g_bad != 0;
}
