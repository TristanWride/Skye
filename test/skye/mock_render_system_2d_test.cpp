#include "skye/Config.hpp"
#include "skye/Entity.hpp"
#include "skye/Options.hpp"
#include "skye/Util.hpp"
#include "skye/WindowID.hpp"
#include "skye/gfx/Components2D.hpp"
#include "skye/gfx/RenderTarget2D.hpp"
#include "skye/testing/MockRenderSystem2D.hpp"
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
using skye::EntityRegistry;
using skye::OptionDescriptor;
using skye::OptionValue;
using skye::testing::MockRenderSystem2D;
using skye::testing::MockStorage;
using skye::testing::MockWindowManager;
using skye::util::Failure;

// MockRenderSystem2D with its protected hooks made public, so tests can drive it directly.
class TestableMockRenderSystem2D : public MockRenderSystem2D {
public:
  using MockRenderSystem2D::BeginFrame;
  using MockRenderSystem2D::CreateWindowTarget;
  using MockRenderSystem2D::DiscardMesh;
  using MockRenderSystem2D::EndFrame;
  using MockRenderSystem2D::MockRenderSystem2D;
  using MockRenderSystem2D::UploadMesh;
};

constexpr auto CONFIG_PATH = "config/graphics/mock.ini";

const auto DESCRIPTORS = std::vector<OptionDescriptor>{
  { .text = { .key = "vsync", .label = "Display.Vertical Sync" }, .domain = BoolDomain{}, .defaultValue = true },
};

}

TEST( MockRenderSystem2DConfigTest, HasNoFileWithoutAConfigManager ) {
  auto registry = EntityRegistry{};
  auto windows  = MockWindowManager{};
  auto device   = TestableMockRenderSystem2D{ registry, windows, DESCRIPTORS };
  device.GetOptions().Set( 0, false );

  EXPECT_TRUE( device.SaveConfig() );
  EXPECT_TRUE( device.TakeConfigMessages().empty() );
  EXPECT_TRUE( device.RestoreDefaults() );
  EXPECT_EQ( device.GetOptions().Get( 0 ), OptionValue{ true } );
}

TEST( MockRenderSystem2DConfigTest, LoadsSavesAndRestoresItsOwnFile ) {
  auto storage  = MockStorage{};
  auto config   = ConfigManager{ storage };
  auto registry = EntityRegistry{};
  auto windows  = MockWindowManager{};
  storage.PutFile( CONFIG_PATH, "vsync = false\nbloom = true\n" );
  auto device = TestableMockRenderSystem2D{ registry, windows, config, DESCRIPTORS };

  EXPECT_EQ( device.GetOptions().Get( 0 ), OptionValue{ false } );
  const std::vector<std::string> messages = device.TakeConfigMessages();
  ASSERT_EQ( messages.size(), 1u );
  EXPECT_TRUE( messages[0].contains( "bloom" ) ) << messages[0];
  auto otherRegistry = EntityRegistry{};
  EXPECT_THROW( ( TestableMockRenderSystem2D{ otherRegistry, windows, config } ), Failure ); // The name is taken.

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

TEST( MockRenderSystem2DTargetTest, RecordsEachTargetsCallsAndTheFrame ) {
  auto registry = EntityRegistry{};
  auto windows  = MockWindowManager{};
  auto device   = TestableMockRenderSystem2D{ registry, windows };
  device.UploadMesh( 1, TRIANGLE_POSITIONS, TRIANGLE_INDICES );
  const skye::WindowID                             first  = windows.OpenWindow( skye::window::WindowDesc{} );
  const skye::WindowID                             second = windows.OpenWindow( skye::window::WindowDesc{} );
  const std::unique_ptr<skye::gfx::RenderTarget2D> a      = device.CreateWindowTarget( first );
  const std::unique_ptr<skye::gfx::RenderTarget2D> b      = device.CreateWindowTarget( second );
  const std::vector<skye::gfx::MeshInstance>       instances{ skye::gfx::MeshInstance{ .mesh = 1 } };

  EXPECT_THROW( a->Render( skye::gfx::View2D{}, instances ), Failure ); // Outside a frame.
  device.BeginFrame();
  a->Render( skye::gfx::View2D{ .zoom = 2 }, instances );
  b->Render( skye::gfx::View2D{ .zoom = 3 }, instances );
  EXPECT_THROW( a->Render( skye::gfx::View2D{}, std::vector{ skye::gfx::MeshInstance{ .mesh = 9 } } ), Failure );
  device.EndFrame();

  ASSERT_EQ( device.LastFrame().size(), 2u );
  EXPECT_EQ( device.LastFrame()[0].window, first );
  EXPECT_EQ( device.LastFrame()[1].window, second );
  ASSERT_NE( device.TargetFor( first ), nullptr );
  EXPECT_EQ( device.TargetFor( first )->Calls().size(), 1u );
  EXPECT_EQ( device.TargetFor( second )->Calls()[0].view.zoom, 3.0f );
  EXPECT_EQ( device.TargetCount(), 2u );
}

TEST( MockRenderSystem2DTargetTest, FailsToCloseAWindowItDraws ) {
  auto                 registry = EntityRegistry{};
  auto                 windows  = MockWindowManager{};
  auto                 device   = TestableMockRenderSystem2D{ registry, windows };
  const skye::WindowID window   = windows.OpenWindow( skye::window::WindowDesc{} );
  const auto           camera   = registry.CreateEntity();

  device.AddComponent( camera, skye::gfx::Camera2D{ .window = window } );
  EXPECT_TRUE( windows.IsClaimed( window ) );
  EXPECT_THROW( windows.CloseWindow( window ), Failure );
  EXPECT_TRUE( windows.IsOpen( window ) );

  device.RemoveComponent<skye::gfx::Camera2D>( camera );
  EXPECT_FALSE( windows.IsClaimed( window ) );
  EXPECT_EQ( device.TargetCount(), 0u );
  windows.CloseWindow( window );
}
