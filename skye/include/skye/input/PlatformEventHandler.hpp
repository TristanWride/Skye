#pragma once

#include "skye/WindowID.hpp"
#include "skye/input/InputCodes.hpp"

#include <array>
#include <chrono>
#include <string_view>

namespace skye::input {

/// Receives platform events, one callback per event. The platform layer hands each platform event to its service (for
/// example SDLInputService::HandleEvent()), which translates it and invokes the matching callback before returning.
/// Nothing is stored: each callback's arguments describe the event being handled and are gone once it returns. window
/// is the window the platform associates the event with (the one with keyboard focus for keys and text, the one under the
/// mouse for mouse events), or NO_WINDOW if there is none or the service does not know the window. Positions and sizes are in
/// that window's coordinates; timestamps are on the app Clock's time base, in nanoseconds (SDL stamps its events with
/// SDL_GetTicksNS(), which SDLClock reads).
class PlatformEventHandler {
public:
  virtual ~PlatformEventHandler() = default;

  /// A key was pressed or released. Repeats and keys Skye has no code for are never reported.
  virtual void OnKey( WindowID window, Key key, bool down, std::chrono::nanoseconds timestamp ) = 0;

  /// A mouse button was pressed or released at position. Buttons Skye has no code for are never reported.
  virtual void OnMouseButton( WindowID window, MouseButton button, bool down, std::array<float, 2> position, std::chrono::nanoseconds timestamp ) = 0;

  /// The mouse moved by delta to position. In relative cursor mode, delta is the motion and position may stay put.
  virtual void OnMouseMotion( WindowID window, std::array<float, 2> position, std::array<float, 2> delta, std::chrono::nanoseconds timestamp ) = 0;

  /// The wheel scrolled: x right, y away from the user, whatever the platform's scroll direction setting.
  virtual void OnMouseWheel( WindowID window, std::array<float, 2> delta, std::chrono::nanoseconds timestamp ) = 0;

  /// UTF-8 text was typed while text input was active on the window. text views the platform's event and is valid only
  /// during the call: copy it to keep it.
  virtual void OnText( WindowID window, std::string_view text, std::chrono::nanoseconds timestamp ) = 0;

  /// The user or the system asked the application to quit, for example by closing its last window. Not tied to a
  /// window.
  virtual void OnQuit( std::chrono::nanoseconds timestamp ) = 0;

  /// The user asked for the window to close, for example with its close button. The window stays open: closing it is up
  /// to the application.
  virtual void OnWindowCloseRequested( WindowID window, std::chrono::nanoseconds timestamp ) = 0;

  /// The window's size changed to size, in window coordinates (the units of mouse positions, not pixels).
  virtual void OnWindowResized( WindowID window, std::array<float, 2> size, std::chrono::nanoseconds timestamp ) = 0;

  /// The window gained or lost keyboard focus.
  virtual void OnWindowFocus( WindowID window, bool focused, std::chrono::nanoseconds timestamp ) = 0;
};

}
