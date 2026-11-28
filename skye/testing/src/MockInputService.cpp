#include "skye/testing/MockInputService.hpp"

#include <utility>

namespace skye::testing {

using input::CursorMode;
using input::InputFrame;
using input::Key;
using input::MouseButton;
using input::RawInputEvent;
using input::RawInputType;

void MockInputService::Press( Key key, uint64_t timestamp ) {
  Record( RawInputType::KeyDown, key, MouseButton::Left, timestamp );
}

void MockInputService::Release( Key key, uint64_t timestamp ) {
  Record( RawInputType::KeyUp, key, MouseButton::Left, timestamp );
}

void MockInputService::PressButton( MouseButton button, uint64_t timestamp ) {
  Record( RawInputType::MouseButtonDown, Key::Unknown, button, timestamp );
}

void MockInputService::ReleaseButton( MouseButton button, uint64_t timestamp ) {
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

uint64_t MockInputService::FramesTaken() const noexcept {
  return framesTaken_;
}

void MockInputService::TakeFrame( InputFrame & out ) {
  out.Clear();
  std::swap( out, pending_ );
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

void MockInputService::Record( RawInputType type, Key key, MouseButton button, uint64_t timestamp ) {
  pending_.events.push_back( RawInputEvent{ .type = type, .key = key, .button = button, .timestamp = timestamp } );
}

}
