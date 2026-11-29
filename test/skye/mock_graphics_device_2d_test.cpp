#include "skye/Config.hpp"
#include "skye/Options.hpp"
#include "skye/Util.hpp"
#include "skye/WindowID.hpp"
#include "skye/gfx/RenderTarget2D.hpp"
#include "skye/testing/MockGraphicsDevice2D.hpp"
#include "skye/testing/MockStorage.hpp"
#include "skye/testing/MockWindowManager.hpp"
#include "skye/window/WindowManager.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace {

using skye::BoolDomain;
using skye::ConfigManager;
using skye::OptionDescriptor;
using skye::OptionValue;
using skye::testing::MockGraphicsDevice2D;
using skye::testing::MockStorage;
using skye::util::Failure;

constexpr auto CONFIG_PATH = "config/graphics/mock.ini";

const auto DESCRIPTORS = std::vector<OptionDescriptor>{
  { .text = { .key = "vsync", .label = "Display.Vertical Sync" }, .domain = BoolDomain{}, .defaultValue = true },
};

}

TEST( MockGraphicsDevice2DConfigTest, HasNoFileWithoutAConfigManager ) {
  auto device = MockGraphicsDevice2D{ DESCRIPTORS };
  device.GetOptions().Set( 0, false );

  EXPECT_TRUE( device.SaveConfig() );
  EXPECT_TRUE( device.TakeConfigMessages().empty() );
  EXPECT_TRUE( device.RestoreDefaults() );
  EXPECT_EQ( device.GetOptions().Get( 0 ), OptionValue{ true } );
}

TEST( MockGraphicsDevice2DConfigTest, LoadsSavesAndRestoresItsOwnFile ) {
  auto storage = MockStorage{};
  auto config  = ConfigManager{ storage };
  storage.PutFile( CONFIG_PATH, "vsync = false\nbloom = true\n" );
  auto device = MockGraphicsDevice2D{ config, DESCRIPTORS };

  EXPECT_EQ( device.GetOptions().Get( 0 ), OptionValue{ false } );
  const std::vector<std::string> messages = device.TakeConfigMessages();
  ASSERT_EQ( messages.size(), 1u );
  EXPECT_TRUE( messages[0].contains( "bloom" ) ) << messages[0];
  EXPECT_THROW( ( MockGraphicsDevice2D{ config } ), Failure ); // The name is taken.

  ASSERT_TRUE( device.SaveConfig() );
  EXPECT_EQ( storage.FileContents( CONFIG_PATH ), "vsync = false\n" );

  ASSERT_TRUE( device.RestoreDefaults() );
  EXPECT_EQ( device.GetOptions().Get( 0 ), OptionValue{ true } );
  EXPECT_FALSE( storage.HasFile( CONFIG_PATH ) );
}

namespace {

const auto TRIANGLE_POSITIONS = std::vector<std::array<float, 2>>{ { 0, 1 }, { -1, -1 }, { 1, -1 } };
const auto TRIANGLE_INDICES   = std::vector<uint32_t>{ 0, 1, 2 };

}

TEST( MockGraphicsDevice2DTargetTest, RecordsEachTargetsCallsAndTheFrame ) {
  auto device = MockGraphicsDevice2D{};
  device.CreateMesh( 1, TRIANGLE_POSITIONS, TRIANGLE_INDICES );
  const std::unique_ptr<skye::gfx::RenderTarget2D> a = device.CreateWindowTarget( 7 );
  const std::unique_ptr<skye::gfx::RenderTarget2D> b = device.CreateWindowTarget( 8 );
  const std::vector<skye::gfx::MeshInstance>       instances{ skye::gfx::MeshInstance{ .mesh = 1 } };

  EXPECT_THROW( a->Render( skye::gfx::View2D{}, instances ), Failure ); // Outside a frame.
  device.BeginFrame();
  a->Render( skye::gfx::View2D{ .zoom = 2 }, instances );
  b->Render( skye::gfx::View2D{ .zoom = 3 }, instances );
  EXPECT_THROW( a->Render( skye::gfx::View2D{}, std::vector{ skye::gfx::MeshInstance{ .mesh = 9 } } ), Failure );
  device.EndFrame();

  ASSERT_EQ( device.LastFrame().size(), 2u );
  EXPECT_EQ( device.LastFrame()[0].window, 7u );
  EXPECT_EQ( device.LastFrame()[1].window, 8u );
  ASSERT_NE( device.TargetFor( 7 ), nullptr );
  EXPECT_EQ( device.TargetFor( 7 )->Calls().size(), 1u );
  EXPECT_EQ( device.TargetFor( 8 )->Calls()[0].view.zoom, 3.0f );
  EXPECT_EQ( device.TargetCount(), 2u );
}

TEST( MockGraphicsDevice2DTargetTest, FailsToCloseAWindowWithATarget ) {
  auto windows = skye::testing::MockWindowManager{};
  auto device  = MockGraphicsDevice2D{};
  device.ObserveWindows( windows );
  EXPECT_THROW( device.ObserveWindows( windows ), Failure );

  const skye::WindowID window = windows.OpenWindow( skye::window::WindowDesc{} );
  auto                 target = device.CreateWindowTarget( window );
  EXPECT_THROW( windows.CloseWindow( window ), Failure );
  EXPECT_TRUE( windows.IsOpen( window ) );

  target.reset();
  EXPECT_EQ( device.TargetCount(), 0u );
  windows.CloseWindow( window );
}
