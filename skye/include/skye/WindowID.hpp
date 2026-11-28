#pragma once

#include <cstdint>

namespace skye {

// Identifies a window opened by a window::WindowManager. 0 is never a valid window.
using WindowID = uint32_t;

// 16 generation bits leave 16 index bits, far more windows than any application opens. A closed window's ID stays
// stale through 2^16 reuses of its slot.
inline constexpr unsigned WINDOW_GENERATION_BITS = 16;

}
