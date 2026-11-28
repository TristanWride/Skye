#include "skye/sdl/SDLInputService.hpp"

#include "skye/Util.hpp"
#include "skye/sdl/SDLInputCodes.hpp"

#include <SDL3/SDL.h>

#include <cstdint>
#include <optional>
#include <tuple>

namespace skye::input {

SDLInputService::SDLInputService( SDL_Window * window )
  : window_{ window } {}

bool SDLInputService::PollEvent( PlatformEventHandler & handler ) {
  auto event = SDL_Event{};
  if ( !SDL_PollEvent( &event ) ) return false;

  // Every case invokes at most one callback, and events with none are still taken.
  switch ( event.type ) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP: {
      if ( event.key.repeat ) break;

      const Key key = KeyFromSDLScancode( event.key.scancode );
      if ( key != Key::Unknown )
        handler.OnKey( key, event.type == SDL_EVENT_KEY_DOWN, event.key.timestamp );
      break;
    }

    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      const std::optional<MouseButton> button = MouseButtonFromSDL( event.button.button );
      if ( button )
        handler.OnMouseButton( *button, event.type == SDL_EVENT_MOUSE_BUTTON_DOWN, Vec2{ event.button.x, event.button.y }, event.button.timestamp );
      break;
    }

    case SDL_EVENT_MOUSE_MOTION:
      handler.OnMouseMotion( Vec2{ event.motion.x, event.motion.y }, Vec2{ event.motion.xrel, event.motion.yrel }, event.motion.timestamp );
      break;

    case SDL_EVENT_MOUSE_WHEEL: {
      // Flipped wheels report reversed values; undo that so scrolling means the same everywhere.
      const float sign = event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1.0f : 1.0f;
      handler.OnMouseWheel( Vec2{ sign * event.wheel.x, sign * event.wheel.y }, event.wheel.timestamp );
      break;
    }

    case SDL_EVENT_TEXT_INPUT:
      // SDL owns the text until the next poll, so the view stays valid for the whole callback.
      if ( event.text.text != nullptr )
        handler.OnText( event.text.text, event.text.timestamp );
      break;

    case SDL_EVENT_QUIT:
      handler.OnQuit( event.quit.timestamp );
      break;

    case SDL_EVENT_WINDOW_RESIZED:
      handler.OnWindowResized( Vec2{ static_cast<float>( event.window.data1 ), static_cast<float>( event.window.data2 ) }, event.window.timestamp );
      break;

    case SDL_EVENT_WINDOW_FOCUS_GAINED:
    case SDL_EVENT_WINDOW_FOCUS_LOST:
      handler.OnWindowFocus( event.type == SDL_EVENT_WINDOW_FOCUS_GAINED, event.window.timestamp );
      break;

    default:
      break;
  }
  return true;
}

uint64_t SDLInputService::Now() const {
  return SDL_GetTicksNS();
}

void SDLInputService::TrackForPolling( Key key ) {
  keysTracked_[IndexOf( key )] = true;
}

void SDLInputService::TrackForPolling( MouseButton button ) {
  buttonsTracked_[IndexOf( button )] = true;
}

bool SDLInputService::IsDown( Key key ) const {
  const size_t index = IndexOf( key );
  if ( !keysTracked_[index] )
    util::Fail( "Key {} was not registered for polling.", index );

  const bool * keyboard = SDL_GetKeyboardState( nullptr );
  return keyboard != nullptr && keyboard[SDLScancodeFromKey( key )];
}

bool SDLInputService::IsDown( MouseButton button ) const {
  const size_t index = IndexOf( button );
  if ( !buttonsTracked_[index] )
    util::Fail( "Mouse button {} was not registered for polling.", index );

  return ( SDL_GetMouseState( nullptr, nullptr ) & SDL_BUTTON_MASK( SDLButtonFromMouseButton( button ) ) ) != 0;
}

Vec2 SDLInputService::MousePosition() const {
  auto position = Vec2{};
  std::ignore   = SDL_GetMouseState( &position.x, &position.y );
  return position;
}

void SDLInputService::SetCursorMode( CursorMode mode ) {
  cursorMode_ = mode;
  if ( window_ == nullptr ) return;

  // Failures (for example no mouse) leave the cursor as it was; there is nothing better to do.
  switch ( mode ) {
    case CursorMode::Normal:
      SDL_SetWindowRelativeMouseMode( window_, false );
      SDL_ShowCursor();
      break;

    case CursorMode::Hidden:
      SDL_SetWindowRelativeMouseMode( window_, false );
      SDL_HideCursor();
      break;

    case CursorMode::Relative:
      SDL_SetWindowRelativeMouseMode( window_, true );
      break;
  }
}

CursorMode SDLInputService::CurrentCursorMode() const {
  return cursorMode_;
}

void SDLInputService::StartTextInput() {
  textInputActive_ = true;
  if ( window_ != nullptr )
    SDL_StartTextInput( window_ );
}

void SDLInputService::StopTextInput() {
  textInputActive_ = false;
  if ( window_ != nullptr )
    SDL_StopTextInput( window_ );
}

bool SDLInputService::IsTextInputActive() const {
  return textInputActive_;
}

size_t SDLInputService::IndexOf( Key key ) {
  const auto index = static_cast<size_t>( key );
  if ( key == Key::Unknown || index >= KEY_COUNT )
    util::Fail( "Key {} is not a valid key.", index );

  return index;
}

size_t SDLInputService::IndexOf( MouseButton button ) {
  const auto index = static_cast<size_t>( button );
  if ( index >= MOUSE_BUTTON_COUNT )
    util::Fail( "Mouse button {} is not a valid button.", index );

  return index;
}

}
