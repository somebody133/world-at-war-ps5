#pragma once
// What a PlayStation 5 has to do for the runtime, tried on the console with the
// runtime's own code: its guest memory, its GPU watch, its faults.
#include "picture.h"

namespace checks
{
    void Run(std::vector<picture::Line>& lines);
}
