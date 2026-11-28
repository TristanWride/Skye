#include "skye/sdl/SDLInputService.hpp"

#include <SDL3/SDL.h>

#include <optional>
#include <utility>

namespace skye::input {

namespace {

// Returns the key first + offset, for runs of keys that are contiguous in both Skye and SDL.
[[nodiscard]] Key Offset( Key first, int offset ) {
  return static_cast<Key>( static_cast<int>( first ) + offset );
}

static_assert( static_cast<int>( Key::Z ) - static_cast<int>( Key::A ) == SDL_SCANCODE_Z - SDL_SCANCODE_A );
static_assert( static_cast<int>( Key::Num9 ) - static_cast<int>( Key::Num1 ) == SDL_SCANCODE_9 - SDL_SCANCODE_1 );
static_assert( static_cast<int>( Key::F12 ) - static_cast<int>( Key::F1 ) == SDL_SCANCODE_F12 - SDL_SCANCODE_F1 );
static_assert( static_cast<int>( Key::Keypad9 ) - static_cast<int>( Key::Keypad1 ) == SDL_SCANCODE_KP_9 - SDL_SCANCODE_KP_1 );

// Returns the Skye key for an SDL scancode, or Key::Unknown if Skye has none.
[[nodiscard]] Key KeyFromScancode( SDL_Scancode scancode ) {
  if ( scancode >= SDL_SCANCODE_A && scancode <= SDL_SCANCODE_Z )
    return Offset( Key::A, scancode - SDL_SCANCODE_A );
  if ( scancode >= SDL_SCANCODE_1 && scancode <= SDL_SCANCODE_9 )
    return Offset( Key::Num1, scancode - SDL_SCANCODE_1 );
  if ( scancode >= SDL_SCANCODE_F1 && scancode <= SDL_SCANCODE_F12 )
    return Offset( Key::F1, scancode - SDL_SCANCODE_F1 );
  if ( scancode >= SDL_SCANCODE_KP_1 && scancode <= SDL_SCANCODE_KP_9 )
    return Offset( Key::Keypad1, scancode - SDL_SCANCODE_KP_1 );

  switch ( scancode ) {
    case SDL_SCANCODE_0:
      return Key::Num0;
    case SDL_SCANCODE_UP:
      return Key::Up;
    case SDL_SCANCODE_DOWN:
      return Key::Down;
    case SDL_SCANCODE_LEFT:
      return Key::Left;
    case SDL_SCANCODE_RIGHT:
      return Key::Right;
    case SDL_SCANCODE_SPACE:
      return Key::Space;
    case SDL_SCANCODE_RETURN:
      return Key::Enter;
    case SDL_SCANCODE_ESCAPE:
      return Key::Escape;
    case SDL_SCANCODE_TAB:
      return Key::Tab;
    case SDL_SCANCODE_BACKSPACE:
      return Key::Backspace;
    case SDL_SCANCODE_DELETE:
      return Key::Delete;
    case SDL_SCANCODE_INSERT:
      return Key::Insert;
    case SDL_SCANCODE_HOME:
      return Key::Home;
    case SDL_SCANCODE_END:
      return Key::End;
    case SDL_SCANCODE_PAGEUP:
      return Key::PageUp;
    case SDL_SCANCODE_PAGEDOWN:
      return Key::PageDown;
    case SDL_SCANCODE_CAPSLOCK:
      return Key::CapsLock;
    case SDL_SCANCODE_LSHIFT:
      return Key::LeftShift;
    case SDL_SCANCODE_RSHIFT:
      return Key::RightShift;
    case SDL_SCANCODE_LCTRL:
      return Key::LeftCtrl;
    case SDL_SCANCODE_RCTRL:
      return Key::RightCtrl;
    case SDL_SCANCODE_LALT:
      return Key::LeftAlt;
    case SDL_SCANCODE_RALT:
      return Key::RightAlt;
    case SDL_SCANCODE_LGUI:
      return Key::LeftSuper;
    case SDL_SCANCODE_RGUI:
      return Key::RightSuper;
    case SDL_SCANCODE_MINUS:
      return Key::Minus;
    case SDL_SCANCODE_EQUALS:
      return Key::Equals;
    case SDL_SCANCODE_LEFTBRACKET:
      return Key::LeftBracket;
    case SDL_SCANCODE_RIGHTBRACKET:
      return Key::RightBracket;
    case SDL_SCANCODE_BACKSLASH:
      return Key::Backslash;
    case SDL_SCANCODE_SEMICOLON:
      return Key::Semicolon;
    case SDL_SCANCODE_APOSTROPHE:
      return Key::Apostrophe;
    case SDL_SCANCODE_GRAVE:
      return Key::Grave;
    case SDL_SCANCODE_COMMA:
      return Key::Comma;
    case SDL_SCANCODE_PERIOD:
      return Key::Period;
    case SDL_SCANCODE_SLASH:
      return Key::Slash;
    case SDL_SCANCODE_KP_0:
      return Key::Keypad0;
    case SDL_SCANCODE_KP_PLUS:
      return Key::KeypadPlus;
    case SDL_SCANCODE_KP_MINUS:
      return Key::KeypadMinus;
    case SDL_SCANCODE_KP_MULTIPLY:
      return Key::KeypadMultiply;
    case SDL_SCANCODE_KP_DIVIDE:
      return Key::KeypadDivide;
    case SDL_SCANCODE_KP_PERIOD:
      return Key::KeypadPeriod;
    case SDL_SCANCODE_KP_ENTER:
      return Key::KeypadEnter;
    default:
      return Key::Unknown;
  }
}

// Returns the Skye button for an SDL button index, or nothing if Skye has none.
[[nodiscard]] std::optional<MouseButton> ButtonFromSDL( Uint8 button ) {
  switch ( button ) {
    case SDL_BUTTON_LEFT:
      return MouseButton::Left;
    case SDL_BUTTON_RIGHT:
      return MouseButton::Right;
    case SDL_BUTTON_MIDDLE:
      return MouseButton::Middle;
    case SDL_BUTTON_X1:
      return MouseButton::X1;
    case SDL_BUTTON_X2:
      return MouseButton::X2;
    default:
      return std::nullopt;
  }
}

}

SDLInputService::SDLInputService( SDL_Window * window )
  : window_{ window } {}

bool SDLInputService::ProcessEvent( const SDL_Event & event ) {
  switch ( event.type ) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP: {
      if ( event.key.repeat ) return true;

      const Key key = KeyFromScancode( event.key.scancode );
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

      const std::optional<MouseButton> button = ButtonFromSDL( event.button.button );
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

}
