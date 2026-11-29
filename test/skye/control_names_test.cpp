#include "skye/Util.hpp"
#include "skye/input/ControlNames.hpp"
#include "skye/input/InputCodes.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <variant>
#include <vector>

namespace {

using skye::input::Control;
using skye::input::ControlDisplayName;
using skye::input::ControlName;
using skye::input::FindControl;
using skye::input::Key;
using skye::input::KEY_COUNT;
using skye::input::MOUSE_BUTTON_COUNT;
using skye::input::MouseButton;
using skye::util::Failure;

// Returns every named control: every key but Unknown, then every mouse button.
std::vector<Control> NamedControls() {
  auto controls = std::vector<Control>{};
  for ( size_t key = 1; key < KEY_COUNT; ++key )
    controls.emplace_back( static_cast<Key>( key ) );
  for ( size_t button = 0; button < MOUSE_BUTTON_COUNT; ++button )
    controls.emplace_back( static_cast<MouseButton>( button ) );
  return controls;
}

// Returns whether the name has only the characters stable names may have.
bool IsStableName( std::string_view name ) {
  return !name.empty() && std::ranges::all_of( name, []( char c ) { return ( c >= 'a' && c <= 'z' ) || ( c >= '0' && c <= '9' ) || c == '_'; } );
}

}

TEST( ControlNamesTest, EveryControlHasAUniqueStableName ) {
  auto names = std::set<std::string, std::less<>>{};
  for ( const Control control : NamedControls() ) {
    const std::string_view name = ControlName( control );
    EXPECT_TRUE( IsStableName( name ) ) << name;
    EXPECT_TRUE( names.emplace( name ).second ) << name << " is used twice";
  }
  EXPECT_EQ( names.size(), KEY_COUNT - 1 + MOUSE_BUTTON_COUNT );
}

TEST( ControlNamesTest, EveryControlHasAUniqueDisplayName ) {
  auto names = std::set<std::string, std::less<>>{};
  for ( const Control control : NamedControls() ) {
    const std::string_view name = ControlDisplayName( control );
    EXPECT_FALSE( name.empty() ) << ControlName( control );
    EXPECT_TRUE( names.emplace( name ).second ) << name << " is used twice";
  }
}

TEST( ControlNamesTest, NamesRoundTrip ) {
  for ( const Control control : NamedControls() )
    EXPECT_EQ( FindControl( ControlName( control ) ), control ) << ControlName( control );
}

TEST( ControlNamesTest, OnlyMouseButtonsAreNamedMouse ) {
  for ( const Control control : NamedControls() )
    EXPECT_EQ( ControlName( control ).starts_with( "mouse_" ), std::holds_alternative<MouseButton>( control ) ) << ControlName( control );
}

TEST( ControlNamesTest, NamesMatchTheirControls ) {
  // Spread through the tables, so a name out of step with the enums shows.
  const auto expected = std::vector<std::tuple<Control, std::string_view, std::string_view>>{
    { Key::A, "a", "A" },
    { Key::Z, "z", "Z" },
    { Key::Num1, "num1", "1" },
    { Key::F12, "f12", "F12" },
    { Key::Left, "left", "Left Arrow" },
    { Key::Space, "space", "Space" },
    { Key::CapsLock, "caps_lock", "Caps Lock" },
    { Key::LeftShift, "left_shift", "Left Shift" },
    { Key::RightSuper, "right_super", "Right Super" },
    { Key::Slash, "slash", "/" },
    { Key::Keypad0, "keypad_0", "Keypad 0" },
    { Key::KeypadEnter, "keypad_enter", "Keypad Enter" },
    { MouseButton::Left, "mouse_left", "Left Mouse Button" },
    { MouseButton::Middle, "mouse_middle", "Middle Mouse Button" },
    { MouseButton::X2, "mouse_x2", "Mouse Button 5" },
  };
  for ( const auto & [control, name, displayName] : expected ) {
    EXPECT_EQ( ControlName( control ), name );
    EXPECT_EQ( ControlDisplayName( control ), displayName );
  }
}

TEST( ControlNamesTest, UnknownNamesFindNothing ) {
  for ( const std::string_view name : { "", "A", "Space", "key:a", "mouse", "left mouse", " a", "unknown" } )
    EXPECT_EQ( FindControl( name ), std::nullopt ) << name;
}

TEST( ControlNamesTest, ControlsWithoutNamesFail ) {
  EXPECT_THROW( std::ignore = ControlName( Key::Unknown ), Failure );
  EXPECT_THROW( std::ignore = ControlName( Key::Count ), Failure );
  EXPECT_THROW( std::ignore = ControlDisplayName( Key::Unknown ), Failure );
  EXPECT_THROW( std::ignore = ControlName( static_cast<MouseButton>( MOUSE_BUTTON_COUNT ) ), Failure );
  EXPECT_THROW( std::ignore = ControlDisplayName( static_cast<MouseButton>( 9 ) ), Failure );
}
