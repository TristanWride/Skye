#include "skye/input/InputCodes.hpp"
#include "skye/sdl/SDLInputCodes.hpp"

#include <SDL3/SDL.h>
#include <gtest/gtest.h>

#include <cstddef>
#include <optional>
#include <set>

namespace {

using skye::input::Key;
using skye::input::KEY_COUNT;
using skye::input::MOUSE_BUTTON_COUNT;
using skye::input::MouseButton;

}

TEST( SDLInputCodesTest, EveryKeyRoundTrips ) {
  auto scancodes = std::set<int>{};
  for ( size_t i = 1; i < KEY_COUNT; ++i ) {
    const auto key      = static_cast<Key>( i );
    const int  scancode = skye::sdl::SDLScancodeFromKey( key );
    EXPECT_NE( scancode, SDL_SCANCODE_UNKNOWN ) << "key " << i;
    EXPECT_EQ( skye::sdl::KeyFromSDLScancode( scancode ), key ) << "key " << i;
    EXPECT_TRUE( scancodes.insert( scancode ).second ) << "key " << i;
  }
}

TEST( SDLInputCodesTest, MatchesSDLScancodes ) {
  EXPECT_EQ( skye::sdl::SDLScancodeFromKey( Key::A ), SDL_SCANCODE_A );
  EXPECT_EQ( skye::sdl::SDLScancodeFromKey( Key::Num0 ), SDL_SCANCODE_0 );
  EXPECT_EQ( skye::sdl::SDLScancodeFromKey( Key::Enter ), SDL_SCANCODE_RETURN );
  EXPECT_EQ( skye::sdl::SDLScancodeFromKey( Key::LeftSuper ), SDL_SCANCODE_LGUI );
  EXPECT_EQ( skye::sdl::SDLScancodeFromKey( Key::KeypadEnter ), SDL_SCANCODE_KP_ENTER );
  EXPECT_EQ( skye::sdl::KeyFromSDLScancode( SDL_SCANCODE_F12 ), Key::F12 );
  EXPECT_EQ( skye::sdl::KeyFromSDLScancode( SDL_SCANCODE_RALT ), Key::RightAlt );
}

TEST( SDLInputCodesTest, UnknownCodesMapToNothing ) {
  EXPECT_EQ( skye::sdl::SDLScancodeFromKey( Key::Unknown ), SDL_SCANCODE_UNKNOWN );
  EXPECT_EQ( skye::sdl::SDLScancodeFromKey( Key::Count ), SDL_SCANCODE_UNKNOWN );
  EXPECT_EQ( skye::sdl::KeyFromSDLScancode( SDL_SCANCODE_UNKNOWN ), Key::Unknown );
  EXPECT_EQ( skye::sdl::KeyFromSDLScancode( SDL_SCANCODE_MUTE ), Key::Unknown );
  EXPECT_EQ( skye::sdl::KeyFromSDLScancode( -1 ), Key::Unknown );
  EXPECT_EQ( skye::sdl::KeyFromSDLScancode( SDL_SCANCODE_COUNT ), Key::Unknown );
}

TEST( SDLInputCodesTest, EveryButtonRoundTrips ) {
  for ( size_t i = 0; i < MOUSE_BUTTON_COUNT; ++i ) {
    const auto button = static_cast<MouseButton>( i );
    EXPECT_EQ( skye::sdl::MouseButtonFromSDL( skye::sdl::SDLButtonFromMouseButton( button ) ), button ) << "button " << i;
  }

  EXPECT_EQ( skye::sdl::SDLButtonFromMouseButton( MouseButton::Left ), SDL_BUTTON_LEFT );
  EXPECT_EQ( skye::sdl::SDLButtonFromMouseButton( MouseButton::Right ), SDL_BUTTON_RIGHT );
  EXPECT_EQ( skye::sdl::SDLButtonFromMouseButton( MouseButton::Middle ), SDL_BUTTON_MIDDLE );
  EXPECT_EQ( skye::sdl::SDLButtonFromMouseButton( static_cast<MouseButton>( 9 ) ), 0 );
  EXPECT_EQ( skye::sdl::MouseButtonFromSDL( 0 ), std::nullopt );
  EXPECT_EQ( skye::sdl::MouseButtonFromSDL( 9 ), std::nullopt );
}
