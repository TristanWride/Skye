#pragma once

#include "skye/Vec2.hpp"
#include "skye/input/InputCodes.hpp"
#include "skye/input/PlatformEventHandler.hpp"
#include "skye/testing/PlatformInput.hpp"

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
  void OnKey( input::Key key, bool down, uint64_t timestamp ) override;

  // Records a MouseButton.
  void OnMouseButton( input::MouseButton button, bool down, Vec2 position, uint64_t timestamp ) override;

  // Records a MouseMotion.
  void OnMouseMotion( Vec2 position, Vec2 delta, uint64_t timestamp ) override;

  // Records a MouseWheel.
  void OnMouseWheel( Vec2 delta, uint64_t timestamp ) override;

  // Records a Text, copying the text.
  void OnText( std::string_view text, uint64_t timestamp ) override;

  // Records a Quit.
  void OnQuit( uint64_t timestamp ) override;

  // Records a WindowResized.
  void OnWindowResized( Vec2 size, uint64_t timestamp ) override;

  // Records a WindowFocus.
  void OnWindowFocus( bool focused, uint64_t timestamp ) override;
};

}
