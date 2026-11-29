#pragma once

#include "skye/WindowID.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <string_view>

namespace skye::input {

// Names an input created by InputSystem: an action, a state or a built-in input. Never 0.
using InputID = uint32_t;

// Names a layer created by InputSystem. Never 0.
using InputLayerID = uint32_t;

// What happened to an input: an action's key or button was pressed or released, a state's value changed, or a
// built-in input's platform event occurred.
enum class Trigger : uint8_t {
  Pressed,
  Released,
  Changed,
  Occurred
};

// One input event delivered to input components. Small and trivially copyable; text is a view, not a copy.
struct InputEvent {
  InputID                  input   = 0;
  Trigger                  trigger = Trigger::Pressed;
  float                    value   = 0.0f;                               // 1 for a pressed action, 0 for a released one, the new value for a state, 1 or 0 for gained or lost window focus.
  std::array<float, 2>     position{};                                   // The mouse position, for MouseMotion and for actions fired by mouse buttons.
  std::array<float, 2>     vector{};                                     // The motion for MouseMotion, the scrolling for MouseWheel, the new size for WindowResized.
  std::string_view         text;                                         // The typed UTF-8 text, for TextInput. Valid only during the OnInputEvent() call: copy it to keep it.
  WindowID                 window    = 0;                                // The platform event's window, or 0 if it has none or the service does not know it. Always 0 for a state's Changed and for Quit.
  std::chrono::nanoseconds timestamp = std::chrono::nanoseconds::zero(); // From the platform event, or the polled time for a state, on the Clock's time base.
};

}
