#pragma once

#include "skye/WindowID.hpp"
#include "skye/input/InputCodes.hpp"
#include "skye/input/PlatformEventHandler.hpp"
#include "skye/testing/PlatformInput.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace skye::testing {

// PlatformEventHandler that records every callback, for testing InputService implementations. Text is copied.
class RecordingEventHandler final : public input::PlatformEventHandler {
private:
  std::vector<PlatformInput> events_;

public:
  // Starts with nothing recorded.
  explicit RecordingEventHandler() = default;

  // Returns the callbacks received, in order.
  [[nodiscard]] std::span<const PlatformInput> Events() const noexcept;

  // Forgets every recorded callback.
  void Clear() noexcept;

  // Records a Key.
  void OnKey( WindowID window, input::Key key, bool down, uint64_t timestamp ) override;

  // Records a MouseButton.
  void OnMouseButton( WindowID window, input::MouseButton button, bool down, std::array<float, 2> position, uint64_t timestamp ) override;

  // Records a MouseMotion.
  void OnMouseMotion( WindowID window, std::array<float, 2> position, std::array<float, 2> delta, uint64_t timestamp ) override;

  // Records a MouseWheel.
  void OnMouseWheel( WindowID window, std::array<float, 2> delta, uint64_t timestamp ) override;

  // Records a Text, copying the text.
  void OnText( WindowID window, std::string_view text, uint64_t timestamp ) override;

  // Records a Quit.
  void OnQuit( uint64_t timestamp ) override;

  // Records a WindowCloseRequested.
  void OnWindowCloseRequested( WindowID window, uint64_t timestamp ) override;

  // Records a WindowResized.
  void OnWindowResized( WindowID window, std::array<float, 2> size, uint64_t timestamp ) override;

  // Records a WindowFocus.
  void OnWindowFocus( WindowID window, bool focused, uint64_t timestamp ) override;
};

}
