#pragma once

#include "skye/Clock.hpp"

#include <chrono>

namespace skye::testing {

/// Clock that tests set and advance by hand, so time passes only when the test says so. Starts at 0.
class MockClock final : public Clock {
private:
  std::chrono::nanoseconds now_{ 0 };

public:
  /// Sets the time Now() returns. Tests keep it monotonic themselves.
  void Set( std::chrono::nanoseconds now ) noexcept;

  /// Moves the time forward by duration.
  void Advance( std::chrono::nanoseconds duration ) noexcept;

  /// Returns the time from Set() and Advance().
  [[nodiscard]] std::chrono::nanoseconds Now() const override;
};

}
