// The lists of known_pipelines.h, a title each: what tools/known_pipelines.py
// wrote from the logs of runs of the title on the devices named in the list.
// Each line of a list is two program names (hashes of microcode) and six
// numbers of state, and a seventh where the runs drew it only with the sun's
// shadows on (kShadowsOnly); a list's heading says which runs it is of.
//
// Which title's list a build carries is its executable's, as CMakeLists.txt
// defines it: every title but Modern Warfare 2 is built with MW3_TITLE, and
// Ghosts with AW_TITLE as well, so a title's own name is asked first.
#include "known_pipelines.h"

#include <iterator>

namespace
{
    constexpr vk::known::Pipeline kList[] = {
// Black Ops II is built as Black Ops' variant (BO1_TITLE beside BO2_TITLE): its programs are its own and
// no list was made of them, so it has none.
        // The array's end, not a pipeline: a title without a list has it alone.
        {},
    };
}

std::span<const vk::known::Pipeline> vk::known::List() { return { kList, std::size(kList) - 1 }; }

vk::known::Title vk::known::ThisTitle()
{
    return Title::None;
}
