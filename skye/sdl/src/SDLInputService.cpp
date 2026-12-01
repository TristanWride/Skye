#include "skye/sdl/SDLInputService.hpp"

#include "skye/Util.hpp"
#include "skye/sdl/SDLInputCodes.hpp"

#include <SDL3/SDL.h>

#include <chrono>
#include <cstdint>
#include <optional>

namespace skye::sdl {

namespace {

/// SDL reports a flipped wheel's scrolling reversed; multiplying by FLIPPED_WHEEL_SIGN undoes that.
constexpr float NORMAL_WHEEL_SIGN  = 1.0f;
constexpr float FLIPPED_WHEEL_SIGN = -1.0f;

/// Returns an SDL event timestamp as a duration. SDL stamps events in nanoseconds, populated using SDL_GetTicksNS()
/// (see SDL_events.h), which is what SDLClock reads, so the value is on the Clock's time base as it is.
[[nodiscard]] std::chrono::nanoseconds ToTime( uint64_t sdlTimestamp ) noexcept {
  return std::chrono::nanoseconds{ static_cast<int64_t>( sdlTimestamp ) };
}

}

SDLInputService::SDLInputService( SDLWindowManager & windows )
  : windows_{ windows } {}

void SDLInputService::HandleEvent( const SDL_Event & event, input::PlatformEventHandler & handler ) {
  // Every case invokes at most one callback.
  switch ( event.type ) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP: {
      if ( event.key.repeat ) break;

      const input::Key key = KeyFromSDLScancode( event.key.scancode );
      if ( key != input::Key::Unknown )
        handler.OnKey( ToWindowID( event.key.windowID ), key, event.type == SDL_EVENT_KEY_DOWN, ToTime( event.key.timestamp ) );
      break;
    }

    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      const std::optional<input::MouseButton> button = MouseButtonFromSDL( event.button.button );
      if ( button )
        handler.OnMouseButton( ToWindowID( event.button.windowID ), *button, event.type == SDL_EVENT_MOUSE_BUTTON_DOWN, std::array<float, 2>{ event.button.x, event.button.y }, ToTime( event.button.timestamp ) );
      break;
    }

    case SDL_EVENT_MOUSE_MOTION:
      handler.OnMouseMotion( ToWindowID( event.motion.windowID ), std::array<float, 2>{ event.motion.x, event.motion.y }, std::array<float, 2>{ event.motion.xrel, event.motion.yrel }, ToTime( event.motion.timestamp ) );
      break;

    case SDL_EVENT_MOUSE_WHEEL: {
      // Flipped wheels report reversed values; undo that so scrolling means the same everywhere.
      const float sign = event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? FLIPPED_WHEEL_SIGN : NORMAL_WHEEL_SIGN;
      handler.OnMouseWheel( ToWindowID( event.wheel.windowID ), std::array<float, 2>{ sign * event.wheel.x, sign * event.wheel.y }, ToTime( event.wheel.timestamp ) );
      break;
    }

    case SDL_EVENT_TEXT_INPUT:
      // The event outlives this call and SDL keeps its text at least as long, so the view is valid for the whole callback.
      if ( event.text.text != nullptr )
        handler.OnText( ToWindowID( event.text.windowID ), event.text.text, ToTime( event.text.timestamp ) );
      break;

    case SDL_EVENT_QUIT:
      handler.OnQuit( ToTime( event.quit.timestamp ) );
      break;

    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
      handler.OnWindowCloseRequested( ToWindowID( event.window.windowID ), ToTime( event.window.timestamp ) );
      break;

    case SDL_EVENT_WINDOW_RESIZED:
      handler.OnWindowResized( ToWindowID( event.window.windowID ), std::array<float, 2>{ static_cast<float>( event.window.data1 ), static_cast<float>( event.window.data2 ) }, ToTime( event.window.timestamp ) );
      break;

    case SDL_EVENT_WINDOW_FOCUS_GAINED:
    case SDL_EVENT_WINDOW_FOCUS_LOST:
      handler.OnWindowFocus( ToWindowID( event.window.windowID ), event.type == SDL_EVENT_WINDOW_FOCUS_GAINED, ToTime( event.window.timestamp ) );
      break;

    default:
      break;
  }
}

void SDLInputService::TrackForPolling( input::Key key ) {
  keysTracked_[IndexOf( key )] = true;
}

void SDLInputService::TrackForPolling( input::MouseButton button ) {
  buttonsTracked_[IndexOf( button )] = true;
}

bool SDLInputService::IsDown( input::Key key ) const {
  const size_t index = IndexOf( key );
  if ( !keysTracked_[index] )
    util::Fail( "Key {} was not registered for polling.", index );

  const bool * keyboard = SDL_GetKeyboardState( nullptr );
  return keyboard != nullptr && keyboard[SDLScancodeFromKey( key )];
}

bool SDLInputService::IsDown( input::MouseButton button ) const {
  const size_t index = IndexOf( button );
  if ( !buttonsTracked_[index] )
    util::Fail( "Mouse button {} was not registered for polling.", index );

  return ( SDL_GetMouseState( nullptr, nullptr ) & SDL_BUTTON_MASK( SDLButtonFromMouseButton( button ) ) ) != 0;
}

std::array<float, 2> SDLInputService::MousePosition() const {
  auto position = std::array<float, 2>{};
  SDL_GetMouseState( &position[0], &position[1] );
  return position;
}

WindowID SDLInputService::MouseFocusWindow() const {
  SDL_Window * focus = SDL_GetMouseFocus();
  if ( focus == nullptr ) return NO_WINDOW;

  return ToWindowID( SDL_GetWindowID( focus ) );
}

void SDLInputService::SetCursorMode( WindowID window, input::CursorMode mode ) {
  SDL_Window * native = windows_.NativeWindow( window );

  // Failures (for example no mouse) leave the cursor as it was; there is nothing better to do, and CurrentCursorMode()
  // reads SDL's state, so it reports what SDL actually did.
  switch ( mode ) {
    case input::CursorMode::Normal:
      SDL_SetWindowRelativeMouseMode( native, false );
      SDL_ShowCursor();
      break;

    case input::CursorMode::Hidden:
      SDL_SetWindowRelativeMouseMode( native, false );
      SDL_HideCursor();
      break;

    case input::CursorMode::Relative:
      SDL_SetWindowRelativeMouseMode( native, true );
      break;

    default:
      util::Fail( "Cursor mode {} is not a valid mode.", static_cast<int>( mode ) );
  }
}

input::CursorMode SDLInputService::CurrentCursorMode( WindowID window ) const {
  SDL_Window * native = windows_.NativeWindow( window );
  if ( SDL_GetWindowRelativeMouseMode( native ) ) return input::CursorMode::Relative;

  // SDL's cursor visibility is global, not per window.
  return SDL_CursorVisible() ? input::CursorMode::Normal : input::CursorMode::Hidden;
}

void SDLInputService::StartTextInput( WindowID window ) {
  SDL_StartTextInput( windows_.NativeWindow( window ) );
}

void SDLInputService::StopTextInput( WindowID window ) {
  SDL_StopTextInput( windows_.NativeWindow( window ) );
}

bool SDLInputService::IsTextInputActive( WindowID window ) const {
  return SDL_TextInputActive( windows_.NativeWindow( window ) );
}

size_t SDLInputService::IndexOf( input::Key key ) {
  const auto index = static_cast<size_t>( key );
  if ( key == input::Key::Unknown || index >= input::KEY_COUNT )
    util::Fail( "Key {} is not a valid key.", index );

  return index;
}

size_t SDLInputService::IndexOf( input::MouseButton button ) {
  const auto index = static_cast<size_t>( button );
  if ( index >= input::MOUSE_BUTTON_COUNT )
    util::Fail( "Mouse button {} is not a valid button.", index );

  return index;
}

WindowID SDLInputService::ToWindowID( uint32_t sdlWindowID ) const {
  return windows_.FromSDLWindowID( sdlWindowID ).value_or( NO_WINDOW );
}

}
