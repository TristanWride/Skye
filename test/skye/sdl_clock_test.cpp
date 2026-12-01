#include "skye/sdl/SDLClock.hpp"

#include <gtest/gtest.h>

#include <chrono>

namespace {

/// How many times the clock is read to check that it never goes backwards.
constexpr int READ_COUNT = 1000;

}

TEST( SDLClockTest, NeverGoesBackwards ) {
  const auto clock    = skye::sdl::SDLClock{};
  auto       previous = clock.Now();
  for ( int i = 0; i < READ_COUNT; ++i ) {
    const auto now = clock.Now();
    EXPECT_GE( now, previous );
    previous = now;
  }
}

TEST( SDLClockTest, IsNotNegative ) {
  EXPECT_GE( skye::sdl::SDLClock{}.Now(), std::chrono::nanoseconds::zero() );
}
