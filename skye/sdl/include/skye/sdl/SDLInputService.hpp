#pragma once

#include "skye/Vec2.hpp"
#include "skye/input/InputCodes.hpp"
#include "skye/input/InputService.hpp"

#include <array>
#include <cstddef>

// Forward-declared so this header does not pull in SDL.
struct SDL_Window;
union SDL_Event;

namespace skye::input {

// InputService backed by SDL 3. The application owns the event loop: it calls SDL_PollEvent() itself and hands each
// event to ProcessEvent(), so it still sees quit and window events. Scancodes are translated to Skye keys (keys Skye
// has no code for are dropped) and key repeats are dropped. Timestamps are SDL's, in nanoseconds.
// The mouse position is tracked from motion and button events. Cursor mode and text input are applied to the window;
// with a null window they are only recorded, which is enough for translating events without a display.
// IsDown() reads SDL's own keyboard and mouse state (SDL_GetKeyboardState(), SDL_GetMouseState()), which SDL updates
// as the application pumps events, so it needs SDL's video subsystem initialised. TrackForPolling() only records which
// keys and buttons may be polled, so polling an unregistered one fails here as it does with any other service.
// Not thread-safe: use it on SDL's event thread.
class SDLInputService final : public InputService {
private:
  SDL_Window * window_;
  InputFrame   pending_;
  Vec2         mousePosition_;
  CursorMode   cursorMode_{ CursorMode::Normal };
  bool         textInputActive_{ false };

  std::array<bool, KEY_COUNT>          keysTracked_{};
  std::array<bool, MOUSE_BUTTON_COUNT> buttonsTracked_{};

public:
  // Borrows the window, which must outlive the service. It may be null.
  explicit SDLInputService( SDL_Window * window );

  SDLInputService( const SDLInputService & )             = delete;
  SDLInputService & operator=( const SDLInputService & ) = delete;

  // Gathers an SDL event. Returns whether it was an input event (keyboard, mouse button, motion, wheel or text).
  bool ProcessEvent( const SDL_Event & event );

  // Hands the gathered input over, stamped with SDL_GetTicksNS(), and starts a new frame.
  void TakeFrame( InputFrame & out ) override;

  // Allows IsDown() for the key. Fails if the key is Unknown or out of range.
  void TrackForPolling( Key key ) override;

  // Allows IsDown() for the button. Fails if the button is out of range.
  void TrackForPolling( MouseButton button ) override;

  // Returns whether SDL reports the key held. Fails if the key is not registered.
  [[nodiscard]] bool IsDown( Key key ) const override;

  // Returns whether SDL reports the button held. Fails if the button is not registered.
  [[nodiscard]] bool IsDown( MouseButton button ) const override;

  // Returns the mouse position from the latest motion or button event, in window coordinates.
  [[nodiscard]] Vec2 MousePosition() const override;

  // Shows, hides or captures the cursor over the window.
  void SetCursorMode( CursorMode mode ) override;

  // Returns the mode last set.
  [[nodiscard]] CursorMode CurrentCursorMode() const override;

  // Starts text input on the window, which may show an on-screen keyboard.
  void StartTextInput() override;

  // Stops text input on the window.
  void StopTextInput() override;

  // Returns whether text input was last started rather than stopped.
  [[nodiscard]] bool IsTextInputActive() const override;

private:
  // Returns the key's index. Fails if the key is Unknown or out of range.
  [[nodiscard]] static size_t IndexOf( Key key );

  // Returns the button's index. Fails if the button is out of range.
  [[nodiscard]] static size_t IndexOf( MouseButton button );
};

}
