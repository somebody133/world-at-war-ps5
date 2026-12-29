#pragma once
// What the builder shows and what the buttons do: find the player's image of
// their game (only the right one is offered), or let them point at it, build, say how it went. No console call in it, so it runs
// and is tested on a PC (tests/screens_test.cpp).
#include "pen.h"

#include "../core/recipe.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct Places
{
    std::string title;                  // the title's folder: /app0
    std::string kit;                    // the kit in it
    std::vector<std::string> search;    // where an image may be
    int jobs = 0;                       // compiles at a time; 0 is one for each processor
    std::string shown = {};             // the title's folder as the player knows it: /data/homebrew/PPSA...; empty is `title`
};

class Screens
{
public:
    enum class Page { Notice, Looking, Choose, Browse, Checking, Building, Stopping, Done, Failed };
    // XINPUT_GAMEPAD's bits, as runtime/ps5/input.cpp gives them.
    enum Button : uint16_t { Up = 0x0001, Down = 0x0002, Cross = 0x1000, Circle = 0x2000, Square = 0x4000, Triangle = 0x8000 };

    explicit Screens(Places places);
    ~Screens();
    // One frame: the buttons down now. False when the player is finished.
    bool Update(uint16_t buttons);
    void Draw(Pen& pen);
    Page Current() const { return page; }
    // Whether the player asked for the game when Update said false.
    bool Play() const { return play; }

private:
    struct Shared;      // with the thread at work, if there is one
    struct Image { std::string path; uint64_t size; };
    struct Entry { std::string path, name; bool folder; };

    Places places;
    Page page = Page::Notice;
    std::vector<Image> images;      // only those that are the right game
    std::string others;             // the images that were found and are not: which, and what is wrong with the first
    size_t chosen = 0;
    std::vector<std::string> drives;    // of the places searched, those that are there
    std::string folder;                 // the one the player looks in; empty is the list of drives
    std::vector<Entry> entries;         // what is in it
    size_t entry = 0;
    std::string taken;                  // the image to build from
    std::string error;
    Recipe recipe;
    uint16_t before = 0xFFFF;      // what is held as the title starts is no press
    bool play = false;
    std::shared_ptr<Shared> shared;
    std::thread work;

    void Look();
    void Open(const std::string& next);
    void Leave();
    void Check(const std::string& image);
    void Build();
    void Join();
    std::string Placed() const;
    std::string Where(const std::string& path) const;
    std::string Told(std::string text) const;
};
