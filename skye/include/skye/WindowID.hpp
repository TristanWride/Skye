#pragma once

#include "skye/IDConfig.hpp"

#include <cstdint>

namespace skye {

/// Identifies a window opened by a window::WindowManager. NO_WINDOW is never a valid window.
using WindowID = uint32_t;

/// Stands for no window: what an event carries when it has none, and what a free slot holds.
inline constexpr WindowID NO_WINDOW = 0;

/// The first ID a window manager hands out, so that NO_WINDOW is never one.
inline constexpr WindowID FIRST_WINDOW_ID = 1;

static_assert( FIRST_WINDOW_ID > NO_WINDOW );

/// Generation bits of a window ID in debug builds.
inline constexpr unsigned WINDOW_DEBUG_GENERATION_BITS = 16;

/// In debug builds, WINDOW_DEBUG_GENERATION_BITS (16) generation bits leave 16 index bits, far more windows than any application opens, and a closed
/// window's ID stays stale through 2^16 reuses of its slot. In release builds there are no generations (see
/// ID_GENERATIONS).
inline constexpr unsigned WINDOW_GENERATION_BITS = GenerationBitsFor( WINDOW_DEBUG_GENERATION_BITS );

}
