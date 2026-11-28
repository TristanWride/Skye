#include "skye/testing/MockInputService.hpp"

#include "skye/Util.hpp"

#include <string>
#include <utility>

namespace skye::testing {

using input::CursorMode;
using input::Key;
using input::MouseButton;
using input::PlatformEventHandler;

namespace {

// Returns whether the key can be held (Unknown and out-of-range values cannot).
[[nodiscard]] bool IsValid( Key key ) noexcept {
  return key != Key::Unknown && static_cast<size_t>( key ) < input::KEY_COUNT;
}

// Returns whether the button is in range.
[[nodiscard]] bool IsValid( MouseButton button ) noexcept {
  return static_cast<size_t>( button ) < input::MOUSE_BUTTON_COUNT;
}

// Invokes the callback the event stands for, if any.
void Deliver( const PlatformInput & event, PlatformEventHandler & handler ) {
  switch ( event.type ) {
    case PlatformInputType::Key:
      handler.OnKey( event.key, event.down, event.timestamp );
      break;

    case PlatformInputType::MouseButton:
      handler.OnMouseButton( event.button, event.down, event.position, event.timestamp );
      break;

    case PlatformInputType::MouseMotion:
      handler.OnMouseMotion( event.position, event.vector, event.timestamp );
      break;

    case PlatformInputType::MouseWheel:
      handler.OnMouseWheel( event.vector, event.timestamp );
      break;

    case PlatformInputType::Text:
      handler.OnText( event.text, event.timestamp );
      break;

    case PlatformInputType::Quit:
      handler.OnQuit( event.timestamp );
      break;

    case PlatformInputType::WindowResized:
      handler.OnWindowResized( event.vector, event.timestamp );
      break;

    case PlatformInputType::WindowFocus:
      handler.OnWindowFocus( event.down, event.timestamp );
      break;

    case PlatformInputType::Unhandled:
      break;
  }
}

}

void MockInputService::Press( Key key, uint64_t timestamp ) {
  Queue( PlatformInput{ .type = PlatformInputType::Key, .key = key, .down = true, .timestamp = timestamp } );
}

void MockInputService::Release( Key key, uint64_t timestamp ) {
  Queue( PlatformInput{ .type = PlatformInputType::Key, .key = key, .down = false, .timestamp = timestamp } );
}

void MockInputService::PressButton( MouseButton button, uint64_t timestamp ) {
  Queue( PlatformInput{ .type = PlatformInputType::MouseButton, .button = button, .down = true, .position = queuedMousePosition_, .timestamp = timestamp } );
}

void MockInputService::ReleaseButton( MouseButton button, uint64_t timestamp ) {
  Queue( PlatformInput{ .type = PlatformInputType::MouseButton, .button = button, .down = false, .position = queuedMousePosition_, .timestamp = timestamp } );
}

void MockInputService::MoveMouse( Vec2 delta, uint64_t timestamp ) {
  const auto position = Vec2{ queuedMousePosition_.x + delta.x, queuedMousePosition_.y + delta.y };
  Queue( PlatformInput{ .type = PlatformInputType::MouseMotion, .position = position, .vector = delta, .timestamp = timestamp } );
}

void MockInputService::SetMousePosition( Vec2 position ) {
  mousePosition_       = position;
  queuedMousePosition_ = position;
}

void MockInputService::Scroll( Vec2 delta, uint64_t timestamp ) {
  Queue( PlatformInput{ .type = PlatformInputType::MouseWheel, .vector = delta, .timestamp = timestamp } );
}

void MockInputService::TypeText( std::string_view text, uint64_t timestamp ) {
  Queue( PlatformInput{ .type = PlatformInputType::Text, .text = std::string{ text }, .timestamp = timestamp } );
}

void MockInputService::RequestQuit( uint64_t timestamp ) {
  Queue( PlatformInput{ .type = PlatformInputType::Quit, .timestamp = timestamp } );
}

void MockInputService::ResizeWindow( Vec2 size, uint64_t timestamp ) {
  Queue( PlatformInput{ .type = PlatformInputType::WindowResized, .vector = size, .timestamp = timestamp } );
}

void MockInputService::FocusWindow( bool focused, uint64_t timestamp ) {
  Queue( PlatformInput{ .type = PlatformInputType::WindowFocus, .down = focused, .timestamp = timestamp } );
}

void MockInputService::Queue( PlatformInput event ) {
  if ( event.type == PlatformInputType::MouseMotion )
    queuedMousePosition_ = event.position;
  queue_.push_back( std::move( event ) );
}

size_t MockInputService::PendingEvents() const noexcept {
  return queue_.size();
}

uint64_t MockInputService::EventsTaken() const noexcept {
  return eventsTaken_;
}

void MockInputService::SetTime( uint64_t now ) noexcept {
  now_ = now;
}

bool MockInputService::IsTracked( Key key ) const {
  return keysTracked_[IndexOf( key )];
}

bool MockInputService::IsTracked( MouseButton button ) const {
  return buttonsTracked_[IndexOf( button )];
}

bool MockInputService::PollEvent( PlatformEventHandler & handler ) {
  if ( queue_.empty() ) return false;

  // Moved out before the callback, so the text it views stays put even if the handler queues more events.
  const PlatformInput event = std::move( queue_.front() );
  queue_.pop_front();
  ++eventsTaken_;

  Apply( event );
  Deliver( event, handler );
  return true;
}

uint64_t MockInputService::Now() const {
  return now_;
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

Vec2 MockInputService::MousePosition() const {
  return mousePosition_;
}

void MockInputService::SetCursorMode( CursorMode mode ) {
  cursorMode_ = mode;
}

CursorMode MockInputService::CurrentCursorMode() const {
  return cursorMode_;
}

void MockInputService::StartTextInput() {
  textInputActive_ = true;
}

void MockInputService::StopTextInput() {
  textInputActive_ = false;
}

bool MockInputService::IsTextInputActive() const {
  return textInputActive_;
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
