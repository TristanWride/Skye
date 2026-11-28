#pragma once

#include "skye/Vec2.hpp"
#include "skye/input/InputCodes.hpp"
#include "skye/input/InputService.hpp"

// Forward-declared so this header does not pull in SDL.
struct SDL_Window;
union SDL_Event;

namespace skye::input {

// InputService backed by SDL 3. The application owns the event loop: it calls SDL_PollEvent() itself and hands each
// event to ProcessEvent(), so it still sees quit and window events. Scancodes are translated to Skye keys (keys Skye
// has no code for are dropped) and key repeats are dropped. Timestamps are SDL's, in nanoseconds.
// The mouse position is tracked from motion and button events. Cursor mode and text input are applied to the window;
// with a null window they are only recorded, which is enough for translating events without a display.
// Not thread-safe: use it on SDL's event thread.
class SDLInputService final : public InputService {
private:
  SDL_Window * window_;
  InputFrame   pending_;
  Vec2         mousePosition_;
  CursorMode   cursorMode_{ CursorMode::Normal };
  bool         textInputActive_{ false };

public:
  // Borrows the window, which must outlive the service. It may be null.
  explicit SDLInputService( SDL_Window * window );

  SDLInputService( const SDLInputService & )             = delete;
  SDLInputService & operator=( const SDLInputService & ) = delete;

  // Gathers an SDL event. Returns whether it was an input event (keyboard, mouse button, motion, wheel or text).
  bool ProcessEvent( const SDL_Event & event );

  // Hands the gathered input over and starts a new frame.
  void TakeFrame( InputFrame & out ) override;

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
};

}
