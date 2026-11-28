#include "skye/sdl/SDLInputService.hpp"

#include "skye/Util.hpp"
#include "skye/sdl/SDLInputCodes.hpp"

#include <SDL3/SDL.h>

#include <optional>
#include <utility>

namespace skye::input {

SDLInputService::SDLInputService( SDL_Window * window )
  : window_{ window } {}

bool SDLInputService::ProcessEvent( const SDL_Event & event ) {
  switch ( event.type ) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP: {
      if ( event.key.repeat ) return true;

      const Key key = KeyFromSDLScancode( event.key.scancode );
      if ( key == Key::Unknown ) return true;

      pending_.events.push_back( RawInputEvent{
        .type      = event.type == SDL_EVENT_KEY_DOWN ? RawInputType::KeyDown : RawInputType::KeyUp,
        .key       = key,
        .timestamp = event.key.timestamp,
      } );
      return true;
    }

    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      mousePosition_ = Vec2{ event.button.x, event.button.y };

      const std::optional<MouseButton> button = MouseButtonFromSDL( event.button.button );
      if ( !button ) return true;

      pending_.events.push_back( RawInputEvent{
        .type      = event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ? RawInputType::MouseButtonDown : RawInputType::MouseButtonUp,
        .button    = *button,
        .timestamp = event.button.timestamp,
      } );
      return true;
    }

    case SDL_EVENT_MOUSE_MOTION:
      mousePosition_ = Vec2{ event.motion.x, event.motion.y };
      pending_.mouseDelta.x += event.motion.xrel;
      pending_.mouseDelta.y += event.motion.yrel;
      return true;

    case SDL_EVENT_MOUSE_WHEEL: {
      // Flipped wheels report reversed values; undo that so scrolling means the same everywhere.
      const float sign = event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1.0f : 1.0f;
      pending_.wheelDelta.x += sign * event.wheel.x;
      pending_.wheelDelta.y += sign * event.wheel.y;
      return true;
    }

    case SDL_EVENT_TEXT_INPUT:
      if ( event.text.text != nullptr )
        pending_.text.append( event.text.text );
      return true;

    default:
      return false;
  }
}

void SDLInputService::TakeFrame( InputFrame & out ) {
  out.Clear();
  std::swap( out, pending_ );
  out.timestamp = SDL_GetTicksNS();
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
  return mousePosition_;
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
