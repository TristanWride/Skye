#include "skye/testing/RecordingEventHandler.hpp"

#include <string>

namespace skye::testing {

std::span<const PlatformInput> RecordingEventHandler::Events() const noexcept {
  return events_;
}

void RecordingEventHandler::Clear() noexcept {
  events_.clear();
}

void RecordingEventHandler::OnKey( input::Key key, bool down, uint64_t timestamp ) {
  events_.push_back( PlatformInput{ .type = PlatformInputType::Key, .key = key, .down = down, .timestamp = timestamp } );
}

void RecordingEventHandler::OnMouseButton( input::MouseButton button, bool down, Vec2 position, uint64_t timestamp ) {
  events_.push_back( PlatformInput{ .type = PlatformInputType::MouseButton, .button = button, .down = down, .position = position, .timestamp = timestamp } );
}

void RecordingEventHandler::OnMouseMotion( Vec2 position, Vec2 delta, uint64_t timestamp ) {
  events_.push_back( PlatformInput{ .type = PlatformInputType::MouseMotion, .position = position, .vector = delta, .timestamp = timestamp } );
}

void RecordingEventHandler::OnMouseWheel( Vec2 delta, uint64_t timestamp ) {
  events_.push_back( PlatformInput{ .type = PlatformInputType::MouseWheel, .vector = delta, .timestamp = timestamp } );
}

void RecordingEventHandler::OnText( std::string_view text, uint64_t timestamp ) {
  events_.push_back( PlatformInput{ .type = PlatformInputType::Text, .text = std::string{ text }, .timestamp = timestamp } );
}

void RecordingEventHandler::OnQuit( uint64_t timestamp ) {
  events_.push_back( PlatformInput{ .type = PlatformInputType::Quit, .timestamp = timestamp } );
}

void RecordingEventHandler::OnWindowResized( Vec2 size, uint64_t timestamp ) {
  events_.push_back( PlatformInput{ .type = PlatformInputType::WindowResized, .vector = size, .timestamp = timestamp } );
}

void RecordingEventHandler::OnWindowFocus( bool focused, uint64_t timestamp ) {
  events_.push_back( PlatformInput{ .type = PlatformInputType::WindowFocus, .down = focused, .timestamp = timestamp } );
}

}
