#include "skye/sdl/SDLClock.hpp"

#include <SDL3/SDL.h>

#include <cstdint>

namespace skye::sdl {

std::chrono::nanoseconds SDLClock::Now() const {
  // SDL's count starts at 0 and would need centuries to pass the signed range.
  return std::chrono::nanoseconds{ static_cast<int64_t>( SDL_GetTicksNS() ) };
}

}
