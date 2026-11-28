#pragma once

#include "skye/Vec2.hpp"
#include "skye/input/InputCodes.hpp"
#include "skye/input/InputService.hpp"
#include "skye/input/PlatformEventHandler.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

// Forward-declared so this header does not pull in SDL.
struct SDL_Window;

namespace skye::input {

// InputService backed by SDL 3. PollEvent() calls SDL_PollEvent() itself, one event per call, and hands the event
// straight to the handler, so every platform event (input, quit and window) goes through it; the application has no
// SDL event loop of its own. Scancodes are translated to Skye keys (keys Skye has no code for are dropped), key repeats
// are dropped, and the wheel is reported unflipped. Window events of every window are reported; resizes come from
// SDL_EVENT_WINDOW_RESIZED, in window coordinates like mouse positions (a renderer wanting pixels asks the window).
// Timestamps are SDL's, in nanoseconds. SDL_PollEvent() needs SDL's events subsystem initialised (without it there are
// never any events).
// IsDown() and MousePosition() read SDL's own keyboard and mouse state (SDL_GetKeyboardState(), SDL_GetMouseState()),
// which SDL updates as events are pumped, so they need SDL's video subsystem initialised. TrackForPolling() only
// records which keys and buttons may be polled, so polling an unregistered one fails here as it does with any other
// service. Cursor mode and text input are applied to the window; with a null window they are only recorded.
// Not thread-safe: use it on SDL's event thread.
class SDLInputService final : public InputService {
private:
  SDL_Window * window_;
  CursorMode   cursorMode_{ CursorMode::Normal };
  bool         textInputActive_{ false };

  std::array<bool, KEY_COUNT>          keysTracked_{};
  std::array<bool, MOUSE_BUTTON_COUNT> buttonsTracked_{};

public:
  // Borrows the window, which must outlive the service. It may be null.
  explicit SDLInputService( SDL_Window * window );

  SDLInputService( const SDLInputService & )             = delete;
  SDLInputService & operator=( const SDLInputService & ) = delete;

  // Takes one event with SDL_PollEvent(), translates it and invokes the matching callback. Returns false if SDL had no
  // event.
  bool PollEvent( PlatformEventHandler & handler ) override;

  // Returns SDL_GetTicksNS().
  [[nodiscard]] uint64_t Now() const override;

  // Allows IsDown() for the key. Fails if the key is Unknown or out of range.
  void TrackForPolling( Key key ) override;

  // Allows IsDown() for the button. Fails if the button is out of range.
  void TrackForPolling( MouseButton button ) override;

  // Returns whether SDL reports the key held. Fails if the key is not registered.
  [[nodiscard]] bool IsDown( Key key ) const override;

  // Returns whether SDL reports the button held. Fails if the button is not registered.
  [[nodiscard]] bool IsDown( MouseButton button ) const override;

  // Returns SDL's mouse position, in the focused window's coordinates.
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
