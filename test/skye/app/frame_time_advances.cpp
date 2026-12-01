#include "app_test.hpp"
#include "skye/App.hpp"

#include <chrono>
#include <cstdint>
#include <memory>
#include <span>

/// @file
/// Iterate() receives a FrameTime from the real SDL clock: now never goes backwards, the frame counter counts up from 0
/// and the delta is not negative and never above the maximum.

namespace {

/// How many frames the app runs before it succeeds.
constexpr uint64_t FRAME_COUNT = 5;

/// Checks each frame's time against the previous one's.
class FrameTimeApp final : public skye::App {
private:
  skye::AppContext &       context_;
  std::chrono::nanoseconds previousNow_{ 0 };

public:
  explicit FrameTimeApp( skye::AppContext & context )
    : context_{ context } {}

  skye::AppResult Iterate( const skye::FrameTime & frame ) override {
    const bool isFirst = frame.frame == 0;
    if ( !isFirst && frame.now < previousNow_ ) return skye::app_test::Fail( "now went backwards" );
    if ( isFirst && frame.delta != std::chrono::nanoseconds::zero() ) return skye::app_test::Fail( "The first frame has a delta" );
    if ( !isFirst && frame.delta != frame.now - previousNow_ && frame.delta != skye::MAX_FRAME_DELTA )
      return skye::app_test::Fail( "delta is not the time since the previous frame" );
    if ( frame.delta < std::chrono::nanoseconds::zero() || frame.delta > skye::MAX_FRAME_DELTA ) return skye::app_test::Fail( "delta is out of range" );
    if ( frame.seconds < 0.0f ) return skye::app_test::Fail( "seconds is negative" );
    if ( context_.clock.Now() < frame.now ) return skye::app_test::Fail( "The clock is behind the frame's now" );

    previousNow_ = frame.now;
    return frame.frame + 1 < FRAME_COUNT ? skye::AppResult::Continue : skye::AppResult::Success;
  }
};

}

std::unique_ptr<skye::App> skye::CreateApp( AppContext & context, std::span<char * const> ) {
  if ( !app_test::UsesOffscreenDriver() ) return nullptr;
  return std::make_unique<FrameTimeApp>( context );
}
