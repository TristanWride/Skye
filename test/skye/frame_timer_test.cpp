#include "skye/FrameTime.hpp"
#include "skye/testing/MockClock.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>

namespace {

using skye::FrameTime;
using skye::FrameTimer;
using skye::MAX_FRAME_DELTA;
using skye::testing::MockClock;
using namespace std::chrono_literals;

/// A frame rate that is nowhere near the clamp, as 60 frames a second is.
constexpr auto TYPICAL_FRAME = 16'666'667ns;

/// The time a tick of ordinary frames starts from, so the first reading is not zero.
constexpr auto START_TIME = 10s;

/// How many frames the counter test runs.
constexpr uint64_t FRAME_COUNT = 100;

/// Tolerance for converting a delta to float seconds.
constexpr float SECONDS_TOLERANCE = 1e-6f;

class FrameTimerTest : public testing::Test {
protected:
  FrameTimer timer;
  MockClock  clock;

  FrameTime Tick() { return timer.Tick( clock.Now() ); }
};

}

TEST_F( FrameTimerTest, TheFirstFrameHasNoDelta ) {
  clock.Set( START_TIME );
  const FrameTime frame = Tick();
  EXPECT_EQ( frame.frame, 0u );
  EXPECT_EQ( frame.now, START_TIME );
  EXPECT_EQ( frame.delta, 0ns );
  EXPECT_EQ( frame.seconds, 0.0f );
}

TEST_F( FrameTimerTest, DeltaIsTheTimeSinceThePreviousFrame ) {
  clock.Set( START_TIME );
  ASSERT_EQ( Tick().frame, 0u ); // The first frame, which only sets the starting point.

  clock.Advance( TYPICAL_FRAME );
  const FrameTime frame = Tick();
  EXPECT_EQ( frame.now, START_TIME + TYPICAL_FRAME );
  EXPECT_EQ( frame.delta, TYPICAL_FRAME );
  EXPECT_NEAR( frame.seconds, 1.0f / 60.0f, SECONDS_TOLERANCE );

  // The next delta is measured from this frame, not the first.
  clock.Advance( 5ms );
  EXPECT_EQ( Tick().delta, 5ms );
}

TEST_F( FrameTimerTest, SecondsAreTheDeltaInSeconds ) {
  ASSERT_EQ( Tick().frame, 0u ); // The first frame, which only sets the starting point.
  clock.Advance( 200ms );
  EXPECT_NEAR( Tick().seconds, 0.2f, SECONDS_TOLERANCE );
}

TEST_F( FrameTimerTest, DeltaIsClampedToTheMaximum ) {
  ASSERT_EQ( Tick().frame, 0u ); // The first frame, which only sets the starting point.

  clock.Advance( MAX_FRAME_DELTA );
  EXPECT_EQ( Tick().delta, MAX_FRAME_DELTA ); // Exactly the maximum is kept.

  clock.Advance( MAX_FRAME_DELTA + 1ns );
  FrameTime frame = Tick();
  EXPECT_EQ( frame.delta, MAX_FRAME_DELTA );
  EXPECT_NEAR( frame.seconds, std::chrono::duration<float>( MAX_FRAME_DELTA ).count(), SECONDS_TOLERANCE );
  EXPECT_EQ( frame.now, MAX_FRAME_DELTA * 2 + 1ns ); // now itself is never clamped.

  clock.Advance( 1h );
  EXPECT_EQ( Tick().delta, MAX_FRAME_DELTA );

  // Time that passes normally afterwards is reported as it is.
  clock.Advance( TYPICAL_FRAME );
  EXPECT_EQ( Tick().delta, TYPICAL_FRAME );
}

TEST_F( FrameTimerTest, ABackwardsReadingCountsAsNoTime ) {
  clock.Set( START_TIME );
  ASSERT_EQ( Tick().frame, 0u ); // The first frame, which only sets the starting point.
  clock.Set( START_TIME - 1ms );
  const FrameTime frame = Tick();
  EXPECT_EQ( frame.delta, 0ns );
  EXPECT_EQ( frame.now, START_TIME - 1ms );
}

TEST_F( FrameTimerTest, TheFrameCounterIncrements ) {
  for ( uint64_t expected = 0; expected < FRAME_COUNT; ++expected ) {
    EXPECT_EQ( Tick().frame, expected );
    clock.Advance( TYPICAL_FRAME );
  }
}
