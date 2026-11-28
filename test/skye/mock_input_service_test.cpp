#include "skye/Util.hpp"
#include "skye/Vec2.hpp"
#include "skye/input/InputCodes.hpp"
#include "skye/input/InputService.hpp"
#include "skye/input/PlatformEventHandler.hpp"
#include "skye/testing/MockInputService.hpp"
#include "skye/testing/PlatformInput.hpp"
#include "skye/testing/RecordingEventHandler.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace {

using skye::Vec2;
using skye::input::CursorMode;
using skye::input::Key;
using skye::input::MouseButton;
using skye::testing::MockInputService;
using skye::testing::PlatformInput;
using skye::testing::PlatformInputType;
using skye::testing::RecordingEventHandler;

// Takes every queued event into the handler. Returns how many were taken.
int Drain( MockInputService & mock, RecordingEventHandler & handler ) {
  auto taken = 0;
  while ( mock.PollEvent( handler ) )
    ++taken;
  return taken;
}

}

TEST( MockInputServiceTest, PollEventTakesOneEventPerCall ) {
  auto mock    = MockInputService{};
  auto handler = RecordingEventHandler{};
  EXPECT_FALSE( mock.PollEvent( handler ) );

  mock.Press( Key::A, 10 );
  mock.Release( Key::A, 11 );
  EXPECT_EQ( mock.PendingEvents(), 2 );
  EXPECT_TRUE( mock.PollEvent( handler ) );
  EXPECT_EQ( handler.Events().size(), 1 );
  EXPECT_EQ( mock.PendingEvents(), 1 );
  EXPECT_TRUE( mock.PollEvent( handler ) );
  EXPECT_FALSE( mock.PollEvent( handler ) );
  EXPECT_EQ( handler.Events().size(), 2 );
  EXPECT_EQ( mock.EventsTaken(), 2 );
}

TEST( MockInputServiceTest, DeliversEachEventToItsCallback ) {
  auto mock    = MockInputService{};
  auto handler = RecordingEventHandler{};
  mock.Press( Key::A, 10 );
  mock.MoveMouse( Vec2{ 3, 4 }, 11 );
  mock.PressButton( MouseButton::Right, 12 );
  mock.MoveMouse( Vec2{ 1, -1 }, 13 );
  mock.ReleaseButton( MouseButton::Right, 14 );
  mock.Release( Key::A, 15 );
  mock.Scroll( Vec2{ 0, 2 }, 16 );
  mock.TypeText( "hi", 17 );
  mock.ResizeWindow( Vec2{ 800, 600 }, 18 );
  mock.FocusWindow( true, 19 );
  mock.RequestQuit( 20 );
  EXPECT_EQ( Drain( mock, handler ), 11 );

  const auto expected = std::vector<PlatformInput>{
    { .type = PlatformInputType::Key, .key = Key::A, .down = true, .timestamp = 10 },
    { .type = PlatformInputType::MouseMotion, .position = Vec2{ 3, 4 }, .vector = Vec2{ 3, 4 }, .timestamp = 11 },
    { .type = PlatformInputType::MouseButton, .button = MouseButton::Right, .down = true, .position = Vec2{ 3, 4 }, .timestamp = 12 },
    { .type = PlatformInputType::MouseMotion, .position = Vec2{ 4, 3 }, .vector = Vec2{ 1, -1 }, .timestamp = 13 },
    { .type = PlatformInputType::MouseButton, .button = MouseButton::Right, .down = false, .position = Vec2{ 4, 3 }, .timestamp = 14 },
    { .type = PlatformInputType::Key, .key = Key::A, .down = false, .timestamp = 15 },
    { .type = PlatformInputType::MouseWheel, .vector = Vec2{ 0, 2 }, .timestamp = 16 },
    { .type = PlatformInputType::Text, .text = "hi", .timestamp = 17 },
    { .type = PlatformInputType::WindowResized, .vector = Vec2{ 800, 600 }, .timestamp = 18 },
    { .type = PlatformInputType::WindowFocus, .down = true, .timestamp = 19 },
    { .type = PlatformInputType::Quit, .timestamp = 20 },
  };
  ASSERT_EQ( handler.Events().size(), expected.size() );
  for ( size_t i = 0; i < expected.size(); ++i )
    EXPECT_EQ( handler.Events()[i], expected[i] ) << "event " << i;
}

TEST( MockInputServiceTest, UnhandledEventsAreTakenButInvokeNothing ) {
  auto mock    = MockInputService{};
  auto handler = RecordingEventHandler{};
  mock.Queue( PlatformInput{ .type = PlatformInputType::Unhandled } );
  EXPECT_TRUE( mock.PollEvent( handler ) );
  EXPECT_TRUE( handler.Events().empty() );
  EXPECT_FALSE( mock.PollEvent( handler ) );
}

namespace {

// Queues many more events from inside OnText(), then copies the text it was given.
class TextCheckingHandler final : public skye::input::PlatformEventHandler {
private:
  MockInputService & mock_;
  std::string &      seen_;

public:
  explicit TextCheckingHandler( MockInputService & mock, std::string & seen )
    : mock_{ mock }
    , seen_{ seen } {}

  void OnKey( Key, bool, uint64_t ) override {}
  void OnMouseButton( MouseButton, bool, Vec2, uint64_t ) override {}
  void OnMouseMotion( Vec2, Vec2, uint64_t ) override {}
  void OnMouseWheel( Vec2, uint64_t ) override {}
  void OnQuit( uint64_t ) override {}
  void OnWindowResized( Vec2, uint64_t ) override {}
  void OnWindowFocus( bool, uint64_t ) override {}

  void OnText( std::string_view text, uint64_t ) override {
    for ( int i = 0; i < 64; ++i )
      mock_.TypeText( "a much longer string that cannot use the small-string buffer" );
    seen_ = text;
  }
};

}

TEST( MockInputServiceTest, TextStaysValidThroughTheCallback ) {
  auto mock    = MockInputService{};
  auto seen    = std::string{};
  auto handler = TextCheckingHandler{ mock, seen };
  mock.TypeText( "first text, also too long for the small-string buffer" );
  EXPECT_TRUE( mock.PollEvent( handler ) );
  EXPECT_EQ( seen, "first text, also too long for the small-string buffer" );
  EXPECT_EQ( mock.PendingEvents(), 64 );
}

TEST( MockInputServiceTest, DeviceStateChangesAsEventsAreTaken ) {
  auto mock    = MockInputService{};
  auto handler = RecordingEventHandler{};
  mock.TrackForPolling( Key::W );
  mock.TrackForPolling( MouseButton::Right );

  mock.Press( Key::W );
  mock.PressButton( MouseButton::Right );
  mock.MoveMouse( Vec2{ 5, 5 } );
  EXPECT_FALSE( mock.IsDown( Key::W ) );
  EXPECT_FALSE( mock.IsDown( MouseButton::Right ) );
  EXPECT_EQ( mock.MousePosition(), Vec2{} );

  EXPECT_TRUE( mock.PollEvent( handler ) );
  EXPECT_TRUE( mock.IsDown( Key::W ) );
  EXPECT_FALSE( mock.IsDown( MouseButton::Right ) );
  EXPECT_TRUE( mock.PollEvent( handler ) );
  EXPECT_TRUE( mock.IsDown( MouseButton::Right ) );
  EXPECT_TRUE( mock.PollEvent( handler ) );
  EXPECT_EQ( mock.MousePosition(), ( Vec2{ 5, 5 } ) );

  mock.Release( Key::W );
  mock.ReleaseButton( MouseButton::Right );
  std::ignore = Drain( mock, handler );
  EXPECT_FALSE( mock.IsDown( Key::W ) );
  EXPECT_FALSE( mock.IsDown( MouseButton::Right ) );
}

TEST( MockInputServiceTest, SetMousePositionMovesAtOnceWithoutAnEvent ) {
  auto mock    = MockInputService{};
  auto handler = RecordingEventHandler{};
  mock.SetMousePosition( Vec2{ 100, 50 } );
  EXPECT_EQ( mock.MousePosition(), ( Vec2{ 100, 50 } ) );
  EXPECT_FALSE( mock.PollEvent( handler ) );

  // Later motion carries on from there.
  mock.MoveMouse( Vec2{ 1, 2 } );
  std::ignore = Drain( mock, handler );
  EXPECT_EQ( mock.MousePosition(), ( Vec2{ 101, 52 } ) );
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

TEST( MockInputServiceTest, UntrackedPressesStillProduceEvents ) {
  auto mock    = MockInputService{};
  auto handler = RecordingEventHandler{};
  mock.Press( Key::Q );
  std::ignore = Drain( mock, handler );
  ASSERT_EQ( handler.Events().size(), 1 );
  EXPECT_EQ( handler.Events()[0].key, Key::Q );

  // Like a device, the mock knows a key is held even if it was pressed before being registered.
  mock.TrackForPolling( Key::Q );
  EXPECT_TRUE( mock.IsDown( Key::Q ) );
}

TEST( MockInputServiceTest, InvalidCodesAreDeliveredButHoldNothing ) {
  auto mock    = MockInputService{};
  auto handler = RecordingEventHandler{};
  mock.Press( Key::Unknown );
  mock.PressButton( static_cast<MouseButton>( 9 ) );
  EXPECT_EQ( Drain( mock, handler ), 2 );
  ASSERT_EQ( handler.Events().size(), 2 );
  EXPECT_EQ( handler.Events()[0].key, Key::Unknown );
  EXPECT_EQ( handler.Events()[1].button, static_cast<MouseButton>( 9 ) );
}

TEST( MockInputServiceTest, TrackingInvalidCodesFails ) {
  auto mock = MockInputService{};
  EXPECT_THROW( mock.TrackForPolling( Key::Unknown ), skye::util::Failure );
  EXPECT_THROW( mock.TrackForPolling( Key::Count ), skye::util::Failure );
  EXPECT_THROW( mock.TrackForPolling( static_cast<MouseButton>( 9 ) ), skye::util::Failure );
}

TEST( MockInputServiceTest, NowReturnsTheSetTime ) {
  auto mock = MockInputService{};
  EXPECT_EQ( mock.Now(), 0 );
  mock.SetTime( 500 );
  EXPECT_EQ( mock.Now(), 500 );
}
