#pragma once

#include "skye/WindowID.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <string_view>

namespace skye::input {

/// Names an input created by InputSystem: an action, a state or a built-in input. Never NO_INPUT.
using InputID = uint32_t;

/// Names a layer created by InputSystem. Never NO_LAYER.
using InputLayerID = uint32_t;

/// Stands for no input: what an unset InputID holds.
inline constexpr InputID NO_INPUT = 0;

/// The first input ID the system hands out, so that NO_INPUT is never one.
inline constexpr InputID FIRST_INPUT_ID = 1;

/// Stands for no layer: what an unset InputLayerID holds.
inline constexpr InputLayerID NO_LAYER = 0;

/// The first layer ID the system hands out, so that NO_LAYER is never one.
inline constexpr InputLayerID FIRST_LAYER_ID = 1;

static_assert( FIRST_INPUT_ID > NO_INPUT && FIRST_LAYER_ID > NO_LAYER );

/// The value of a pressed action, and of a window that gained focus.
inline constexpr float INPUT_ON_VALUE = 1.0f;

/// The value of a released action, and of a window that lost focus.
inline constexpr float INPUT_OFF_VALUE = 0.0f;

/// What happened to an input: an action's key or button was pressed or released, a state's value changed, or a
/// built-in input's platform event occurred.
enum class Trigger : uint8_t {
  Pressed,
  Released,
  Changed,
  Occurred
};

/// One input event delivered to input listeners. Small and trivially copyable; text is a view, not a copy.
struct InputEvent {
  InputID input{ NO_INPUT };
  Trigger trigger{ Trigger::Pressed };

  /// INPUT_ON_VALUE for a pressed action, INPUT_OFF_VALUE for a released one, the new value for a state, and
  /// INPUT_ON_VALUE or INPUT_OFF_VALUE for gained or lost window focus.
  float value{ 0.0f };

  /// The mouse position, for MouseMotion and for actions fired by mouse buttons.
  std::array<float, 2> position{};

  /// The motion for MouseMotion, the scrolling for MouseWheel, the new size for WindowResized.
  std::array<float, 2> vector{};

  /// The typed UTF-8 text, for TextInput. Valid only during the OnInputEvent() call: copy it to keep it.
  std::string_view text;

  /// The platform event's window, or NO_WINDOW if it has none or the service does not know it. Always NO_WINDOW for a
  /// state's Changed and for Quit.
  WindowID window{ NO_WINDOW };

  /// From the platform event, or the polled time for a state, on the Clock's time base.
  std::chrono::nanoseconds timestamp{ std::chrono::nanoseconds::zero() };
};

}
