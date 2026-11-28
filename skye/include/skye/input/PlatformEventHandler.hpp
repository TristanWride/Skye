#pragma once

#include "skye/Vec2.hpp"
#include "skye/input/InputCodes.hpp"

#include <cstdint>
#include <string_view>

namespace skye::input {

// Receives platform events from InputService::PollEvent(), one callback per event, as the service takes it from the
// platform. Nothing is stored: each callback's arguments describe the event being taken and are gone once it returns.
// Positions and sizes are in window coordinates; timestamps are in the service's units (see InputService::Now()).
class PlatformEventHandler {
public:
  virtual ~PlatformEventHandler() = default;

  // A key was pressed or released. Repeats and keys Skye has no code for are never reported.
  virtual void OnKey( Key key, bool down, uint64_t timestamp ) = 0;

  // A mouse button was pressed or released at position. Buttons Skye has no code for are never reported.
  virtual void OnMouseButton( MouseButton button, bool down, Vec2 position, uint64_t timestamp ) = 0;

  // The mouse moved by delta to position. In relative cursor mode, delta is the motion and position may stay put.
  virtual void OnMouseMotion( Vec2 position, Vec2 delta, uint64_t timestamp ) = 0;

  // The wheel scrolled: x right, y away from the user, whatever the platform's scroll direction setting.
  virtual void OnMouseWheel( Vec2 delta, uint64_t timestamp ) = 0;

  // UTF-8 text was typed while text input was active. text views the platform's event and is valid only during the
  // call: copy it to keep it.
  virtual void OnText( std::string_view text, uint64_t timestamp ) = 0;

  // The user or the system asked the application to quit, for example by closing its last window.
  virtual void OnQuit( uint64_t timestamp ) = 0;

  // The window's size changed to size, in window coordinates (the units of mouse positions, not pixels).
  virtual void OnWindowResized( Vec2 size, uint64_t timestamp ) = 0;

  // The window gained or lost keyboard focus.
  virtual void OnWindowFocus( bool focused, uint64_t timestamp ) = 0;
};

}
