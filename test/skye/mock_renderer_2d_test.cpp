#include "skye/Config.hpp"
#include "skye/Options.hpp"
#include "skye/Util.hpp"
#include "skye/testing/MockRenderer2D.hpp"
#include "skye/testing/MockStorage.hpp"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace {

using skye::BoolDomain;
using skye::ConfigManager;
using skye::OptionDescriptor;
using skye::OptionValue;
using skye::testing::MockRenderer2D;
using skye::testing::MockStorage;
using skye::util::Failure;

constexpr auto CONFIG_PATH = "config/graphics/mock.ini";

const auto DESCRIPTORS = std::vector<OptionDescriptor>{
  { .text = { .key = "vsync", .label = "Display.Vertical Sync" }, .domain = BoolDomain{}, .defaultValue = true },
};

}

TEST( MockRenderer2DConfigTest, HasNoFileWithoutAConfigManager ) {
  auto renderer = MockRenderer2D{ DESCRIPTORS };
  renderer.GetOptions().Set( 0, false );

  EXPECT_TRUE( renderer.SaveConfig() );
  EXPECT_TRUE( renderer.TakeConfigMessages().empty() );
  EXPECT_TRUE( renderer.RestoreDefaults() );
  EXPECT_EQ( renderer.GetOptions().Get( 0 ), OptionValue{ true } );
}

TEST( MockRenderer2DConfigTest, LoadsSavesAndRestoresItsOwnFile ) {
  auto storage = MockStorage{};
  auto config  = ConfigManager{ storage };
  storage.PutFile( CONFIG_PATH, "vsync = false\nbloom = true\n" );
  auto renderer = MockRenderer2D{ config, DESCRIPTORS };

  EXPECT_EQ( renderer.GetOptions().Get( 0 ), OptionValue{ false } );
  const std::vector<std::string> messages = renderer.TakeConfigMessages();
  ASSERT_EQ( messages.size(), 1u );
  EXPECT_TRUE( messages[0].contains( "bloom" ) ) << messages[0];
  EXPECT_THROW( ( MockRenderer2D{ config } ), Failure ); // The name is taken.

  ASSERT_TRUE( renderer.SaveConfig() );
  EXPECT_EQ( storage.FileContents( CONFIG_PATH ), "vsync = false\n" );

  ASSERT_TRUE( renderer.RestoreDefaults() );
  EXPECT_EQ( renderer.GetOptions().Get( 0 ), OptionValue{ true } );
  EXPECT_FALSE( storage.HasFile( CONFIG_PATH ) );
}
