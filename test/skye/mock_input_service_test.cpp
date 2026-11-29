#include "skye/IDConfig.hpp"
#include "skye/Util.hpp"
#include "skye/WindowID.hpp"
#include "skye/input/InputCodes.hpp"
#include "skye/input/InputService.hpp"
#include "skye/input/PlatformEventHandler.hpp"
#include "skye/testing/ExpectFailure.hpp"
#include "skye/testing/MockInputService.hpp"
#include "skye/testing/MockWindowManager.hpp"
#include "skye/testing/PlatformInput.hpp"
#include "skye/testing/RecordingEventHandler.hpp"
#include "skye/window/WindowManager.hpp"

#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace std::chrono_literals;

using skye::WindowID;
using skye::input::CursorMode;
using skye::input::Key;
using skye::input::MouseButton;
using skye::testing::MockInputService;
using skye::testing::MockWindowManager;
using skye::testing::PlatformInput;
using skye::testing::PlatformInputType;
using skye::testing::RecordingEventHandler;
using skye::util::Failure;
using skye::window::WindowDesc;

class MockInputServiceTest : public ::testing::Test {
protected:
  MockWindowManager     windows;
  MockInputService      mock{ windows };
  RecordingEventHandler handler;
};

}

TEST_F( MockInputServiceTest, HandleEventInvokesTheCallbackBeforeReturning ) {
  mock.HandleEvent( PlatformInput{ .type = PlatformInputType::Key, .key = Key::A, .down = true, .window = 3, .timestamp = 10ns }, handler );
  ASSERT_EQ( handler.Events().size(), 1 );
  EXPECT_EQ( handler.Events()[0], ( PlatformInput{ .type = PlatformInputType::Key, .key = Key::A, .down = true, .window = 3, .timestamp = 10ns } ) );

  mock.Release( handler, Key::A, 11ns );
  EXPECT_EQ( handler.Events().size(), 2 );
}

TEST_F( MockInputServiceTest, DeliversEachEventToItsCallback ) {
  mock.Press( handler, Key::A, 10ns, 1 );
  mock.MoveMouse( handler, std::array<float, 2>{ 3, 4 }, 11ns, 2 );
  mock.PressButton( handler, MouseButton::Right, 12ns, 2 );
  mock.MoveMouse( handler, std::array<float, 2>{ 1, -1 }, 13ns );
  mock.ReleaseButton( handler, MouseButton::Right, 14ns );
  mock.Release( handler, Key::A, 15ns );
  mock.Scroll( handler, std::array<float, 2>{ 0, 2 }, 16ns, 3 );
  mock.TypeText( handler, "hi", 17ns, 4 );
  mock.ResizeWindow( handler, std::array<float, 2>{ 800, 600 }, 18ns, 5 );
  mock.FocusWindow( handler, true, 19ns, 6 );
  mock.RequestQuit( handler, 20ns );
  mock.RequestWindowClose( handler, 7, 21ns );

  const auto expected = std::vector<PlatformInput>{
    { .type = PlatformInputType::Key, .key = Key::A, .down = true, .window = 1, .timestamp = 10ns },
    { .type = PlatformInputType::MouseMotion, .position = std::array<float, 2>{ 3, 4 }, .vector = std::array<float, 2>{ 3, 4 }, .window = 2, .timestamp = 11ns },
    { .type = PlatformInputType::MouseButton, .button = MouseButton::Right, .down = true, .position = std::array<float, 2>{ 3, 4 }, .window = 2, .timestamp = 12ns },
    { .type = PlatformInputType::MouseMotion, .position = std::array<float, 2>{ 4, 3 }, .vector = std::array<float, 2>{ 1, -1 }, .timestamp = 13ns },
    { .type = PlatformInputType::MouseButton, .button = MouseButton::Right, .down = false, .position = std::array<float, 2>{ 4, 3 }, .timestamp = 14ns },
    { .type = PlatformInputType::Key, .key = Key::A, .down = false, .timestamp = 15ns },
    { .type = PlatformInputType::MouseWheel, .vector = std::array<float, 2>{ 0, 2 }, .window = 3, .timestamp = 16ns },
    { .type = PlatformInputType::Text, .text = "hi", .window = 4, .timestamp = 17ns },
    { .type = PlatformInputType::WindowResized, .vector = std::array<float, 2>{ 800, 600 }, .window = 5, .timestamp = 18ns },
    { .type = PlatformInputType::WindowFocus, .down = true, .window = 6, .timestamp = 19ns },
    { .type = PlatformInputType::Quit, .timestamp = 20ns },
    { .type = PlatformInputType::WindowCloseRequested, .window = 7, .timestamp = 21ns },
  };
  ASSERT_EQ( handler.Events().size(), expected.size() );
  for ( size_t i = 0; i < expected.size(); ++i )
    EXPECT_EQ( handler.Events()[i], expected[i] ) << "event " << i;
}

TEST_F( MockInputServiceTest, UnhandledEventsInvokeNothing ) {
  mock.HandleEvent( PlatformInput{ .type = PlatformInputType::Unhandled }, handler );
  EXPECT_TRUE( handler.Events().empty() );
}

namespace {

// Handles many more events from inside OnText(), then copies the text it was given.
class TextCheckingHandler final : public skye::input::PlatformEventHandler {
private:
  MockInputService &      mock_;
  RecordingEventHandler & nested_;
  std::string &           seen_;

public:
  explicit TextCheckingHandler( MockInputService & mock, RecordingEventHandler & nested, std::string & seen )
    : mock_{ mock }
    , nested_{ nested }
    , seen_{ seen } {}

  void OnKey( WindowID, Key, bool, std::chrono::nanoseconds ) override {}
  void OnMouseButton( WindowID, MouseButton, bool, std::array<float, 2>, std::chrono::nanoseconds ) override {}
  void OnMouseMotion( WindowID, std::array<float, 2>, std::array<float, 2>, std::chrono::nanoseconds ) override {}
  void OnMouseWheel( WindowID, std::array<float, 2>, std::chrono::nanoseconds ) override {}
  void OnQuit( std::chrono::nanoseconds ) override {}
  void OnWindowCloseRequested( WindowID, std::chrono::nanoseconds ) override {}
  void OnWindowResized( WindowID, std::array<float, 2>, std::chrono::nanoseconds ) override {}
  void OnWindowFocus( WindowID, bool, std::chrono::nanoseconds ) override {}

  void OnText( WindowID, std::string_view text, std::chrono::nanoseconds ) override {
    for ( int i = 0; i < 64; ++i )
      mock_.TypeText( nested_, "a much longer string that cannot use the small-string buffer" );
    seen_ = text;
  }
};

}

TEST_F( MockInputServiceTest, TextStaysValidThroughTheCallback ) {
  auto seen     = std::string{};
  auto checking = TextCheckingHandler{ mock, handler, seen };
  mock.TypeText( checking, "first text, also too long for the small-string buffer" );
  EXPECT_EQ( seen, "first text, also too long for the small-string buffer" );
  EXPECT_EQ( handler.Events().size(), 64 );
}

namespace {

// Records whether the mock reported the key held when OnKey() ran.
class HeldCheckingHandler final : public skye::input::PlatformEventHandler {
private:
  MockInputService &  mock_;
  std::vector<bool> & held_;

public:
  explicit HeldCheckingHandler( MockInputService & mock, std::vector<bool> & held )
    : mock_{ mock }
    , held_{ held } {}

  void OnKey( WindowID, Key key, bool, std::chrono::nanoseconds ) override { held_.push_back( mock_.IsDown( key ) ); }
  void OnMouseButton( WindowID, MouseButton button, bool, std::array<float, 2>, std::chrono::nanoseconds ) override { held_.push_back( mock_.IsDown( button ) ); }
  void OnMouseMotion( WindowID, std::array<float, 2>, std::array<float, 2>, std::chrono::nanoseconds ) override {}
  void OnMouseWheel( WindowID, std::array<float, 2>, std::chrono::nanoseconds ) override {}
  void OnText( WindowID, std::string_view, std::chrono::nanoseconds ) override {}
  void OnQuit( std::chrono::nanoseconds ) override {}
  void OnWindowCloseRequested( WindowID, std::chrono::nanoseconds ) override {}
  void OnWindowResized( WindowID, std::array<float, 2>, std::chrono::nanoseconds ) override {}
  void OnWindowFocus( WindowID, bool, std::chrono::nanoseconds ) override {}
};

}

TEST_F( MockInputServiceTest, DeviceStateChangesBeforeTheCallback ) {
  mock.TrackForPolling( Key::W );
  mock.TrackForPolling( MouseButton::Right );
  auto held     = std::vector<bool>{};
  auto checking = HeldCheckingHandler{ mock, held };

  mock.Press( checking, Key::W );
  mock.PressButton( checking, MouseButton::Right );
  mock.Release( checking, Key::W );
  mock.ReleaseButton( checking, MouseButton::Right );
  EXPECT_EQ( held, ( std::vector<bool>{ true, true, false, false } ) );
}

TEST_F( MockInputServiceTest, DeviceStateChangesAsEventsAreHandled ) {
  mock.TrackForPolling( Key::W );
  mock.TrackForPolling( MouseButton::Right );

  mock.Press( handler, Key::W );
  EXPECT_TRUE( mock.IsDown( Key::W ) );
  EXPECT_FALSE( mock.IsDown( MouseButton::Right ) );
  mock.PressButton( handler, MouseButton::Right );
  EXPECT_TRUE( mock.IsDown( MouseButton::Right ) );
  mock.MoveMouse( handler, std::array<float, 2>{ 5, 5 } );
  EXPECT_EQ( mock.MousePosition(), ( std::array<float, 2>{ 5, 5 } ) );

  mock.Release( handler, Key::W );
  mock.ReleaseButton( handler, MouseButton::Right );
  EXPECT_FALSE( mock.IsDown( Key::W ) );
  EXPECT_FALSE( mock.IsDown( MouseButton::Right ) );

  // HandleEvent() moves the mouse to a motion's position, whatever its vector.
  mock.HandleEvent( PlatformInput{ .type = PlatformInputType::MouseMotion, .position = std::array<float, 2>{ 40, 2 } }, handler );
  EXPECT_EQ( mock.MousePosition(), ( std::array<float, 2>{ 40, 2 } ) );
}

TEST_F( MockInputServiceTest, SetMousePositionMovesAtOnceWithoutAnEvent ) {
  mock.SetMousePosition( std::array<float, 2>{ 100, 50 } );
  EXPECT_EQ( mock.MousePosition(), ( std::array<float, 2>{ 100, 50 } ) );
  EXPECT_TRUE( handler.Events().empty() );

  // Later motion carries on from there.
  mock.MoveMouse( handler, std::array<float, 2>{ 1, 2 } );
  EXPECT_EQ( mock.MousePosition(), ( std::array<float, 2>{ 101, 52 } ) );
}

TEST_F( MockInputServiceTest, MouseFocusWindowIsSettable ) {
  EXPECT_EQ( mock.MouseFocusWindow(), 0u );
  const WindowID window = windows.OpenWindow( WindowDesc{} );
  mock.SetMouseFocusWindow( window );
  EXPECT_EQ( mock.MouseFocusWindow(), window );

  // Motion does not move the focus: only SetMouseFocusWindow() does.
  mock.MoveMouse( handler, std::array<float, 2>{ 1, 1 }, 0ns, 99 );
  EXPECT_EQ( mock.MouseFocusWindow(), window );
  mock.SetMouseFocusWindow( 0 );
  EXPECT_EQ( mock.MouseFocusWindow(), 0u );
}

TEST_F( MockInputServiceTest, RecordsCursorModeAndTextInputPerWindow ) {
  const WindowID first  = windows.OpenWindow( WindowDesc{} );
  const WindowID second = windows.OpenWindow( WindowDesc{} );
  EXPECT_EQ( mock.CurrentCursorMode( first ), CursorMode::Normal );
  EXPECT_FALSE( mock.IsTextInputActive( first ) );

  mock.SetCursorMode( first, CursorMode::Relative );
  mock.SetCursorMode( second, CursorMode::Hidden );
  mock.StartTextInput( first );
  EXPECT_EQ( mock.CurrentCursorMode( first ), CursorMode::Relative );
  EXPECT_EQ( mock.CurrentCursorMode( second ), CursorMode::Hidden );
  EXPECT_TRUE( mock.IsTextInputActive( first ) );
  EXPECT_FALSE( mock.IsTextInputActive( second ) );

  mock.StopTextInput( first );
  EXPECT_FALSE( mock.IsTextInputActive( first ) );
}

TEST_F( MockInputServiceTest, AReopenedWindowStartsWithTheDefaults ) {
  if constexpr ( !skye::ID_GENERATIONS )
    GTEST_SKIP() << "Stale IDs are only detected when ID generations are enabled.";

  const WindowID first = windows.OpenWindow( WindowDesc{} );
  mock.SetCursorMode( first, CursorMode::Relative );
  mock.StartTextInput( first );
  windows.CloseWindow( first );

  // The slot is reused under a new ID, which has the defaults.
  const WindowID second = windows.OpenWindow( WindowDesc{} );
  ASSERT_NE( second, first );
  EXPECT_EQ( mock.CurrentCursorMode( second ), CursorMode::Normal );
  EXPECT_FALSE( mock.IsTextInputActive( second ) );
}

TEST_F( MockInputServiceTest, CursorModeAndTextInputFailForWindowsThatAreNotOpen ) {
  const WindowID closed = windows.OpenWindow( WindowDesc{} );
  windows.CloseWindow( closed );
  for ( const WindowID window : { WindowID{ 0 }, closed, WindowID{ 12345 } } ) {
    EXPECT_THROW( mock.SetCursorMode( window, CursorMode::Hidden ), Failure );
    EXPECT_FAILURE( mock.CurrentCursorMode( window ) );
    EXPECT_THROW( mock.StartTextInput( window ), Failure );
    EXPECT_THROW( mock.StopTextInput( window ), Failure );
    EXPECT_FAILURE( mock.IsTextInputActive( window ) );
  }

  const WindowID open = windows.OpenWindow( WindowDesc{} );
  EXPECT_THROW( mock.SetCursorMode( open, static_cast<CursorMode>( 7 ) ), Failure );
}

TEST_F( MockInputServiceTest, PollsOnlyTrackedInputs ) {
  EXPECT_FALSE( mock.IsTracked( Key::W ) );
  EXPECT_FAILURE( mock.IsDown( Key::W ) );
  EXPECT_FAILURE( mock.IsDown( MouseButton::Left ) );

  mock.TrackForPolling( Key::W );
  mock.TrackForPolling( Key::W ); // Registering twice does nothing.
  mock.TrackForPolling( MouseButton::Left );
  EXPECT_TRUE( mock.IsTracked( Key::W ) );
  EXPECT_TRUE( mock.IsTracked( MouseButton::Left ) );
  EXPECT_FALSE( mock.IsTracked( Key::S ) );
  EXPECT_FALSE( mock.IsDown( Key::W ) );
  EXPECT_FALSE( mock.IsDown( MouseButton::Left ) );
  EXPECT_FAILURE( mock.IsDown( Key::S ) );
}

TEST_F( MockInputServiceTest, UntrackedPressesStillProduceEvents ) {
  mock.Press( handler, Key::Q );
  ASSERT_EQ( handler.Events().size(), 1 );
  EXPECT_EQ( handler.Events()[0].key, Key::Q );

  // Like a device, the mock knows a key is held even if it was pressed before being registered.
  mock.TrackForPolling( Key::Q );
  EXPECT_TRUE( mock.IsDown( Key::Q ) );
}

TEST_F( MockInputServiceTest, InvalidCodesAreDeliveredButHoldNothing ) {
  mock.Press( handler, Key::Unknown );
  mock.PressButton( handler, static_cast<MouseButton>( 9 ) );
  ASSERT_EQ( handler.Events().size(), 2 );
  EXPECT_EQ( handler.Events()[0].key, Key::Unknown );
  EXPECT_EQ( handler.Events()[1].button, static_cast<MouseButton>( 9 ) );
}

TEST_F( MockInputServiceTest, TrackingInvalidCodesFails ) {
  EXPECT_THROW( mock.TrackForPolling( Key::Unknown ), Failure );
  EXPECT_THROW( mock.TrackForPolling( Key::Count ), Failure );
  EXPECT_THROW( mock.TrackForPolling( static_cast<MouseButton>( 9 ) ), Failure );
}
