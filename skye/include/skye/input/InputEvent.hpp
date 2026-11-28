#pragma once

#include <cstdint>

namespace skye::input {

// Names an action or a state created by InputSystem. Never 0.
using InputID = uint32_t;

// Names a layer created by InputSystem. Never 0.
using InputLayerID = uint32_t;

// What happened to an input: an action's key or button was pressed or released, or a state's value changed.
enum class Trigger : uint8_t {
  Pressed,
  Released,
  Changed
};

// One input event delivered to input components.
struct InputEvent {
  InputID  input     = 0;
  Trigger  trigger   = Trigger::Pressed;
  float    value     = 0.0f; // 1 for a pressed action, 0 for a released one, the new value for a state.
  uint64_t timestamp = 0;    // From the raw device event, in the service's units.
};

}
