#include "skye/testing/RecordingEventHandler.hpp"

#include <string>

namespace skye::testing {

std::span<const PlatformInput> RecordingEventHandler::Events() const noexcept {
  return events_;
}

void RecordingEventHandler::Clear() noexcept {
  events_.clear();
}

void RecordingEventHandler::OnKey( WindowID window, input::Key key, bool down, std::chrono::nanoseconds timestamp ) {
  events_.push_back( PlatformInput{ .type = PlatformInputType::Key, .key = key, .down = down, .window = window, .timestamp = timestamp } );
}

void RecordingEventHandler::OnMouseButton( WindowID window, input::MouseButton button, bool down, std::array<float, 2> position, std::chrono::nanoseconds timestamp ) {
  events_.push_back( PlatformInput{ .type = PlatformInputType::MouseButton, .button = button, .down = down, .position = position, .window = window, .timestamp = timestamp } );
}

void RecordingEventHandler::OnMouseMotion( WindowID window, std::array<float, 2> position, std::array<float, 2> delta, std::chrono::nanoseconds timestamp ) {
  events_.push_back( PlatformInput{ .type = PlatformInputType::MouseMotion, .position = position, .vector = delta, .window = window, .timestamp = timestamp } );
}

void RecordingEventHandler::OnMouseWheel( WindowID window, std::array<float, 2> delta, std::chrono::nanoseconds timestamp ) {
  events_.push_back( PlatformInput{ .type = PlatformInputType::MouseWheel, .vector = delta, .window = window, .timestamp = timestamp } );
}

void RecordingEventHandler::OnText( WindowID window, std::string_view text, std::chrono::nanoseconds timestamp ) {
  events_.push_back( PlatformInput{ .type = PlatformInputType::Text, .text = std::string{ text }, .window = window, .timestamp = timestamp } );
}

void RecordingEventHandler::OnQuit( std::chrono::nanoseconds timestamp ) {
  events_.push_back( PlatformInput{ .type = PlatformInputType::Quit, .timestamp = timestamp } );
}

void RecordingEventHandler::OnWindowCloseRequested( WindowID window, std::chrono::nanoseconds timestamp ) {
  events_.push_back( PlatformInput{ .type = PlatformInputType::WindowCloseRequested, .window = window, .timestamp = timestamp } );
}

void RecordingEventHandler::OnWindowResized( WindowID window, std::array<float, 2> size, std::chrono::nanoseconds timestamp ) {
  events_.push_back( PlatformInput{ .type = PlatformInputType::WindowResized, .vector = size, .window = window, .timestamp = timestamp } );
}

void RecordingEventHandler::OnWindowFocus( WindowID window, bool focused, std::chrono::nanoseconds timestamp ) {
  events_.push_back( PlatformInput{ .type = PlatformInputType::WindowFocus, .down = focused, .window = window, .timestamp = timestamp } );
}

}
