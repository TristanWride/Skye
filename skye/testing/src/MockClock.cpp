#include "skye/testing/MockClock.hpp"

namespace skye::testing {

void MockClock::Set( std::chrono::nanoseconds now ) noexcept {
  now_ = now;
}

void MockClock::Advance( std::chrono::nanoseconds duration ) noexcept {
  now_ += duration;
}

std::chrono::nanoseconds MockClock::Now() const {
  return now_;
}

}
