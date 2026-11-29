#pragma once

#include "skye/WindowID.hpp"
#include "skye/input/InputCodes.hpp"

#include <array>
#include <cstdint>

namespace skye::input {

// Device layer under InputSystem: translates platform events and answers polls of the devices' current state.
// Events are pushed, never polled or kept: the platform layer hands each platform event to the service as it arrives
// (each service has its own entry point for its platform's event type, such as SDLInputService::HandleEvent()), and
// the service invokes the matching PlatformEventHandler callback, normally InputSystem::EventHandler(), before
// returning.
// Only keys and buttons registered with TrackForPolling() may be polled; how a service answers is up to it (a platform
// service reads the device's own state, a service that cannot do that tracks it itself).
// Cursor mode and text input are per window, named by the WindowIDs of the application's window::WindowManager; every
// function taking a WindowID fails if the ID does not name an open window.
class InputService {
public:
  virtual ~InputService() = default;

  // Returns the current time, in the units of event timestamps.
  [[nodiscard]] virtual uint64_t Now() const = 0;

  // Registers the key for IsDown(). Registering twice does nothing. Fails if the key is Unknown or out of range.
  virtual void TrackForPolling( Key key ) = 0;

  // Registers the button for IsDown(). Registering twice does nothing. Fails if the button is out of range.
  virtual void TrackForPolling( MouseButton button ) = 0;

  // Returns whether the platform reports the key held now. Fails if the key was not registered with TrackForPolling().
  [[nodiscard]] virtual bool IsDown( Key key ) const = 0;

  // Returns whether the platform reports the button held now. Fails if the button was not registered with
  // TrackForPolling().
  [[nodiscard]] virtual bool IsDown( MouseButton button ) const = 0;

  // Returns the platform's current mouse position, in the coordinates of the window under the mouse (see
  // MouseFocusWindow()).
  [[nodiscard]] virtual std::array<float, 2> MousePosition() const = 0;

  // Returns the window under the mouse, or 0 if there is none or the service does not know it.
  [[nodiscard]] virtual WindowID MouseFocusWindow() const = 0;

  // Changes how the cursor behaves over the window.
  virtual void SetCursorMode( WindowID window, CursorMode mode ) = 0;

  // Returns the window's cursor mode (Normal at first).
  [[nodiscard]] virtual CursorMode CurrentCursorMode( WindowID window ) const = 0;

  // Starts reporting text typed in the window through PlatformEventHandler::OnText(). It may show an on-screen
  // keyboard.
  virtual void StartTextInput( WindowID window ) = 0;

  // Stops reporting text typed in the window.
  virtual void StopTextInput( WindowID window ) = 0;

  // Returns whether text typed in the window is being reported.
  [[nodiscard]] virtual bool IsTextInputActive( WindowID window ) const = 0;
};

}
