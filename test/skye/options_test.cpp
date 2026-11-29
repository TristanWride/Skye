#include "skye/MenuText.hpp"
#include "skye/Options.hpp"
#include "skye/Util.hpp"
#include "skye/testing/ExpectFailure.hpp"
#include "skye/testing/FakeOptions.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using skye::BoolDomain;
using skye::ChoiceDomain;
using skye::FloatDomain;
using skye::IntDomain;
using skye::MenuText;
using skye::OptionChoice;
using skye::OptionDescriptor;
using skye::OptionID;
using skye::OptionSet;
using skye::OptionType;
using skye::OptionValue;
using skye::testing::FakeOptions;
using skye::util::Failure;

// One option of each type.
const auto VSYNC = OptionDescriptor{
  .text         = { .key = "vsync", .label = "Display.Vertical Sync" },
  .domain       = BoolDomain{},
  .defaultValue = true,
};
const auto FPS_LIMIT = OptionDescriptor{
  .text         = { .key = "fps_limit", .label = "Display.Frame Rate Limit" },
  .domain       = IntDomain{ .min = 30, .max = 240 },
  .defaultValue = int64_t{ 60 },
};
const auto RENDER_SCALE = OptionDescriptor{
  .text         = { .key = "render_scale", .label = "Display.Advanced.Render Scale" },
  .domain       = FloatDomain{ .min = 0.25, .max = 2 },
  .defaultValue = 1.0,
};
const auto ANTIALIASING = OptionDescriptor{
  .text         = { .key = "antialiasing", .label = "Display.Antialiasing" },
  .domain       = ChoiceDomain{ .choices = { { .key = "off", .label = "Off" }, { .key = "msaa2", .label = "MSAA 2x" }, { .key = "msaa4", .label = "MSAA 4x" } } },
  .defaultValue = OptionChoice{ 2 },
};

const auto ALL = std::vector{ VSYNC, FPS_LIMIT, RENDER_SCALE, ANTIALIASING };

// Returns the descriptor with its default replaced.
OptionDescriptor WithDefault( OptionDescriptor descriptor, OptionValue value ) {
  descriptor.defaultValue = value;
  return descriptor;
}

}

TEST( MenuTextTest, AcceptsKeysAndDottedLabels ) {
  EXPECT_NO_THROW( skye::ValidateMenuText( { .key = "antialiasing", .label = "Display.Antialiasing" } ) );
  EXPECT_NO_THROW( skye::ValidateMenuText( { .key = "character.fire_weapon", .label = "Character.Fire Weapon" } ) );
  EXPECT_NO_THROW( skye::ValidateMenuText( { .key = "a-1.B_2", .label = "Undotted" } ) );
  EXPECT_NO_THROW( skye::ValidateMenuText( { .key = "msaa4", .label = "MSAA 4x." }, false ) ); // Choices' labels are not split.
}

TEST( MenuTextTest, RejectsBadKeysAndLabels ) {
  for ( const std::string_view key : { "", ".a", "a.", "a..b", "a b", "a=b", "caf\xC3\xA9", "#a" } )
    EXPECT_THROW( skye::ValidateMenuKey( key ), Failure ) << key;

  EXPECT_THROW( skye::ValidateMenuText( { .key = "a", .label = "" } ), Failure );
  EXPECT_THROW( skye::ValidateMenuText( { .key = "a", .label = "" }, false ), Failure );
  for ( const std::string_view label : { "Display.", ".Display", "Display..Antialiasing" } )
    EXPECT_THROW( skye::ValidateMenuText( { .key = "a", .label = std::string{ label } } ), Failure ) << label;
}

TEST( OptionsTest, NamesTheTypes ) {
  EXPECT_EQ( skye::TypeOf( VSYNC.domain ), OptionType::Bool );
  EXPECT_EQ( skye::TypeOf( FPS_LIMIT.domain ), OptionType::Int );
  EXPECT_EQ( skye::TypeOf( RENDER_SCALE.domain ), OptionType::Float );
  EXPECT_EQ( skye::TypeOf( ANTIALIASING.domain ), OptionType::Choice );
  EXPECT_EQ( skye::TypeOf( OptionValue{ OptionChoice{ 1 } } ), OptionType::Choice );
  EXPECT_EQ( skye::TypeOf( OptionValue{ 2.0 } ), OptionType::Float );
}

TEST( OptionsTest, ValidatesValuesByTypeAndDomain ) {
  EXPECT_TRUE( skye::IsValidValue( VSYNC, false ) );
  EXPECT_FALSE( skye::IsValidValue( VSYNC, int64_t{ 1 } ) );

  EXPECT_TRUE( skye::IsValidValue( FPS_LIMIT, int64_t{ 30 } ) );
  EXPECT_TRUE( skye::IsValidValue( FPS_LIMIT, int64_t{ 240 } ) );
  EXPECT_FALSE( skye::IsValidValue( FPS_LIMIT, int64_t{ 29 } ) );
  EXPECT_FALSE( skye::IsValidValue( FPS_LIMIT, int64_t{ 241 } ) );
  EXPECT_FALSE( skye::IsValidValue( FPS_LIMIT, 60.0 ) );

  EXPECT_TRUE( skye::IsValidValue( RENDER_SCALE, 0.25 ) );
  EXPECT_TRUE( skye::IsValidValue( RENDER_SCALE, 2.0 ) );
  EXPECT_FALSE( skye::IsValidValue( RENDER_SCALE, 2.001 ) );
  EXPECT_FALSE( skye::IsValidValue( RENDER_SCALE, std::numeric_limits<double>::quiet_NaN() ) );

  EXPECT_TRUE( skye::IsValidValue( ANTIALIASING, OptionChoice{ 0 } ) );
  EXPECT_FALSE( skye::IsValidValue( ANTIALIASING, OptionChoice{ 3 } ) );
  EXPECT_FALSE( skye::IsValidValue( ANTIALIASING, true ) );
}

TEST( OptionsTest, ValidatesDescriptors ) {
  for ( const OptionDescriptor & descriptor : ALL )
    EXPECT_NO_THROW( skye::ValidateDescriptor( descriptor ) ) << descriptor.text.key;

  auto badKey      = VSYNC;
  badKey.text.key  = "bad key";
  auto badLabel    = VSYNC;
  badLabel.text    = { .key = "vsync", .label = "Display..Vsync" };
  auto inverted    = FPS_LIMIT;
  inverted.domain  = IntDomain{ .min = 10, .max = 5 };
  auto infinite    = RENDER_SCALE;
  infinite.domain  = FloatDomain{ .min = 0, .max = std::numeric_limits<double>::infinity() };
  auto noChoices   = ANTIALIASING;
  noChoices.domain = ChoiceDomain{};
  auto repeated    = ANTIALIASING;
  repeated.domain  = ChoiceDomain{ .choices = { { .key = "off", .label = "Off" }, { .key = "off", .label = "Also off" } } };
  auto badChoice   = ANTIALIASING;
  badChoice.domain = ChoiceDomain{ .choices = { { .key = "", .label = "Off" } } };

  for ( const OptionDescriptor & descriptor : { badKey, badLabel, inverted, infinite, noChoices, repeated, badChoice } )
    EXPECT_THROW( skye::ValidateDescriptor( descriptor ), Failure ) << descriptor.text.key;

  EXPECT_THROW( skye::ValidateDescriptor( WithDefault( VSYNC, int64_t{ 1 } ) ), Failure );
  EXPECT_THROW( skye::ValidateDescriptor( WithDefault( FPS_LIMIT, int64_t{ 1000 } ) ), Failure );
  EXPECT_THROW( skye::ValidateDescriptor( WithDefault( ANTIALIASING, OptionChoice{ 3 } ) ), Failure );
}

TEST( OptionsTest, FormatsValuesAsTheyAreSaved ) {
  EXPECT_EQ( skye::FormatOptionValue( VSYNC, true ), "true" );
  EXPECT_EQ( skye::FormatOptionValue( VSYNC, false ), "false" );
  EXPECT_EQ( skye::FormatOptionValue( FPS_LIMIT, int64_t{ 144 } ), "144" );
  EXPECT_EQ( skye::FormatOptionValue( RENDER_SCALE, 1.0 ), "1" );
  EXPECT_EQ( skye::FormatOptionValue( RENDER_SCALE, 0.75 ), "0.75" );
  EXPECT_EQ( skye::FormatOptionValue( RENDER_SCALE, 0.3 ), "0.3" );
  EXPECT_EQ( skye::FormatOptionValue( ANTIALIASING, OptionChoice{ 1 } ), "msaa2" );

  EXPECT_FAILURE( skye::FormatOptionValue( FPS_LIMIT, int64_t{ 1 } ) );
  EXPECT_FAILURE( skye::FormatOptionValue( VSYNC, OptionChoice{ 0 } ) );
}

TEST( OptionsTest, ParsesSavedValues ) {
  EXPECT_EQ( skye::ParseOptionValue( VSYNC, "true" ), OptionValue{ true } );
  EXPECT_EQ( skye::ParseOptionValue( VSYNC, "false" ), OptionValue{ false } );
  EXPECT_EQ( skye::ParseOptionValue( FPS_LIMIT, "144" ), OptionValue{ int64_t{ 144 } } );
  EXPECT_EQ( skye::ParseOptionValue( RENDER_SCALE, "0.75" ), OptionValue{ 0.75 } );
  EXPECT_EQ( skye::ParseOptionValue( RENDER_SCALE, "2" ), OptionValue{ 2.0 } );
  EXPECT_EQ( skye::ParseOptionValue( RENDER_SCALE, "1.50" ), OptionValue{ 1.5 } );
  EXPECT_EQ( skye::ParseOptionValue( RENDER_SCALE, "5e-1" ), OptionValue{ 0.5 } );
  EXPECT_EQ( skye::ParseOptionValue( ANTIALIASING, "msaa4" ), OptionValue{ OptionChoice{ 2 } } );
}

TEST( OptionsTest, ParsesNothingFromInvalidText ) {
  for ( const std::string_view text : { "", "True", "1", "yes", " true", "true " } )
    EXPECT_EQ( skye::ParseOptionValue( VSYNC, text ), std::nullopt ) << text;
  for ( const std::string_view text : { "", "60.0", "+60", "60fps", "0x3c", "29", "241", "99999999999999999999" } )
    EXPECT_EQ( skye::ParseOptionValue( FPS_LIMIT, text ), std::nullopt ) << text;
  for ( const std::string_view text : { "", "1,5", "nan", "inf", "0.1", "3", "1.0x" } )
    EXPECT_EQ( skye::ParseOptionValue( RENDER_SCALE, text ), std::nullopt ) << text;
  for ( const std::string_view text : { "", "MSAA4", "msaa8", "MSAA 4x", "2" } )
    EXPECT_EQ( skye::ParseOptionValue( ANTIALIASING, text ), std::nullopt ) << text;
}

TEST( OptionsTest, RoundTripsEveryValueThroughText ) {
  const auto values = std::vector<std::pair<OptionDescriptor, OptionValue>>{
    { VSYNC, false },
    { FPS_LIMIT, int64_t{ 30 } },
    { RENDER_SCALE, 0.1 + 0.2 + 0.7 },
    { RENDER_SCALE, 1.0 / 3.0 },
    { ANTIALIASING, OptionChoice{ 0 } },
  };
  for ( const auto & [descriptor, value] : values )
    EXPECT_EQ( skye::ParseOptionValue( descriptor, skye::FormatOptionValue( descriptor, value ) ), value ) << descriptor.text.key;
}

TEST( OptionSetTest, GivesIDsInOrderAndStartsAtTheDefaults ) {
  const auto set = OptionSet{ ALL };

  ASSERT_EQ( set.Descriptors().size(), ALL.size() );
  for ( size_t i = 0; i < ALL.size(); ++i ) {
    EXPECT_EQ( set.Descriptor( static_cast<OptionID>( i ) ), ALL[i] );
    EXPECT_EQ( set.Get( static_cast<OptionID>( i ) ), ALL[i].defaultValue );
  }
}

TEST( OptionSetTest, SetsValidValuesAndSaysWhetherTheyChanged ) {
  auto           set = OptionSet{ { FPS_LIMIT } };
  const OptionID id  = 0;

  EXPECT_TRUE( set.Set( id, int64_t{ 120 } ) );
  EXPECT_FALSE( set.Set( id, int64_t{ 120 } ) );
  EXPECT_EQ( set.Get( id ), OptionValue{ int64_t{ 120 } } );
}

TEST( OptionSetTest, FailsForUnknownIDsInvalidValuesAndRepeatedKeys ) {
  auto           set = OptionSet{ { ANTIALIASING } };
  const OptionID id  = 0;

  EXPECT_THROW( set.Set( id, OptionChoice{ 3 } ), Failure );
  EXPECT_THROW( set.Set( id, true ), Failure );
  EXPECT_THROW( set.Set( id + 1, OptionChoice{ 0 } ), Failure );
  EXPECT_FAILURE( set.Get( id + 1 ) );
  EXPECT_EQ( set.Get( id ), ANTIALIASING.defaultValue );
  EXPECT_EQ( set.Descriptors().size(), 1u );
}

TEST( OptionSetTest, FailsForInvalidDescriptorsAndRepeatedKeys ) {
  EXPECT_THROW( OptionSet( { ANTIALIASING, ANTIALIASING } ), Failure );
  EXPECT_THROW( OptionSet( { VSYNC, WithDefault( VSYNC, int64_t{ 0 } ) } ), Failure );
  EXPECT_THROW( OptionSet( { WithDefault( VSYNC, int64_t{ 0 } ) } ), Failure );
}

TEST( FakeOptionsTest, GetsAndSetsByID ) {
  auto options = FakeOptions{ ALL };
  ASSERT_EQ( options.Descriptors().size(), ALL.size() );

  options.Set( 0, false );
  options.Set( 3, OptionChoice{ 0 } );
  EXPECT_EQ( options.Get( 0 ), OptionValue{ false } );
  EXPECT_EQ( options.Get( 3 ), OptionValue{ OptionChoice{ 0 } } );
  EXPECT_EQ( options.SetCount(), 2u );

  EXPECT_THROW( options.Set( 1, int64_t{ 1 } ), Failure );
  EXPECT_THROW( options.Set( 4, true ), Failure );
  EXPECT_EQ( options.SetCount(), 2u );
}

TEST( FakeOptionsTest, FindsOptionsByKey ) {
  const auto options = FakeOptions{ ALL };

  EXPECT_EQ( skye::FindOption( options, "vsync" ), OptionID{ 0 } );
  EXPECT_EQ( skye::FindOption( options, "antialiasing" ), OptionID{ 3 } );
  EXPECT_EQ( skye::FindOption( options, "Display.Antialiasing" ), std::nullopt ); // Labels are not keys.
  EXPECT_EQ( skye::FindOption( options, "missing" ), std::nullopt );
}

TEST( FakeOptionsTest, ResetsToDefaults ) {
  auto options = FakeOptions{ ALL };
  options.Set( 0, false );
  options.Set( 1, int64_t{ 200 } );
  options.Set( 2, 0.5 );

  skye::ResetOptions( options );
  for ( size_t i = 0; i < ALL.size(); ++i )
    EXPECT_EQ( options.Get( static_cast<OptionID>( i ) ), ALL[i].defaultValue );
}
