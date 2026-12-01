#pragma once

#include <chrono>

namespace skye {

/// A monotonic source of time, in integer nanoseconds from an arbitrary starting point that is the same for everything
/// sharing the clock. Input event timestamps and FrameTime::now are on the app clock's time base, so they can be
/// compared and subtracted directly.
class Clock {
public:
  virtual ~Clock() = default;

  /// Returns the current time. Never decreases between calls.
  [[nodiscard]] virtual std::chrono::nanoseconds Now() const = 0;
};

}
