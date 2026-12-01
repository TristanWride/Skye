#pragma once

#include "skye/WindowID.hpp"
#include "skye/input/InputCodes.hpp"
#include "skye/input/InputService.hpp"
#include "skye/input/PlatformEventHandler.hpp"
#include "skye/sdl/SDLWindowManager.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

/// Forward-declared so this header does not pull in SDL.
union SDL_Event;

namespace skye::sdl {

/// InputService backed by SDL 3. Events are pushed: the platform layer hands each SDL event to HandleEvent() as it
/// arrives (from SDL_AppEvent() in SDL's callback mode), and the service translates it and invokes the matching
/// callback before returning. It never takes events from SDL's queue itself.
/// Scancodes are translated to Skye keys (keys Skye has no code for are dropped), key repeats are dropped, and the
/// wheel is reported unflipped. Window events of every window are reported; resizes come from
/// SDL_EVENT_WINDOW_RESIZED, in window coordinates like mouse positions (a render system wanting pixels asks the window
/// manager). SDL window IDs are mapped to WindowIDs through the SDLWindowManager; events from windows it does not know
/// carry NO_WINDOW. Timestamps are SDL's, in nanoseconds.
/// IsDown(), MousePosition() and MouseFocusWindow() read SDL's own keyboard and mouse state (SDL_GetKeyboardState(),
/// SDL_GetMouseState(), SDL_GetMouseFocus()), which SDL updates as it pumps events, so they need SDL's video subsystem
/// initialised (the window manager does that). TrackForPolling() only records which keys and buttons may be polled, so
/// polling an unregistered one fails here as it does with any other service.
/// Cursor mode and text input go to the window's SDL_Window and are read back from SDL. SDL hides the cursor for every
/// window at once, so Hidden on one window hides it over all of them and Normal on one shows it again: a window's mode
/// is Relative if SDL has it in relative mouse mode, otherwise Hidden if SDL's cursor is hidden, otherwise Normal.
/// Not thread-safe: use it on SDL's main thread.
class SDLInputService final : public input::InputService {
private:
  SDLWindowManager & windows_;

  std::array<bool, input::KEY_COUNT>          keysTracked_{};
  std::array<bool, input::MOUSE_BUTTON_COUNT> buttonsTracked_{};

public:
  /// Borrows the window manager, which must outlive the service.
  explicit SDLInputService( SDLWindowManager & windows );

  SDLInputService( const SDLInputService & )             = delete;
  SDLInputService & operator=( const SDLInputService & ) = delete;

  /// Translates one SDL event and invokes the matching callback, if any, before returning. Events Skye does not
  /// report (key repeats, unknown keys and buttons, event types with no callback) invoke nothing.
  void HandleEvent( const SDL_Event & event, input::PlatformEventHandler & handler );

  /// Allows IsDown() for the key. Fails if the key is Unknown or out of range.
  void TrackForPolling( input::Key key ) override;

  /// Allows IsDown() for the button. Fails if the button is out of range.
  void TrackForPolling( input::MouseButton button ) override;

  /// Returns whether SDL reports the key held. Fails if the key is not registered.
  [[nodiscard]] bool IsDown( input::Key key ) const override;

  /// Returns whether SDL reports the button held. Fails if the button is not registered.
  [[nodiscard]] bool IsDown( input::MouseButton button ) const override;

  /// Returns SDL_GetMouseState()'s position, in the coordinates of the window with mouse focus.
  [[nodiscard]] std::array<float, 2> MousePosition() const override;

  /// Returns the window SDL_GetMouseFocus() reports, or NO_WINDOW if there is none or the window manager does not know it.
  [[nodiscard]] WindowID MouseFocusWindow() const override;

  /// Shows, hides or captures the cursor over the window. Hiding and showing affect every window (see the class
  /// comment). Fails if the window is not open.
  void SetCursorMode( WindowID window, input::CursorMode mode ) override;

  /// Returns the window's mode as SDL reports it (see the class comment). Fails if the window is not open.
  [[nodiscard]] input::CursorMode CurrentCursorMode( WindowID window ) const override;

  /// Calls SDL_StartTextInput() on the window, which may show an on-screen keyboard. Fails if the window is not open.
  void StartTextInput( WindowID window ) override;

  /// Calls SDL_StopTextInput() on the window. Fails if the window is not open.
  void StopTextInput( WindowID window ) override;

  /// Returns SDL_TextInputActive() for the window. Fails if the window is not open.
  [[nodiscard]] bool IsTextInputActive( WindowID window ) const override;

private:
  /// Returns the key's index. Fails if the key is Unknown or out of range.
  [[nodiscard]] static size_t IndexOf( input::Key key );

  /// Returns the button's index. Fails if the button is out of range.
  [[nodiscard]] static size_t IndexOf( input::MouseButton button );

  /// Returns the WindowID of the window with the SDL window ID, or NO_WINDOW if the window manager does not know it.
  [[nodiscard]] WindowID ToWindowID( uint32_t sdlWindowID ) const;
};

}
