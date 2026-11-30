#include "skye/IDAllocator.hpp"
#include "skye/IDConfig.hpp"
#include "skye/Util.hpp"
#include "skye/WindowID.hpp"
#include "skye/testing/ExpectFailure.hpp"
#include "skye/testing/MockWindowManager.hpp"
#include "skye/window/WindowManager.hpp"

#include <gtest/gtest.h>

#include <array>
#include <vector>

namespace {

using skye::WindowID;
using skye::testing::MockWindowManager;
using skye::window::WindowDesc;
using skye::window::WindowManager;
using skye::window::WindowMode;
using WindowIDs = skye::IDAllocator<WindowID, skye::WINDOW_GENERATION_BITS>;

class MockWindowManagerTest : public ::testing::Test {
protected:
  MockWindowManager windows;
};

}

TEST_F( MockWindowManagerTest, OpensWindowsWithTheirDescription ) {
  const WindowID id = windows.OpenWindow( WindowDesc{ .title = "Main", .size = std::array<int32_t, 2>{ 800, 600 }, .mode = WindowMode::Fullscreen, .resizable = false } );

  EXPECT_NE( id, 0u );
  EXPECT_TRUE( windows.IsOpen( id ) );
  EXPECT_EQ( windows.Title( id ), "Main" );
  EXPECT_EQ( windows.Size( id ), ( std::array<int32_t, 2>{ 800, 600 } ) );
  EXPECT_EQ( windows.PixelSize( id ), ( std::array<int32_t, 2>{ 800, 600 } ) );
  EXPECT_EQ( windows.DisplayScale( id ), 1.0f );
  EXPECT_EQ( windows.Position( id ), ( std::array<int32_t, 2>{ 0, 0 } ) );
  EXPECT_EQ( windows.MinimumSize( id ), ( std::array<int32_t, 2>{ 0, 0 } ) );
  EXPECT_EQ( windows.MaximumSize( id ), ( std::array<int32_t, 2>{ 0, 0 } ) );
  EXPECT_EQ( windows.Mode( id ), WindowMode::Fullscreen );
  EXPECT_FALSE( windows.IsResizable( id ) );
  EXPECT_FALSE( windows.IsHidden( id ) );
  EXPECT_FALSE( windows.IsMinimised( id ) );
  EXPECT_FALSE( windows.IsMaximised( id ) );
  EXPECT_TRUE( windows.IsFocused( id ) );
}

TEST_F( MockWindowManagerTest, DescriptionDefaults ) {
  const WindowID id = windows.OpenWindow( WindowDesc{} );

  EXPECT_EQ( windows.Title( id ), "" );
  EXPECT_EQ( windows.Size( id ), skye::window::DEFAULT_WINDOW_SIZE );
  EXPECT_EQ( windows.Mode( id ), WindowMode::Windowed );
  EXPECT_TRUE( windows.IsResizable( id ) );
  EXPECT_FALSE( windows.IsHidden( id ) );
}

TEST_F( MockWindowManagerTest, TracksSeveralWindows ) {
  EXPECT_EQ( windows.WindowCount(), 0u );
  EXPECT_TRUE( windows.Windows().empty() );

  const WindowID a = windows.OpenWindow( WindowDesc{ .title = "A" } );
  const WindowID b = windows.OpenWindow( WindowDesc{ .title = "B" } );
  const WindowID c = windows.OpenWindow( WindowDesc{ .title = "C" } );
  EXPECT_NE( a, b );
  EXPECT_NE( b, c );
  EXPECT_EQ( windows.WindowCount(), 3u );
  EXPECT_EQ( windows.Windows(), ( std::vector<WindowID>{ a, b, c } ) );

  windows.CloseWindow( b );
  EXPECT_FALSE( windows.IsOpen( b ) );
  EXPECT_EQ( windows.WindowCount(), 2u );
  EXPECT_EQ( windows.Windows(), ( std::vector<WindowID>{ a, c } ) );
  EXPECT_EQ( windows.Title( a ), "A" );
  EXPECT_EQ( windows.Title( c ), "C" );
}

TEST_F( MockWindowManagerTest, ReusedSlotsGetNewIDsAndFreshState ) {
  const WindowID first = windows.OpenWindow( WindowDesc{ .title = "First", .size = std::array<int32_t, 2>{ 100, 100 } } );
  windows.SetPosition( first, std::array<int32_t, 2>{ 5, 5 } );
  windows.CloseWindow( first );

  const WindowID second = windows.OpenWindow( WindowDesc{ .title = "Second", .size = std::array<int32_t, 2>{ 200, 200 } } );
  EXPECT_TRUE( windows.IsOpen( second ) );
  EXPECT_EQ( windows.Title( second ), "Second" );
  EXPECT_EQ( windows.Position( second ), ( std::array<int32_t, 2>{ 0, 0 } ) );
}

TEST_F( MockWindowManagerTest, UnknownAndStaleIDsFail ) {
  if constexpr ( !skye::ID_GENERATIONS )
    GTEST_SKIP() << "Stale IDs are only detected when ID generations are enabled.";

  EXPECT_FALSE( windows.IsOpen( 0 ) );
  EXPECT_FALSE( windows.IsOpen( 12345 ) );
  EXPECT_FAILURE( windows.Title( 0 ) );
  EXPECT_FAILURE( windows.CloseWindow( 12345 ) );

  const WindowID stale = windows.OpenWindow( WindowDesc{} );
  windows.CloseWindow( stale );
  const WindowID reused = windows.OpenWindow( WindowDesc{} );
  ASSERT_EQ( WindowIDs::IndexOf( reused ), WindowIDs::IndexOf( stale ) );

  // Every function taking a WindowID fails for the stale ID, even though its slot is in use again.
  WindowManager & manager = windows;
  EXPECT_FAILURE( manager.CloseWindow( stale ) );
  EXPECT_FAILURE( manager.Title( stale ) );
  EXPECT_FAILURE( manager.Size( stale ) );
  EXPECT_FAILURE( manager.PixelSize( stale ) );
  EXPECT_FAILURE( manager.DisplayScale( stale ) );
  EXPECT_FAILURE( manager.Position( stale ) );
  EXPECT_FAILURE( manager.MinimumSize( stale ) );
  EXPECT_FAILURE( manager.MaximumSize( stale ) );
  EXPECT_FAILURE( manager.Mode( stale ) );
  EXPECT_FAILURE( manager.IsMinimised( stale ) );
  EXPECT_FAILURE( manager.IsMaximised( stale ) );
  EXPECT_FAILURE( manager.IsFocused( stale ) );
  EXPECT_FAILURE( manager.IsHidden( stale ) );
  EXPECT_FAILURE( manager.IsResizable( stale ) );
  EXPECT_FAILURE( manager.SetTitle( stale, "x" ) );
  EXPECT_FAILURE( manager.SetSize( stale, std::array<int32_t, 2>{ 1, 1 } ) );
  EXPECT_FAILURE( manager.SetPosition( stale, std::array<int32_t, 2>{} ) );
  EXPECT_FAILURE( manager.SetMode( stale, WindowMode::Windowed ) );
  EXPECT_FAILURE( manager.SetResizable( stale, true ) );
  EXPECT_FAILURE( manager.SetMinimumSize( stale, std::array<int32_t, 2>{} ) );
  EXPECT_FAILURE( manager.SetMaximumSize( stale, std::array<int32_t, 2>{} ) );
  EXPECT_FAILURE( manager.Minimise( stale ) );
  EXPECT_FAILURE( manager.Maximise( stale ) );
  EXPECT_FAILURE( manager.Restore( stale ) );
  EXPECT_FAILURE( manager.Show( stale ) );
  EXPECT_FAILURE( manager.Hide( stale ) );
  EXPECT_FAILURE( manager.Raise( stale ) );
  EXPECT_FAILURE( windows.SimulateFocus( stale, true ) );
  EXPECT_FAILURE( windows.SimulateDisplayScale( stale, 2.0f ) );

  EXPECT_TRUE( windows.IsOpen( reused ) );
}

TEST_F( MockWindowManagerTest, InvalidArgumentsFail ) {
  EXPECT_FAILURE( windows.OpenWindow( WindowDesc{ .size = std::array<int32_t, 2>{ 0, 100 } } ) );
  EXPECT_FAILURE( windows.OpenWindow( WindowDesc{ .size = std::array<int32_t, 2>{ 100, -1 } } ) );
  EXPECT_FAILURE( windows.OpenWindow( WindowDesc{ .mode = static_cast<WindowMode>( 7 ) } ) );
  EXPECT_EQ( windows.WindowCount(), 0u );

  const WindowID id = windows.OpenWindow( WindowDesc{} );
  EXPECT_FAILURE( windows.SetSize( id, std::array<int32_t, 2>{ 0, 0 } ) );
  EXPECT_FAILURE( windows.SetMode( id, static_cast<WindowMode>( 7 ) ) );
  EXPECT_FAILURE( windows.SetMinimumSize( id, std::array<int32_t, 2>{ -1, 0 } ) );
  EXPECT_FAILURE( windows.SetMaximumSize( id, std::array<int32_t, 2>{ 0, -1 } ) );
  EXPECT_FAILURE( windows.SimulateDisplayScale( id, 0.0f ) );
}

TEST_F( MockWindowManagerTest, AppliesChanges ) {
  const WindowID id = windows.OpenWindow( WindowDesc{} );

  windows.SetTitle( id, "Renamed" );
  windows.SetSize( id, std::array<int32_t, 2>{ 640, 480 } );
  windows.SetPosition( id, std::array<int32_t, 2>{ -20, 30 } );
  windows.SetMode( id, WindowMode::Fullscreen );
  windows.SetResizable( id, false );

  EXPECT_EQ( windows.Title( id ), "Renamed" );
  EXPECT_EQ( windows.Size( id ), ( std::array<int32_t, 2>{ 640, 480 } ) );
  EXPECT_EQ( windows.Position( id ), ( std::array<int32_t, 2>{ -20, 30 } ) );
  EXPECT_EQ( windows.Mode( id ), WindowMode::Fullscreen );
  EXPECT_FALSE( windows.IsResizable( id ) );
}

TEST_F( MockWindowManagerTest, SizeLimitsClampTheSize ) {
  const WindowID id = windows.OpenWindow( WindowDesc{ .size = std::array<int32_t, 2>{ 500, 500 } } );

  windows.SetMinimumSize( id, std::array<int32_t, 2>{ 600, 0 } );
  EXPECT_EQ( windows.MinimumSize( id ), ( std::array<int32_t, 2>{ 600, 0 } ) );
  EXPECT_EQ( windows.Size( id ), ( std::array<int32_t, 2>{ 600, 500 } ) );

  windows.SetMaximumSize( id, std::array<int32_t, 2>{ 0, 400 } );
  EXPECT_EQ( windows.MaximumSize( id ), ( std::array<int32_t, 2>{ 0, 400 } ) );
  EXPECT_EQ( windows.Size( id ), ( std::array<int32_t, 2>{ 600, 400 } ) );

  windows.SetSize( id, std::array<int32_t, 2>{ 100, 1000 } );
  EXPECT_EQ( windows.Size( id ), ( std::array<int32_t, 2>{ 600, 400 } ) );

  windows.SetMinimumSize( id, std::array<int32_t, 2>{} );
  windows.SetMaximumSize( id, std::array<int32_t, 2>{} );
  windows.SetSize( id, std::array<int32_t, 2>{ 100, 1000 } );
  EXPECT_EQ( windows.Size( id ), ( std::array<int32_t, 2>{ 100, 1000 } ) );
}

TEST_F( MockWindowManagerTest, PixelSizeFollowsTheDisplayScale ) {
  const WindowID id = windows.OpenWindow( WindowDesc{ .size = std::array<int32_t, 2>{ 101, 200 } } );

  windows.SimulateDisplayScale( id, 1.5f );
  EXPECT_EQ( windows.DisplayScale( id ), 1.5f );
  EXPECT_EQ( windows.Size( id ), ( std::array<int32_t, 2>{ 101, 200 } ) );
  EXPECT_EQ( windows.PixelSize( id ), ( std::array<int32_t, 2>{ 152, 300 } ) );
}

TEST_F( MockWindowManagerTest, MinimiseMaximiseAndRestore ) {
  const WindowID id = windows.OpenWindow( WindowDesc{} );

  windows.Minimise( id );
  EXPECT_TRUE( windows.IsMinimised( id ) );
  EXPECT_FALSE( windows.IsFocused( id ) );

  windows.Maximise( id );
  EXPECT_TRUE( windows.IsMaximised( id ) );
  EXPECT_FALSE( windows.IsMinimised( id ) );

  windows.Restore( id );
  EXPECT_FALSE( windows.IsMaximised( id ) );
  EXPECT_FALSE( windows.IsMinimised( id ) );
}

TEST_F( MockWindowManagerTest, OnlyResizableWindowsMaximise ) {
  const WindowID id = windows.OpenWindow( WindowDesc{ .resizable = false } );
  windows.Maximise( id );
  EXPECT_FALSE( windows.IsMaximised( id ) );

  windows.SetResizable( id, true );
  windows.Maximise( id );
  EXPECT_TRUE( windows.IsMaximised( id ) );
}

TEST_F( MockWindowManagerTest, ShowAndHide ) {
  const WindowID id = windows.OpenWindow( WindowDesc{ .hidden = true } );
  EXPECT_TRUE( windows.IsHidden( id ) );
  EXPECT_FALSE( windows.IsFocused( id ) );

  windows.Show( id );
  EXPECT_FALSE( windows.IsHidden( id ) );
  EXPECT_FALSE( windows.IsFocused( id ) );

  windows.Raise( id );
  EXPECT_TRUE( windows.IsFocused( id ) );

  windows.Hide( id );
  EXPECT_TRUE( windows.IsHidden( id ) );
  EXPECT_FALSE( windows.IsFocused( id ) );
}

TEST_F( MockWindowManagerTest, OneWindowHasFocusAtATime ) {
  const WindowID a = windows.OpenWindow( WindowDesc{} );
  EXPECT_TRUE( windows.IsFocused( a ) );

  const WindowID b = windows.OpenWindow( WindowDesc{} );
  EXPECT_FALSE( windows.IsFocused( a ) );
  EXPECT_TRUE( windows.IsFocused( b ) );

  windows.Raise( a );
  EXPECT_TRUE( windows.IsFocused( a ) );
  EXPECT_FALSE( windows.IsFocused( b ) );

  windows.SimulateFocus( b, true );
  EXPECT_FALSE( windows.IsFocused( a ) );
  EXPECT_TRUE( windows.IsFocused( b ) );

  windows.SimulateFocus( b, false );
  EXPECT_FALSE( windows.IsFocused( a ) );
  EXPECT_FALSE( windows.IsFocused( b ) );
}

TEST_F( MockWindowManagerTest, RaiseDoesNotFocusHiddenOrMinimisedWindows ) {
  const WindowID hidden    = windows.OpenWindow( WindowDesc{ .hidden = true } );
  const WindowID minimised = windows.OpenWindow( WindowDesc{} );
  windows.Minimise( minimised );

  windows.Raise( hidden );
  windows.Raise( minimised );
  EXPECT_FALSE( windows.IsFocused( hidden ) );
  EXPECT_FALSE( windows.IsFocused( minimised ) );
}

TEST_F( MockWindowManagerTest, UnknownAndClosedWindowsFailInEveryBuild ) {
  // Failures must not depend on generations: an out-of-range index and an empty slot are caught in release builds too.
  EXPECT_FAILURE( windows.Title( 0 ) );
  EXPECT_FAILURE( windows.Title( 12345 ) );
  EXPECT_FAILURE( windows.CloseWindow( 12345 ) );

  const WindowID closed = windows.OpenWindow( WindowDesc{} );
  const WindowID open   = windows.OpenWindow( WindowDesc{} );
  windows.CloseWindow( closed );

  EXPECT_FAILURE( windows.Title( closed ) );
  EXPECT_FAILURE( windows.Raise( closed ) );
  EXPECT_FAILURE( windows.CloseWindow( closed ) );
  EXPECT_TRUE( windows.IsOpen( open ) );
}

TEST_F( MockWindowManagerTest, CheckIDFailsForClosedAndStaleWindows ) {
  if constexpr ( !skye::ID_GENERATIONS )
    GTEST_SKIP() << "Stale IDs are only detected when ID generations are enabled.";

  const WindowID stale = windows.OpenWindow( WindowDesc{} );
  EXPECT_NO_THROW( windows.CheckID( stale ) );
  EXPECT_FAILURE( windows.CheckID( 0 ) );

  windows.CloseWindow( stale );
  EXPECT_FAILURE( windows.CheckID( stale ) );

  const WindowID reused = windows.OpenWindow( WindowDesc{} );
  ASSERT_EQ( WindowIDs::IndexOf( reused ), WindowIDs::IndexOf( stale ) );
  EXPECT_NO_THROW( windows.CheckID( reused ) );
  EXPECT_FAILURE( windows.CheckID( stale ) );
}

TEST_F( MockWindowManagerTest, ClaimsAWindowOnlyOnce ) {
  const WindowID window = windows.OpenWindow( WindowDesc{} );
  const WindowID other  = windows.OpenWindow( WindowDesc{} );
  EXPECT_FALSE( windows.IsClaimed( window ) );

  windows.ClaimWindow( window );
  EXPECT_TRUE( windows.IsClaimed( window ) );
  EXPECT_FALSE( windows.IsClaimed( other ) );
  EXPECT_FAILURE( windows.ClaimWindow( window ) );
  EXPECT_NO_THROW( windows.ClaimWindow( other ) );

  windows.ReleaseWindow( window );
  EXPECT_FALSE( windows.IsClaimed( window ) );
  EXPECT_FAILURE( windows.ReleaseWindow( window ) );
  EXPECT_NO_THROW( windows.ClaimWindow( window ) );
}

TEST_F( MockWindowManagerTest, FailsToClaimAWindowThatIsNotOpen ) {
  if constexpr ( !skye::ID_GENERATIONS ) GTEST_SKIP() << "Closed windows are only detected when ID generations are enabled.";

  const WindowID window = windows.OpenWindow( WindowDesc{} );
  windows.CloseWindow( window );

  EXPECT_FAILURE( windows.ClaimWindow( window ) );
}

TEST_F( MockWindowManagerTest, FailsToCloseAClaimedWindow ) {
  const WindowID window = windows.OpenWindow( WindowDesc{} );
  windows.ClaimWindow( window );

  EXPECT_FAILURE( windows.CloseWindow( window ) );
  EXPECT_TRUE( windows.IsOpen( window ) );

  windows.ReleaseWindow( window );
  EXPECT_NO_THROW( windows.CloseWindow( window ) );
}
