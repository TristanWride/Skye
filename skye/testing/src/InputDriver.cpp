#include "skye/testing/InputDriver.hpp"

#include "skye/input/PlatformKey.hpp"

namespace skye::testing {

input::PlatformEventHandler & InputDriver::EventHandler( input::InputSystem & input ) noexcept {
  return input.EventHandler( input::PlatformKey{} );
}

void InputDriver::PollStates( input::InputSystem & input, std::chrono::nanoseconds now ) {
  input.PollStates( input::PlatformKey{}, now );
}

void InputDriver::PollStates( input::InputSystem & input, const Clock & clock ) {
  PollStates( input, clock.Now() );
}

}
