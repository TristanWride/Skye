#include "skye/Config.hpp"
#include "skye/Ini.hpp"
#include "skye/Options.hpp"
#include "skye/OptionsConfig.hpp"
#include "skye/testing/ExpectFailure.hpp"
#include "skye/testing/FakeOptions.hpp"
#include "skye/testing/MockStorage.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace {

using skye::BoolDomain;
using skye::ChoiceDomain;
using skye::ConfigHandler;
using skye::ConfigManager;
using skye::FloatDomain;
using skye::IntDomain;
using skye::OptionChoice;
using skye::OptionDescriptor;
using skye::OptionValue;
using skye::testing::FakeOptions;
using skye::testing::MockStorage;

constexpr auto CONFIG_NAME = "graphics.test";
constexpr auto CONFIG_PATH = "config/graphics/test.ini";

/// Options as a backend might describe them, by ID: antialiasing (this device supports up to 4x), vsync, render scale
/// and a frame rate limit.
const auto DESCRIPTORS = std::vector<OptionDescriptor>{
  {
    .text         = { .key = "antialiasing", .label = "Display.Antialiasing" },
    .domain       = ChoiceDomain{ .choices = { { .key = "off", .label = "Off" }, { .key = "msaa2", .label = "MSAA 2x" }, { .key = "msaa4", .label = "MSAA 4x" } } },
    .defaultValue = OptionChoice{ 2 },
  },
  { .text = { .key = "vsync", .label = "Display.Vertical Sync" }, .domain = BoolDomain{}, .defaultValue = true },
  { .text = { .key = "render_scale", .label = "Display.Render Scale" }, .domain = FloatDomain{ .min = 0.5, .max = 2 }, .defaultValue = 1.0 },
  { .text = { .key = "fps_limit", .label = "Display.Frame Rate Limit" }, .domain = IntDomain{ .min = 30, .max = 240 }, .defaultValue = int64_t{ 60 } },
};

constexpr skye::OptionID ANTIALIASING = 0;
constexpr skye::OptionID VSYNC        = 1;
constexpr skye::OptionID RENDER_SCALE = 2;
constexpr skye::OptionID FPS_LIMIT    = 3;

/// Every option changed from its default, as saved.
constexpr auto EVERYTHING_CHANGED = "antialiasing = off\n"
                                    "vsync = false\n"
                                    "render_scale = 0.75\n"
                                    "fps_limit = 144\n";

/// Each test has storage, a config manager over it and options.
class OptionsConfigTest : public ::testing::Test {
protected:
  MockStorage   storage;
  ConfigManager config{ storage };
  FakeOptions   options{ DESCRIPTORS };

  /// Returns a handler for the test's config file, reading it as it is now.
  ConfigHandler Handler() {
    return config.HandlerFor( CONFIG_NAME );
  }

  /// Expects every option to have its default value.
  void ExpectDefaults() {
    for ( size_t option = 0; option < DESCRIPTORS.size(); ++option )
      EXPECT_EQ( options.Get( static_cast<skye::OptionID>( option ) ), DESCRIPTORS[option].defaultValue ) << DESCRIPTORS[option].text.key;
  }

  /// Changes every option from its default.
  void ChangeEverything() {
    options.Set( ANTIALIASING, OptionChoice{ 0 } );
    options.Set( VSYNC, false );
    options.Set( RENDER_SCALE, 0.75 );
    options.Set( FPS_LIMIT, int64_t{ 144 } );
  }
};

}

TEST_F( OptionsConfigTest, SavesEveryOptionThatDiffersFromItsDefault ) {
  ConfigHandler handler = Handler();
  ChangeEverything();
  ASSERT_TRUE( skye::SaveOptions( options, handler ) );
  EXPECT_EQ( storage.FileContents( CONFIG_PATH ), EVERYTHING_CHANGED );
}

TEST_F( OptionsConfigTest, LeavesOptionsAtTheirDefaultsOut ) {
  ConfigHandler handler = Handler();
  options.Set( VSYNC, false );
  options.Set( FPS_LIMIT, int64_t{ 60 } ); // Set, but to the default.
  ASSERT_TRUE( skye::SaveOptions( options, handler ) );
  EXPECT_EQ( storage.FileContents( CONFIG_PATH ), "vsync = false\n" );

  // With nothing changed, the file is empty.
  options.Set( VSYNC, true );
  ASSERT_TRUE( skye::SaveOptions( options, handler ) );
  EXPECT_EQ( storage.FileContents( CONFIG_PATH ), "" );
}

TEST_F( OptionsConfigTest, LoadsWhatItSaved ) {
  {
    ConfigHandler handler = Handler();
    ChangeEverything();
    ASSERT_TRUE( skye::SaveOptions( options, handler ) );
  }

  auto          fresh   = FakeOptions{ DESCRIPTORS };
  ConfigHandler handler = Handler();
  EXPECT_TRUE( skye::LoadOptions( fresh, handler ).empty() );
  for ( size_t option = 0; option < DESCRIPTORS.size(); ++option )
    EXPECT_EQ( fresh.Get( static_cast<skye::OptionID>( option ) ), options.Get( static_cast<skye::OptionID>( option ) ) );
}

TEST_F( OptionsConfigTest, LoadsNothingWithoutAFile ) {
  ConfigHandler handler = Handler();
  EXPECT_TRUE( skye::LoadOptions( options, handler ).empty() );
  ExpectDefaults();
  EXPECT_EQ( options.SetCount(), 0u );
  EXPECT_EQ( storage.FileCount(), 0u ); // Loading never writes.
}

TEST_F( OptionsConfigTest, LeavesOptionsTheFileLeavesOutAsTheyAre ) {
  storage.PutFile( CONFIG_PATH, "vsync = false\n" );
  options.Set( FPS_LIMIT, int64_t{ 30 } );

  EXPECT_TRUE( skye::LoadOptions( options, Handler() ).empty() );
  EXPECT_EQ( options.Get( VSYNC ), OptionValue{ false } );
  EXPECT_EQ( options.Get( ANTIALIASING ), DESCRIPTORS[ANTIALIASING].defaultValue );
  EXPECT_EQ( options.Get( FPS_LIMIT ), OptionValue{ int64_t{ 30 } } );
}

TEST_F( OptionsConfigTest, SavesNothingUntilAskedTo ) {
  ConfigHandler handler = Handler();
  ChangeEverything();
  EXPECT_EQ( storage.WriteCount(), 0u );

  ASSERT_TRUE( skye::SaveOptions( options, handler ) );
  EXPECT_EQ( storage.WriteCount(), 1u );
}

TEST_F( OptionsConfigTest, IgnoresAndReportsWhatItCannotLoad ) {
  storage.PutFile( CONFIG_PATH, "antialiasing = msaa8\n"      // Not supported on this device.
                                "vsync = yes\n"               // Not a bool.
                                "render_scale = 9\n"          // Out of range.
                                "fps_limit = 120\n"           // Fine.
                                "fps_limit = lots\n"          // A repeat, which the handler skips.
                                "bloom = true\n"              // No such option.
                                "this line is not an entry\n" // Malformed.
                                "[graphics.unknown]\n"        // Config files have no sections.
                                "anything = goes\n" );

  const std::vector<std::string> messages = skye::LoadOptions( options, Handler() );
  EXPECT_EQ( messages.size(), 8u ); // The repeat, the malformed line, the section, and five ignored entries.
  for ( const std::string & message : messages )
    EXPECT_TRUE( message.contains( CONFIG_PATH ) || message.contains( CONFIG_NAME ) ) << message;
  ExpectDefaults();
}

TEST_F( OptionsConfigTest, ASavedChoiceThisDeviceDoesNotOfferResetsToTheDefaultAndIsReported ) {
  ChangeEverything();
  storage.PutFile( CONFIG_PATH, "antialiasing = msaa8\n" );

  const std::vector<std::string> messages = skye::LoadOptions( options, Handler() );
  ASSERT_EQ( messages.size(), 1u );
  EXPECT_TRUE( messages[0].contains( "msaa8" ) ) << messages[0];
  EXPECT_EQ( options.Get( ANTIALIASING ), DESCRIPTORS[ANTIALIASING].defaultValue );
}

TEST_F( OptionsConfigTest, SurvivesAFileOfGarbage ) {
  storage.PutFile( CONFIG_PATH, std::string{ "\x00\xFF[[[\n=\n\r\r\n]]]", 14 } );
  ConfigHandler handler = Handler();

  EXPECT_NO_FAILURE( skye::LoadOptions( options, handler ) );
  ExpectDefaults();

  // Saving afterwards writes a clean file.
  ChangeEverything();
  ASSERT_TRUE( skye::SaveOptions( options, handler ) );
  EXPECT_TRUE( skye::ParseIni( storage.FileContents( CONFIG_PATH ) ).problems.empty() );
}

TEST_F( OptionsConfigTest, RestoresDefaultsAndRemovesTheFile ) {
  storage.PutFile( "config/controls.ini", "jump = space\n" );
  {
    ConfigHandler handler = Handler();
    ChangeEverything();
    ASSERT_TRUE( skye::SaveOptions( options, handler ) );

    ChangeEverything();
    ASSERT_TRUE( skye::RestoreDefaultOptions( options, handler ) );
    ExpectDefaults();
    EXPECT_FALSE( storage.HasFile( CONFIG_PATH ) );
    EXPECT_TRUE( storage.HasFile( "config/controls.ini" ) ); // Other systems' files stay.
    EXPECT_TRUE( handler.Pairs().empty() );
  }

  // So the defaults come back after a restart too.
  EXPECT_TRUE( skye::LoadOptions( options, Handler() ).empty() );
  ExpectDefaults();
}

TEST_F( OptionsConfigTest, ReturnsStorageFailuresAndStillResets ) {
  ConfigHandler handler = Handler();
  ChangeEverything();
  storage.FailWrites( true );
  storage.FailRemoves( true );

  EXPECT_FALSE( skye::SaveOptions( options, handler ) );
  EXPECT_FALSE( storage.HasFile( CONFIG_PATH ) );

  EXPECT_FALSE( skye::RestoreDefaultOptions( options, handler ) );
  ExpectDefaults();
}
