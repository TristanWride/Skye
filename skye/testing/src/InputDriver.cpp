#include "skye/testing/InputDriver.hpp"

#include "skye/input/PlatformKey.hpp"

namespace skye::testing {

input::PlatformEventHandler & InputDriver::EventHandler( input::InputSystem & input ) noexcept {
  return input.EventHandler( input::PlatformKey{} );
}

void InputDriver::PollStates( input::InputSystem & input ) {
  input.PollStates( input::PlatformKey{} );
}

}
