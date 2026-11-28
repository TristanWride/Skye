#include "skye/testing/MockInputService.hpp"

#include "skye/Util.hpp"

#include <utility>

namespace skye::testing {

using input::CursorMode;
using input::InputFrame;
using input::Key;
using input::MouseButton;
using input::RawInputEvent;
using input::RawInputType;

namespace {

// Returns whether the key can be held (Unknown and out-of-range values cannot).
[[nodiscard]] bool IsValid( Key key ) noexcept {
  return key != Key::Unknown && static_cast<size_t>( key ) < input::KEY_COUNT;
}

// Returns whether the button is in range.
[[nodiscard]] bool IsValid( MouseButton button ) noexcept {
  return static_cast<size_t>( button ) < input::MOUSE_BUTTON_COUNT;
}

}

void MockInputService::Press( Key key, uint64_t timestamp ) {
  if ( IsValid( key ) ) keysDown_[static_cast<size_t>( key )] = true;
  Record( RawInputType::KeyDown, key, MouseButton::Left, timestamp );
}

void MockInputService::Release( Key key, uint64_t timestamp ) {
  if ( IsValid( key ) ) keysDown_[static_cast<size_t>( key )] = false;
  Record( RawInputType::KeyUp, key, MouseButton::Left, timestamp );
}

void MockInputService::PressButton( MouseButton button, uint64_t timestamp ) {
  if ( IsValid( button ) ) buttonsDown_[static_cast<size_t>( button )] = true;
  Record( RawInputType::MouseButtonDown, Key::Unknown, button, timestamp );
}

void MockInputService::ReleaseButton( MouseButton button, uint64_t timestamp ) {
  if ( IsValid( button ) ) buttonsDown_[static_cast<size_t>( button )] = false;
  Record( RawInputType::MouseButtonUp, Key::Unknown, button, timestamp );
}

void MockInputService::MoveMouse( Vec2 delta ) {
  mousePosition_.x += delta.x;
  mousePosition_.y += delta.y;
  pending_.mouseDelta.x += delta.x;
  pending_.mouseDelta.y += delta.y;
}

void MockInputService::SetMousePosition( Vec2 position ) {
  mousePosition_ = position;
}

void MockInputService::Scroll( Vec2 delta ) {
  pending_.wheelDelta.x += delta.x;
  pending_.wheelDelta.y += delta.y;
}

void MockInputService::TypeText( std::string_view text ) {
  pending_.text.append( text );
}

void MockInputService::SetTime( uint64_t now ) noexcept {
  now_ = now;
}

uint64_t MockInputService::FramesTaken() const noexcept {
  return framesTaken_;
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

void MockInputService::TakeFrame( InputFrame & out ) {
  out.Clear();
  std::swap( out, pending_ );
  out.timestamp = now_;
  ++framesTaken_;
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

void MockInputService::Record( RawInputType type, Key key, MouseButton button, uint64_t timestamp ) {
  pending_.events.push_back( RawInputEvent{ .type = type, .key = key, .button = button, .timestamp = timestamp } );
}

}
