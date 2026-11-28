#pragma once

#include "skye/Vec2.hpp"
#include "skye/input/InputCodes.hpp"
#include "skye/input/PlatformEventHandler.hpp"

#include <cstdint>

namespace skye::input {

// Device layer under InputSystem: takes platform events one at a time, handing each straight to a handler, and
// answers polls of the devices' current state. Events are never gathered or kept.
// Only keys and buttons registered with TrackForPolling() may be polled; how a service answers is up to it (a platform
// service reads the device's own state, a service that cannot do that tracks it itself).
class InputService {
public:
  virtual ~InputService() = default;

  // Takes the next platform event, if any, and invokes the handler's callback for it before returning. Returns false
  // if there was no event, like SDL_PollEvent(). An event the handler has no callback for, or that is dropped (a key
  // repeat, an unknown key), invokes nothing but is still taken, so the result is true.
  // Call it in a loop until it returns false; the caller may stop between any two events and carry on later.
  virtual bool PollEvent( PlatformEventHandler & handler ) = 0;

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

  // Returns the platform's current mouse position, in window coordinates.
  [[nodiscard]] virtual Vec2 MousePosition() const = 0;

  // Changes how the cursor behaves over the window.
  virtual void SetCursorMode( CursorMode mode ) = 0;

  // Returns the mode last set with SetCursorMode() (Normal at first).
  [[nodiscard]] virtual CursorMode CurrentCursorMode() const = 0;

  // Starts reporting typed text through PlatformEventHandler::OnText().
  virtual void StartTextInput() = 0;

  // Stops reporting typed text.
  virtual void StopTextInput() = 0;

  // Returns whether typed text is being reported.
  [[nodiscard]] virtual bool IsTextInputActive() const = 0;
};

}
