#pragma once

#include "skye/Clock.hpp"

#include <chrono>

namespace skye::sdl {

/// Clock over SDL's monotonic nanosecond timer. Its time base is the one SDL stamps events with, so SDL event
/// timestamps are on it as they are. SDL's timer needs no subsystem initialised.
class SDLClock final : public Clock {
public:
  /// Returns SDL_GetTicksNS(), the nanoseconds since SDL was initialised.
  [[nodiscard]] std::chrono::nanoseconds Now() const override;
};

}
