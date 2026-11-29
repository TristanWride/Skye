#include "skye/testing/MockClock.hpp"

#include <gtest/gtest.h>

#include <chrono>

namespace {

using skye::testing::MockClock;
using namespace std::chrono_literals;

}

TEST( MockClockTest, StartsAtZero ) {
  EXPECT_EQ( MockClock{}.Now(), 0ns );
}

TEST( MockClockTest, SetChangesTheTime ) {
  auto clock = MockClock{};
  clock.Set( 500ns );
  EXPECT_EQ( clock.Now(), 500ns );
  clock.Set( 2s );
  EXPECT_EQ( clock.Now(), 2'000'000'000ns );
}

TEST( MockClockTest, AdvanceAddsToTheTime ) {
  auto clock = MockClock{};
  clock.Advance( 10ms );
  clock.Advance( 5ms );
  EXPECT_EQ( clock.Now(), 15ms );
}

TEST( MockClockTest, CanBeUsedThroughTheClockInterface ) {
  auto                mock  = MockClock{};
  const skye::Clock & clock = mock;
  mock.Advance( 1ns );
  EXPECT_EQ( clock.Now(), 1ns );
}
