#pragma once

#include "skye/input/InputSystem.hpp"
#include "skye/input/PlatformEventHandler.hpp"

namespace skye::testing {

// Drives an InputSystem from test code as Skye's app runner does, by holding the PlatformKey that its
// EventHandler() and PollStates() require. Push platform events through EventHandler() (for example with
// MockInputService), then call PollStates() once per simulated frame.
class InputDriver {
public:
  // Returns the system's platform event handler, which a service invokes for each platform event.
  [[nodiscard]] static input::PlatformEventHandler & EventHandler( input::InputSystem & input ) noexcept;

  // Polls the system's states, as the app runner does once per frame after the frame's platform events.
  static void PollStates( input::InputSystem & input );
};

}
