#include "skye/Util.hpp"
#include "skye/Vec2.hpp"
#include "skye/input/InputCodes.hpp"
#include "skye/input/InputService.hpp"
#include "skye/testing/MockInputService.hpp"

#include <gtest/gtest.h>

#include <tuple>

namespace {

using skye::Vec2;
using skye::input::CursorMode;
using skye::input::InputFrame;
using skye::input::Key;
using skye::input::MouseButton;
using skye::input::RawInputEvent;
using skye::input::RawInputType;
using skye::testing::MockInputService;

}

TEST( MockInputServiceTest, TakeFrameHandsOverRecordedInput ) {
  auto mock = MockInputService{};
  mock.Press( Key::A, 10 );
  mock.PressButton( MouseButton::Right, 11 );
  mock.ReleaseButton( MouseButton::Right, 12 );
  mock.Release( Key::A, 13 );
  mock.MoveMouse( Vec2{ 3, 4 } );
  mock.MoveMouse( Vec2{ 1, -1 } );
  mock.Scroll( Vec2{ 0, 2 } );
  mock.TypeText( "hi" );
  mock.TypeText( " there" );

  auto frame = InputFrame{};
  mock.TakeFrame( frame );
  EXPECT_EQ( mock.FramesTaken(), 1 );

  ASSERT_EQ( frame.events.size(), 4 );
  EXPECT_EQ( frame.events[0].type, RawInputType::KeyDown );
  EXPECT_EQ( frame.events[0].key, Key::A );
  EXPECT_EQ( frame.events[0].timestamp, 10 );
  EXPECT_EQ( frame.events[1].type, RawInputType::MouseButtonDown );
  EXPECT_EQ( frame.events[1].button, MouseButton::Right );
  EXPECT_EQ( frame.events[2].type, RawInputType::MouseButtonUp );
  EXPECT_EQ( frame.events[3].type, RawInputType::KeyUp );
  EXPECT_EQ( frame.events[3].timestamp, 13 );
  EXPECT_EQ( frame.mouseDelta, ( Vec2{ 4, 3 } ) );
  EXPECT_EQ( frame.wheelDelta, ( Vec2{ 0, 2 } ) );
  EXPECT_EQ( frame.text, "hi there" );
  EXPECT_EQ( mock.MousePosition(), ( Vec2{ 4, 3 } ) );
}

TEST( MockInputServiceTest, EachFrameStartsEmpty ) {
  auto mock  = MockInputService{};
  auto frame = InputFrame{};
  mock.Press( Key::A );
  mock.MoveMouse( Vec2{ 1, 1 } );
  mock.TypeText( "x" );
  mock.TakeFrame( frame );

  mock.TakeFrame( frame );
  EXPECT_TRUE( frame.events.empty() );
  EXPECT_EQ( frame.mouseDelta, Vec2{} );
  EXPECT_EQ( frame.wheelDelta, Vec2{} );
  EXPECT_TRUE( frame.text.empty() );
  // The position persists across frames; only the delta is per frame.
  EXPECT_EQ( mock.MousePosition(), ( Vec2{ 1, 1 } ) );
}

TEST( MockInputServiceTest, TakeFrameReusesCapacity ) {
  auto mock  = MockInputService{};
  auto frame = InputFrame{};
  for ( int i = 0; i < 64; ++i )
    mock.Press( Key::A );
  mock.TakeFrame( frame );
  for ( int i = 0; i < 64; ++i )
    mock.Press( Key::A );
  mock.TakeFrame( frame );

  // Both buffers have now grown, so further frames of the same size swap them without allocating.
  const RawInputEvent * first = frame.events.data();
  for ( int i = 0; i < 64; ++i )
    mock.Press( Key::A );
  mock.TakeFrame( frame );
  for ( int i = 0; i < 64; ++i )
    mock.Press( Key::A );
  mock.TakeFrame( frame );
  EXPECT_EQ( frame.events.data(), first );
  EXPECT_EQ( frame.events.size(), 64 );
}

TEST( MockInputServiceTest, SetMousePositionAddsNoMotion ) {
  auto mock  = MockInputService{};
  auto frame = InputFrame{};
  mock.SetMousePosition( Vec2{ 100, 50 } );
  mock.TakeFrame( frame );
  EXPECT_EQ( mock.MousePosition(), ( Vec2{ 100, 50 } ) );
  EXPECT_EQ( frame.mouseDelta, Vec2{} );
}

TEST( MockInputServiceTest, RecordsCursorModeAndTextInput ) {
  auto mock = MockInputService{};
  EXPECT_EQ( mock.CurrentCursorMode(), CursorMode::Normal );
  EXPECT_FALSE( mock.IsTextInputActive() );

  mock.SetCursorMode( CursorMode::Relative );
  mock.StartTextInput();
  EXPECT_EQ( mock.CurrentCursorMode(), CursorMode::Relative );
  EXPECT_TRUE( mock.IsTextInputActive() );

  mock.StopTextInput();
  EXPECT_FALSE( mock.IsTextInputActive() );
}

TEST( MockInputServiceTest, PollsOnlyTrackedInputs ) {
  auto mock = MockInputService{};
  EXPECT_FALSE( mock.IsTracked( Key::W ) );
  EXPECT_THROW( std::ignore = mock.IsDown( Key::W ), skye::util::Failure );
  EXPECT_THROW( std::ignore = mock.IsDown( MouseButton::Left ), skye::util::Failure );

  mock.TrackForPolling( Key::W );
  mock.TrackForPolling( Key::W ); // Registering twice does nothing.
  mock.TrackForPolling( MouseButton::Left );
  EXPECT_TRUE( mock.IsTracked( Key::W ) );
  EXPECT_TRUE( mock.IsTracked( MouseButton::Left ) );
  EXPECT_FALSE( mock.IsTracked( Key::S ) );
  EXPECT_FALSE( mock.IsDown( Key::W ) );
  EXPECT_FALSE( mock.IsDown( MouseButton::Left ) );
  EXPECT_THROW( std::ignore = mock.IsDown( Key::S ), skye::util::Failure );
}

TEST( MockInputServiceTest, TracksHeldState ) {
  auto mock = MockInputService{};
  mock.TrackForPolling( Key::W );
  mock.TrackForPolling( MouseButton::Right );

  mock.Press( Key::W );
  mock.PressButton( MouseButton::Right );
  EXPECT_TRUE( mock.IsDown( Key::W ) );
  EXPECT_TRUE( mock.IsDown( MouseButton::Right ) );

  mock.Release( Key::W );
  mock.ReleaseButton( MouseButton::Right );
  EXPECT_FALSE( mock.IsDown( Key::W ) );
  EXPECT_FALSE( mock.IsDown( MouseButton::Right ) );
}

TEST( MockInputServiceTest, UntrackedPressesStillProduceEvents ) {
  auto mock  = MockInputService{};
  auto frame = InputFrame{};
  mock.Press( Key::Q );
  mock.TakeFrame( frame );
  ASSERT_EQ( frame.events.size(), 1 );
  EXPECT_EQ( frame.events[0].key, Key::Q );

  // Like a device, the mock knows a key is held even if it was pressed before being registered.
  mock.TrackForPolling( Key::Q );
  EXPECT_TRUE( mock.IsDown( Key::Q ) );
}

TEST( MockInputServiceTest, TrackingInvalidCodesFails ) {
  auto mock = MockInputService{};
  EXPECT_THROW( mock.TrackForPolling( Key::Unknown ), skye::util::Failure );
  EXPECT_THROW( mock.TrackForPolling( Key::Count ), skye::util::Failure );
  EXPECT_THROW( mock.TrackForPolling( static_cast<MouseButton>( 9 ) ), skye::util::Failure );
}

TEST( MockInputServiceTest, StampsFramesWithTheSetTime ) {
  auto mock  = MockInputService{};
  auto frame = InputFrame{};
  mock.TakeFrame( frame );
  EXPECT_EQ( frame.timestamp, 0 );

  mock.SetTime( 500 );
  mock.TakeFrame( frame );
  EXPECT_EQ( frame.timestamp, 500 );
}
