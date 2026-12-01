#pragma once

#include <chrono>
#include <cstdint>

namespace skye {

/// The longest frame delta ever reported. A frame that takes longer (a breakpoint, a window drag that stalls the loop,
/// a suspended laptop) reports this instead, so the game never takes one huge step.
inline constexpr std::chrono::nanoseconds MAX_FRAME_DELTA = std::chrono::milliseconds{ 250 };

/// The time of one frame, as App::Iterate() receives it. The runner computes it once per frame, so every system and the
/// game see the same values. All times are on the app Clock's time base. Games derive anything else from it (a fixed
/// timestep, a time scale) themselves.
struct FrameTime {
  std::chrono::nanoseconds now{};     ///< The clock, sampled once at the start of the frame.
  std::chrono::nanoseconds delta{};   ///< Since the previous frame's now; 0 on the first frame; at most MAX_FRAME_DELTA.
  float                    seconds{}; ///< delta in seconds, for maths.
  uint64_t                 frame{};   ///< 0 on the first frame, then one more for each frame.
};

/// Turns the clock's reading at the start of each frame into that frame's FrameTime. The app runner owns one and ticks
/// it once per frame; it needs no platform, so tests drive it with a mock clock.
class FrameTimer {
private:
  std::chrono::nanoseconds previous_{};
  uint64_t                 nextFrame_{ 0 };

public:
  /// Returns the next frame's time, given the clock's reading now at the start of the frame. The delta is the time
  /// since the previous call (0 on the first), clamped to [0, MAX_FRAME_DELTA]: a reading earlier than the last one counts as
  /// no time passing.
  [[nodiscard]] FrameTime Tick( std::chrono::nanoseconds now ) noexcept;
};

}
