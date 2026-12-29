#include "../core/system.h"

System Xbox360();       // xbox360/xbox360.cpp

const std::vector<System>& Systems()
{
    static const std::vector<System> all{ Xbox360() };
    return all;
}
