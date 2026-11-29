#include "skye/Ini.hpp"
#include "skye/Options.hpp"
#include "skye/OptionsStore.hpp"
#include "skye/Util.hpp"
#include "skye/testing/FakeOptions.hpp"
#include "skye/testing/MockStorage.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <tuple>
#include <vector>

namespace {

using skye::BoolDomain;
using skye::ChoiceDomain;
using skye::FloatDomain;
using skye::IntDomain;
using skye::OptionChoice;
using skye::OptionDescriptor;
using skye::OptionsStore;
using skye::OptionValue;
using skye::testing::FakeOptions;
using skye::testing::MockStorage;
using skye::util::Failure;

constexpr auto SETTINGS_PATH = "graphics.ini";

// Options as a backend might describe them, by ID: antialiasing (this device supports up to 4x), vsync, render scale
// and a frame rate limit.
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

// Each test has storage, options and a store binding them to the section graphics.test of graphics.ini.
class OptionsStoreTest : public ::testing::Test {
protected:
  MockStorage  storage;
  FakeOptions  options{ DESCRIPTORS };
  OptionsStore store{ storage, SETTINGS_PATH, "graphics.test", options };

  // Expects every option to have its default value.
  void ExpectDefaults() {
    for ( size_t option = 0; option < DESCRIPTORS.size(); ++option )
      EXPECT_EQ( options.Get( static_cast<skye::OptionID>( option ) ), DESCRIPTORS[option].defaultValue ) << DESCRIPTORS[option].text.key;
  }

  // Changes every option from its default.
  void ChangeEverything() {
    options.Set( ANTIALIASING, OptionChoice{ 0 } );
    options.Set( VSYNC, false );
    options.Set( RENDER_SCALE, 0.75 );
    options.Set( FPS_LIMIT, int64_t{ 144 } );
  }
};

}

TEST_F( OptionsStoreTest, KnowsWhatItBinds ) {
  EXPECT_EQ( &store.GetOptions(), &options );
  EXPECT_EQ( store.Path(), SETTINGS_PATH );
  EXPECT_EQ( store.Section(), "graphics.test" );
  EXPECT_THROW( ( OptionsStore{ storage, SETTINGS_PATH, "bad]section", options } ), Failure );
}

TEST_F( OptionsStoreTest, SavesEveryOptionInItsSection ) {
  ChangeEverything();
  ASSERT_TRUE( store.Save() );

  EXPECT_EQ( storage.FileContents( SETTINGS_PATH ), "[graphics.test]\n"
                                                    "antialiasing = off\n"
                                                    "vsync = false\n"
                                                    "render_scale = 0.75\n"
                                                    "fps_limit = 144\n" );
}

TEST_F( OptionsStoreTest, LoadsWhatItSaved ) {
  ChangeEverything();
  ASSERT_TRUE( store.Save() );

  auto fresh      = FakeOptions{ DESCRIPTORS };
  auto freshStore = OptionsStore{ storage, SETTINGS_PATH, "graphics.test", fresh };
  EXPECT_TRUE( freshStore.Load().empty() );
  for ( size_t option = 0; option < DESCRIPTORS.size(); ++option )
    EXPECT_EQ( fresh.Get( static_cast<skye::OptionID>( option ) ), options.Get( static_cast<skye::OptionID>( option ) ) );
}

TEST_F( OptionsStoreTest, LoadsTheDefaultsWithoutAFile ) {
  ChangeEverything();

  EXPECT_TRUE( store.Load().empty() );
  ExpectDefaults();
  EXPECT_EQ( storage.FileCount(), 0u ); // Loading never writes.
}

TEST_F( OptionsStoreTest, LoadsTheDefaultsForOptionsTheFileLeavesOut ) {
  storage.PutFile( SETTINGS_PATH, "[graphics.test]\nvsync = false\n" );

  EXPECT_TRUE( store.Load().empty() );
  EXPECT_EQ( options.Get( VSYNC ), OptionValue{ false } );
  EXPECT_EQ( options.Get( ANTIALIASING ), DESCRIPTORS[ANTIALIASING].defaultValue );
  EXPECT_EQ( options.Get( FPS_LIMIT ), DESCRIPTORS[FPS_LIMIT].defaultValue );
}

TEST_F( OptionsStoreTest, SavesNothingUntilAskedTo ) {
  ChangeEverything();
  EXPECT_EQ( storage.WriteCount(), 0u );

  ASSERT_TRUE( store.Save() );
  EXPECT_EQ( storage.WriteCount(), 1u );
}

TEST_F( OptionsStoreTest, KeepsOtherBackendsSections ) {
  storage.PutFile( SETTINGS_PATH, "[graphics.other]\nantialiasing = msaa8\nshadows = high\n" );
  ChangeEverything();
  ASSERT_TRUE( store.Save() );

  EXPECT_EQ( storage.FileContents( SETTINGS_PATH ), "[graphics.other]\n"
                                                    "antialiasing = msaa8\n"
                                                    "shadows = high\n"
                                                    "\n"
                                                    "[graphics.test]\n"
                                                    "antialiasing = off\n"
                                                    "vsync = false\n"
                                                    "render_scale = 0.75\n"
                                                    "fps_limit = 144\n" );

  // The other backend's msaa8 is not this one's to load, and is not reported either.
  EXPECT_TRUE( store.Load().empty() );
  EXPECT_EQ( options.Get( ANTIALIASING ), OptionValue{ OptionChoice{ 0 } } );
}

TEST_F( OptionsStoreTest, KeepsEachBackendsChoicesApart ) {
  auto other      = FakeOptions{ DESCRIPTORS };
  auto otherStore = OptionsStore{ storage, SETTINGS_PATH, "graphics.other", other };
  options.Set( VSYNC, false );
  other.Set( FPS_LIMIT, int64_t{ 30 } );
  ASSERT_TRUE( store.Save() );
  ASSERT_TRUE( otherStore.Save() );

  // Switching back and forth gives each backend its own values.
  EXPECT_TRUE( store.Load().empty() );
  EXPECT_TRUE( otherStore.Load().empty() );
  EXPECT_EQ( options.Get( VSYNC ), OptionValue{ false } );
  EXPECT_EQ( options.Get( FPS_LIMIT ), DESCRIPTORS[FPS_LIMIT].defaultValue );
  EXPECT_EQ( other.Get( VSYNC ), OptionValue{ true } );
  EXPECT_EQ( other.Get( FPS_LIMIT ), OptionValue{ int64_t{ 30 } } );
}

TEST_F( OptionsStoreTest, IgnoresAndReportsWhatItCannotLoad ) {
  storage.PutFile( SETTINGS_PATH, "[graphics.test]\n"
                                  "antialiasing = msaa8\n"      // Not supported on this device.
                                  "vsync = yes\n"               // Not a bool.
                                  "render_scale = 9\n"          // Out of range.
                                  "fps_limit = 120\n"           // Fine.
                                  "fps_limit = lots\n"          // A repeat, so it replaces 120, and is invalid.
                                  "bloom = true\n"              // No such option.
                                  "this line is not an entry\n" // Malformed.
                                  "[graphics.unknown]\n"
                                  "anything = goes\n" );

  const std::vector<std::string> messages = store.Load();
  EXPECT_EQ( messages.size(), 7u ); // The repeat, the malformed line, and five ignored entries.
  for ( const std::string & message : messages )
    EXPECT_NE( message.find( SETTINGS_PATH ), std::string::npos ) << message;
  ExpectDefaults();
}

TEST_F( OptionsStoreTest, SurvivesAFileOfGarbage ) {
  storage.PutFile( SETTINGS_PATH, std::string{ "\x00\xFF[[[\n=\n\r\r\n]]]", 14 } );

  EXPECT_NO_THROW( std::ignore = store.Load() );
  ExpectDefaults();

  // Saving afterwards writes a clean file.
  ASSERT_TRUE( store.Save() );
  EXPECT_TRUE( skye::ParseIni( storage.FileContents( SETTINGS_PATH ) ).problems.empty() );
}

TEST_F( OptionsStoreTest, RestoresDefaultsAndRemovesTheFile ) {
  ChangeEverything();
  ASSERT_TRUE( store.Save() );
  storage.PutFile( "controls.ini", "[controls]\njump = space\n" );

  ChangeEverything();
  ASSERT_TRUE( store.RestoreDefaults() );
  ExpectDefaults();
  EXPECT_FALSE( storage.HasFile( SETTINGS_PATH ) );
  EXPECT_TRUE( storage.HasFile( "controls.ini" ) ); // Other areas' files stay.

  // So the defaults come back after a restart too.
  ChangeEverything();
  EXPECT_TRUE( store.Load().empty() );
  ExpectDefaults();
}

TEST_F( OptionsStoreTest, ReturnsStorageFailuresAndStillResets ) {
  ChangeEverything();
  storage.FailWrites( true );
  storage.FailRemoves( true );

  EXPECT_FALSE( store.Save() );
  EXPECT_FALSE( storage.HasFile( SETTINGS_PATH ) );

  EXPECT_FALSE( store.RestoreDefaults() );
  ExpectDefaults();
}
