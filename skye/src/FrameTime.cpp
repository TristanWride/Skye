#include "skye/FrameTime.hpp"

#include <algorithm>

namespace skye {

FrameTime FrameTimer::Tick( std::chrono::nanoseconds now ) noexcept {
  const bool isFirst = nextFrame_ == 0;
  const auto delta   = isFirst ? std::chrono::nanoseconds::zero() : std::clamp( now - previous_, std::chrono::nanoseconds::zero(), MAX_FRAME_DELTA );
  previous_          = now;

  return FrameTime{
    .now     = now,
    .delta   = delta,
    .seconds = std::chrono::duration<float>( delta ).count(),
    .frame   = nextFrame_++,
  };
}

}
