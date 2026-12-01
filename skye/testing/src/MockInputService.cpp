#include "skye/testing/MockInputService.hpp"

#include "skye/Util.hpp"

#include <string>

namespace skye::testing {

using input::CursorMode;
using input::Key;
using input::MouseButton;
using input::PlatformEventHandler;

namespace {

/// Returns whether the key can be held (Unknown and out-of-range values cannot).
[[nodiscard]] bool IsValid( Key key ) noexcept {
  return key != Key::Unknown && static_cast<size_t>( key ) < input::KEY_COUNT;
}

/// Returns whether the button is in range.
[[nodiscard]] bool IsValid( MouseButton button ) noexcept {
  return static_cast<size_t>( button ) < input::MOUSE_BUTTON_COUNT;
}

/// Invokes the callback the event stands for, if any.
void Deliver( const PlatformInput & event, PlatformEventHandler & handler ) {
  switch ( event.type ) {
    case PlatformInputType::Key:
      handler.OnKey( event.window, event.key, event.down, event.timestamp );
      break;

    case PlatformInputType::MouseButton:
      handler.OnMouseButton( event.window, event.button, event.down, event.position, event.timestamp );
      break;

    case PlatformInputType::MouseMotion:
      handler.OnMouseMotion( event.window, event.position, event.vector, event.timestamp );
      break;

    case PlatformInputType::MouseWheel:
      handler.OnMouseWheel( event.window, event.vector, event.timestamp );
      break;

    case PlatformInputType::Text:
      handler.OnText( event.window, event.text, event.timestamp );
      break;

    case PlatformInputType::Quit:
      handler.OnQuit( event.timestamp );
      break;

    case PlatformInputType::WindowCloseRequested:
      handler.OnWindowCloseRequested( event.window, event.timestamp );
      break;

    case PlatformInputType::WindowResized:
      handler.OnWindowResized( event.window, event.vector, event.timestamp );
      break;

    case PlatformInputType::WindowFocus:
      handler.OnWindowFocus( event.window, event.down, event.timestamp );
      break;

    case PlatformInputType::Unhandled:
      break;
  }
}

}

MockInputService::MockInputService( window::WindowManager & windows )
  : windows_{ windows } {}

void MockInputService::HandleEvent( const PlatformInput & event, PlatformEventHandler & handler ) {
  Apply( event );
  Deliver( event, handler );
}

void MockInputService::Press( PlatformEventHandler & handler, Key key, std::chrono::nanoseconds timestamp, WindowID window ) {
  HandleEvent( PlatformInput{ .type = PlatformInputType::Key, .key = key, .down = true, .window = window, .timestamp = timestamp }, handler );
}

void MockInputService::Release( PlatformEventHandler & handler, Key key, std::chrono::nanoseconds timestamp, WindowID window ) {
  HandleEvent( PlatformInput{ .type = PlatformInputType::Key, .key = key, .down = false, .window = window, .timestamp = timestamp }, handler );
}

void MockInputService::PressButton( PlatformEventHandler & handler, MouseButton button, std::chrono::nanoseconds timestamp, WindowID window ) {
  HandleEvent( PlatformInput{ .type = PlatformInputType::MouseButton, .button = button, .down = true, .position = mousePosition_, .window = window, .timestamp = timestamp }, handler );
}

void MockInputService::ReleaseButton( PlatformEventHandler & handler, MouseButton button, std::chrono::nanoseconds timestamp, WindowID window ) {
  HandleEvent( PlatformInput{ .type = PlatformInputType::MouseButton, .button = button, .down = false, .position = mousePosition_, .window = window, .timestamp = timestamp }, handler );
}

void MockInputService::MoveMouse( PlatformEventHandler & handler, std::array<float, 2> delta, std::chrono::nanoseconds timestamp, WindowID window ) {
  const auto position = std::array<float, 2>{ mousePosition_[0] + delta[0], mousePosition_[1] + delta[1] };
  HandleEvent( PlatformInput{ .type = PlatformInputType::MouseMotion, .position = position, .vector = delta, .window = window, .timestamp = timestamp }, handler );
}

void MockInputService::Scroll( PlatformEventHandler & handler, std::array<float, 2> delta, std::chrono::nanoseconds timestamp, WindowID window ) {
  HandleEvent( PlatformInput{ .type = PlatformInputType::MouseWheel, .vector = delta, .window = window, .timestamp = timestamp }, handler );
}

void MockInputService::TypeText( PlatformEventHandler & handler, std::string_view text, std::chrono::nanoseconds timestamp, WindowID window ) {
  HandleEvent( PlatformInput{ .type = PlatformInputType::Text, .text = std::string{ text }, .window = window, .timestamp = timestamp }, handler );
}

void MockInputService::RequestQuit( PlatformEventHandler & handler, std::chrono::nanoseconds timestamp ) {
  HandleEvent( PlatformInput{ .type = PlatformInputType::Quit, .timestamp = timestamp }, handler );
}

void MockInputService::RequestWindowClose( PlatformEventHandler & handler, WindowID window, std::chrono::nanoseconds timestamp ) {
  HandleEvent( PlatformInput{ .type = PlatformInputType::WindowCloseRequested, .window = window, .timestamp = timestamp }, handler );
}

void MockInputService::ResizeWindow( PlatformEventHandler & handler, std::array<float, 2> size, std::chrono::nanoseconds timestamp, WindowID window ) {
  HandleEvent( PlatformInput{ .type = PlatformInputType::WindowResized, .vector = size, .window = window, .timestamp = timestamp }, handler );
}

void MockInputService::FocusWindow( PlatformEventHandler & handler, bool focused, std::chrono::nanoseconds timestamp, WindowID window ) {
  HandleEvent( PlatformInput{ .type = PlatformInputType::WindowFocus, .down = focused, .window = window, .timestamp = timestamp }, handler );
}

void MockInputService::SetMousePosition( std::array<float, 2> position ) {
  mousePosition_ = position;
}

void MockInputService::SetMouseFocusWindow( WindowID window ) noexcept {
  mouseFocusWindow_ = window;
}

bool MockInputService::IsTracked( Key key ) const {
  return keysTracked_[IndexOf( key )];
}

bool MockInputService::IsTracked( MouseButton button ) const {
  return buttonsTracked_[IndexOf( button )];
}

void MockInputService::TrackForPolling( Key key ) {
  keysTracked_[IndexOf( key )] = true;
}

void MockInputService::TrackForPolling( MouseButton button ) {
  buttonsTracked_[IndexOf( button )] = true;
}

bool MockInputService::IsDown( Key key ) const {
  const size_t index = IndexOf( key );
  if ( !keysTracked_[index] )
    util::Fail( "Key {} was not registered for polling.", index );

  return keysDown_[index];
}

bool MockInputService::IsDown( MouseButton button ) const {
  const size_t index = IndexOf( button );
  if ( !buttonsTracked_[index] )
    util::Fail( "Mouse button {} was not registered for polling.", index );

  return buttonsDown_[index];
}

std::array<float, 2> MockInputService::MousePosition() const {
  return mousePosition_;
}

WindowID MockInputService::MouseFocusWindow() const {
  return mouseFocusWindow_;
}

void MockInputService::SetCursorMode( WindowID window, CursorMode mode ) {
  if ( mode != CursorMode::Normal && mode != CursorMode::Hidden && mode != CursorMode::Relative )
    util::Fail( "Cursor mode {} is not a valid mode.", static_cast<int>( mode ) );

  StateOf( window ).cursorMode = mode;
}

CursorMode MockInputService::CurrentCursorMode( WindowID window ) const {
  return StateOf( window ).cursorMode;
}

void MockInputService::StartTextInput( WindowID window ) {
  StateOf( window ).textInputActive = true;
}

void MockInputService::StopTextInput( WindowID window ) {
  StateOf( window ).textInputActive = false;
}

bool MockInputService::IsTextInputActive( WindowID window ) const {
  return StateOf( window ).textInputActive;
}

size_t MockInputService::IndexOf( Key key ) {
  if ( !IsValid( key ) )
    util::Fail( "Key {} is not a valid key.", static_cast<size_t>( key ) );

  return static_cast<size_t>( key );
}

size_t MockInputService::IndexOf( MouseButton button ) {
  if ( !IsValid( button ) )
    util::Fail( "Mouse button {} is not a valid button.", static_cast<size_t>( button ) );

  return static_cast<size_t>( button );
}

void MockInputService::CheckWindow( WindowID window ) const {
  if ( !windows_.IsOpen( window ) )
    util::Fail( "Window {:d} is not open.", window );
}

MockInputService::WindowState & MockInputService::StateOf( WindowID window ) {
  CheckWindow( window );
  return windowStates_[window];
}

MockInputService::WindowState MockInputService::StateOf( WindowID window ) const {
  CheckWindow( window );
  const auto found = windowStates_.find( window );
  return found != windowStates_.end() ? found->second : WindowState{};
}

void MockInputService::Apply( const PlatformInput & event ) {
  switch ( event.type ) {
    case PlatformInputType::Key:
      if ( IsValid( event.key ) ) keysDown_[static_cast<size_t>( event.key )] = event.down;
      break;

    case PlatformInputType::MouseButton:
      if ( IsValid( event.button ) ) buttonsDown_[static_cast<size_t>( event.button )] = event.down;
      break;

    case PlatformInputType::MouseMotion:
      mousePosition_ = event.position;
      break;

    default:
      break;
  }
}

}
