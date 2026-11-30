#include "skye/Config.hpp"
#include "skye/Entity.hpp"
#include "skye/Options.hpp"
#include "skye/Util.hpp"
#include "skye/gfx/RenderSystem2D.hpp"
#include "skye/testing/MockRenderSystem2D.hpp"
#include "skye/testing/MockStorage.hpp"
#include "skye/testing/MockWindowManager.hpp"
#include "skye/window/WindowManager.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace {

using skye::ConfigManager;
using skye::EntityRegistry;
using skye::OptionDescriptor;
using skye::gfx::FindRenderSystem2D;
using skye::gfx::RenderSystem2D;
using skye::gfx::RenderSystem2DChoice;
using skye::testing::MockRenderSystem2D;
using skye::testing::MockStorage;
using skye::testing::MockWindowManager;
using skye::util::Failure;
using skye::window::WindowManager;

constexpr std::string_view CHOICE_PATH = "config/graphics.ini";

// The choices differ in how many options their render systems have, which tells them apart.
constexpr std::string_view FIRST  = "first";
constexpr std::string_view SECOND = "second";
constexpr size_t           FIRST_OPTIONS  = 0;
constexpr size_t           SECOND_OPTIONS = 1;

const auto SECOND_DESCRIPTORS = std::vector<OptionDescriptor>{
  { .text = { .key = "bloom", .label = "Display.Bloom" }, .domain = skye::BoolDomain{}, .defaultValue = false },
};

std::unique_ptr<RenderSystem2D> MakeFirst( EntityRegistry & registry, WindowManager & windows, ConfigManager & ) {
  return std::make_unique<MockRenderSystem2D>( registry, dynamic_cast<MockWindowManager &>( windows ) );
}

std::unique_ptr<RenderSystem2D> MakeSecond( EntityRegistry & registry, WindowManager & windows, ConfigManager & ) {
  return std::make_unique<MockRenderSystem2D>( registry, dynamic_cast<MockWindowManager &>( windows ), SECOND_DESCRIPTORS );
}

constexpr auto CHOICES = std::array{ RenderSystem2DChoice{ .name = FIRST, .create = &MakeFirst }, RenderSystem2DChoice{ .name = SECOND, .create = &MakeSecond } };

class FindRenderSystem2DTest : public ::testing::Test {
protected:
  MockStorage       storage;
  ConfigManager     config{ storage };
  EntityRegistry    registry;
  MockWindowManager windows;

  // Returns how many options the made render system has.
  size_t OptionCount( const std::unique_ptr<RenderSystem2D> & system ) {
    return system->GetOptions().Descriptors().size();
  }
};

}

TEST_F( FindRenderSystem2DTest, MakesTheFirstChoiceWhenNothingIsSaved ) {
  const auto system = FindRenderSystem2D( CHOICES, registry, windows, config );

  EXPECT_EQ( OptionCount( system ), FIRST_OPTIONS );
  EXPECT_TRUE( system->TakeConfigMessages().empty() );
  EXPECT_FALSE( storage.HasFile( CHOICE_PATH ) ); // Reading only: nothing is written.
}

TEST_F( FindRenderSystem2DTest, MakesTheSavedChoice ) {
  storage.PutFile( CHOICE_PATH, "render_system_2d = second\n" );

  const auto system = FindRenderSystem2D( CHOICES, registry, windows, config );

  EXPECT_EQ( OptionCount( system ), SECOND_OPTIONS );
  EXPECT_TRUE( system->TakeConfigMessages().empty() );
}

TEST_F( FindRenderSystem2DTest, MakesTheDefaultAndReportsAnUnknownSavedName ) {
  storage.PutFile( CHOICE_PATH, "render_system_2d = vulkan_3000\n" );

  const auto system = FindRenderSystem2D( CHOICES, registry, windows, config );

  EXPECT_EQ( OptionCount( system ), FIRST_OPTIONS );
  const std::vector<std::string> messages = system->TakeConfigMessages();
  ASSERT_EQ( messages.size(), 1u );
  EXPECT_TRUE( messages[0].contains( "vulkan_3000" ) ) << messages[0];
  EXPECT_TRUE( messages[0].contains( FIRST ) ) << messages[0];
  EXPECT_TRUE( system->TakeConfigMessages().empty() ); // Taken once.
}

TEST_F( FindRenderSystem2DTest, IgnoresOtherKeysAndReportsAFileItCouldNotRead ) {
  storage.PutFile( CHOICE_PATH, "render_system_3d = second\nnot an entry\n" );

  const auto system = FindRenderSystem2D( CHOICES, registry, windows, config );

  EXPECT_EQ( OptionCount( system ), FIRST_OPTIONS );
  EXPECT_EQ( system->TakeConfigMessages().size(), 1u ); // The malformed line.
}

TEST_F( FindRenderSystem2DTest, LeavesTheChoiceNameFreeForAMenu ) {
  const auto system = FindRenderSystem2D( CHOICES, registry, windows, config );

  EXPECT_FALSE( config.IsTaken( skye::gfx::RENDER_SYSTEM_CONFIG_NAME ) );
}

TEST_F( FindRenderSystem2DTest, KeepsTheChoiceFileApartFromTheImplementationsFiles ) {
  const auto system = FindRenderSystem2D( CHOICES, registry, windows, config );
  auto       otherRegistry = EntityRegistry{};
  const auto other         = MockRenderSystem2D{ otherRegistry, windows, config };

  EXPECT_EQ( config.PathFor( skye::gfx::RENDER_SYSTEM_CONFIG_NAME ), CHOICE_PATH );
  EXPECT_EQ( config.PathFor( skye::gfx::GraphicsConfigName( other.BackendID() ) ), "config/graphics/mock.ini" );
  EXPECT_TRUE( config.IsTaken( skye::gfx::GraphicsConfigName( other.BackendID() ) ) );
}

TEST_F( FindRenderSystem2DTest, FailsWithoutChoices ) {
  EXPECT_THROW( { const auto system = FindRenderSystem2D( {}, registry, windows, config ); }, Failure );
}
