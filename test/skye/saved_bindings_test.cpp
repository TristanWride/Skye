#include "skye/Ini.hpp"
#include "skye/Util.hpp"
#include "skye/input/InputBinding.hpp"
#include "skye/input/InputCodes.hpp"
#include "skye/input/InputEvent.hpp"
#include "skye/input/SavedBindings.hpp"
#include "skye/testing/ExpectFailure.hpp"

#include <gtest/gtest.h>

#include <string>
#include <string_view>
#include <vector>

namespace {

using skye::input::ActionBinding;
using skye::input::Key;
using skye::input::MouseButton;
using skye::input::ParseSavedBindings;
using skye::input::SavedBinding;
using skye::input::SavedBindingKind;
using skye::input::StateBinding;
using skye::input::Trigger;
using skye::util::Failure;

using Bindings = std::vector<SavedBinding>;

}

TEST( SavedBindingsTest, ReadsActionAndStateBindings ) {
  EXPECT_EQ( ParseSavedBindings( "mouse_left, f" ), ( Bindings{ { MouseButton::Left }, { Key::F } } ) );
  EXPECT_EQ( ParseSavedBindings( "left_ctrl, left_ctrl:released, q:pressed" ), ( Bindings{ { Key::LeftCtrl }, { Key::LeftCtrl, SavedBindingKind::Release }, { Key::Q, SavedBindingKind::Press } } ) );
  EXPECT_EQ( ParseSavedBindings( "d:1, a:-1, right:0.5, left:-1e-07" ), ( Bindings{ { Key::D, SavedBindingKind::Value, 1.0f }, { Key::A, SavedBindingKind::Value, -1.0f }, { Key::Right, SavedBindingKind::Value, 0.5f }, { Key::Left, SavedBindingKind::Value, -1e-7f } } ) );

  // Spacing around bindings does not matter.
  EXPECT_EQ( ParseSavedBindings( "  a ,b\t,  c:2 " ), ( Bindings{ { Key::A }, { Key::B }, { Key::C, SavedBindingKind::Value, 2.0f } } ) );
}

TEST( SavedBindingsTest, AnEmptyListMeansUnbound ) {
  EXPECT_EQ( ParseSavedBindings( "" ), Bindings{} );
  EXPECT_EQ( ParseSavedBindings( " \t " ), Bindings{} );
}

TEST( SavedBindingsTest, MalformedListsSayWhy ) {
  for ( const std::string_view text : { "banana", "a, , b", "a,", ",a", "space:sideways", "d:nan", "d:inf", "d:1x", "d:", ":1", "A", "key:a", "a b" } ) {
    const auto result = ParseSavedBindings( text );
    ASSERT_FALSE( result ) << text;
    EXPECT_FALSE( result.error().empty() ) << text;
  }
}

TEST( SavedBindingsTest, WritesWhatItReads ) {
  const auto        bindings = Bindings{ { MouseButton::X1 }, { Key::F, SavedBindingKind::Release }, { Key::D, SavedBindingKind::Value, 0.25f }, { Key::Keypad0, SavedBindingKind::Value, -1e-7f } };
  const std::string text     = FormatSavedBindings( bindings );
  EXPECT_EQ( text, "mouse_x1, f:released, d:0.25, keypad_0:-1e-07" );
  EXPECT_EQ( ParseSavedBindings( text ), bindings );

  // Press is the plain form; empty lists write nothing.
  EXPECT_EQ( FormatSavedBindings( Bindings{ { Key::Space, SavedBindingKind::Press } } ), "space" );
  EXPECT_EQ( FormatSavedBindings( Bindings{} ), "" );
}

TEST( SavedBindingsTest, ValuesReadBackExactly ) {
  for ( const float value : { 0.1f, -0.3f, 1.0f / 3.0f, 123456.789f, 1e-30f, -0.0f } ) {
    const std::string text   = FormatSavedBindings( Bindings{ { Key::D, SavedBindingKind::Value, value } } );
    const auto        parsed = ParseSavedBindings( text );
    ASSERT_TRUE( parsed ) << text;
    EXPECT_EQ( parsed->at( 0 ).value, value ) << text;
  }
}

TEST( SavedBindingsTest, WrittenListsAreValidINIValues ) {
  const auto bindings = Bindings{ { Key::Grave }, { Key::Backslash, SavedBindingKind::Release }, { MouseButton::Middle, SavedBindingKind::Value, -2.5f } };
  EXPECT_NO_THROW( skye::ValidateIniValue( FormatSavedBindings( bindings ) ) );
}

TEST( SavedBindingsTest, ConvertsCurrentBindings ) {
  EXPECT_EQ( skye::input::ToSavedBindings( std::vector<ActionBinding>{ { Key::E, Trigger::Pressed }, { Key::E, Trigger::Released } } ), ( Bindings{ { Key::E, SavedBindingKind::Press }, { Key::E, SavedBindingKind::Release } } ) );
  EXPECT_EQ( skye::input::ToSavedBindings( std::vector<StateBinding>{ { Key::A, -1.0f } } ), ( Bindings{ { Key::A, SavedBindingKind::Value, -1.0f } } ) );
}

TEST( SavedBindingsTest, ControlsWithoutNamesCannotBeWritten ) {
  EXPECT_FAILURE( FormatSavedBindings( Bindings{ { Key::Unknown } } ) );
}
