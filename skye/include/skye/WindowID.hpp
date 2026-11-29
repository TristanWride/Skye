#pragma once

#include "skye/IDConfig.hpp"

#include <cstdint>

namespace skye {

// Identifies a window opened by a window::WindowManager. 0 is never a valid window.
using WindowID = uint32_t;

// In debug builds, 16 generation bits leave 16 index bits, far more windows than any application opens, and a closed
// window's ID stays stale through 2^16 reuses of its slot. In release builds there are no generations (see
// ID_GENERATIONS).
inline constexpr unsigned WINDOW_GENERATION_BITS = GenerationBitsFor( 16 );

}
