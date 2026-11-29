#include "skye/IDAllocator.hpp"
#include "skye/IDConfig.hpp"
#include "skye/Util.hpp"
#include "skye/WindowID.hpp"
#include "skye/sdl/SDLWindowManager.hpp"
#include "skye/window/WindowManager.hpp"

#include <SDL3/SDL.h>
#include <gtest/gtest.h>

#include <array>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

namespace {

using skye::WindowID;
using skye::util::Failure;
using skye::window::SDLWindowManager;
using skye::window::WindowDesc;
using skye::window::WindowMode;
using WindowIDs = skye::IDAllocator<WindowID, skye::WINDOW_GENERATION_BITS>;

// Runs SDL's offscreen video driver, which needs no display. It honours window creation, titles, sizes, size limits
// and fullscreen, but cannot place, minimise, maximise or raise windows or change their resizability, and focus is
// whatever SDL assumes, so those are only checked not to fail.
class SDLWindowManagerTest : public ::testing::Test {
protected:
  std::optional<SDLWindowManager> windows;

  void SetUp() override {
    ASSERT_TRUE( SDL_SetHint( SDL_HINT_VIDEO_DRIVER, "offscreen" ) );
    windows.emplace();
    ASSERT_STREQ( SDL_GetCurrentVideoDriver(), "offscreen" );
  }

  void TearDown() override {
    windows.reset();
    SDL_Quit();
  }
};

}

TEST_F( SDLWindowManagerTest, InitialisesAndQuitsVideo ) {
  EXPECT_NE( SDL_WasInit( SDL_INIT_VIDEO ), 0u );
  windows.reset();
  EXPECT_EQ( SDL_WasInit( SDL_INIT_VIDEO ), 0u );
}

TEST_F( SDLWindowManagerTest, OpensWindowsWithTheirDescription ) {
  const WindowID id = windows->OpenWindow( WindowDesc{ .title = "Main", .size = std::array<int32_t, 2>{ 800, 600 }, .resizable = false } );

  EXPECT_NE( id, 0u );
  EXPECT_TRUE( windows->IsOpen( id ) );
  EXPECT_EQ( windows->Title( id ), "Main" );
  EXPECT_EQ( windows->Size( id ), ( std::array<int32_t, 2>{ 800, 600 } ) );
  EXPECT_EQ( windows->PixelSize( id ), ( std::array<int32_t, 2>{ 800, 600 } ) );
  EXPECT_GT( windows->DisplayScale( id ), 0.0f );
  EXPECT_EQ( windows->Mode( id ), WindowMode::Windowed );
  EXPECT_FALSE( windows->IsResizable( id ) );
  EXPECT_FALSE( windows->IsHidden( id ) );
  EXPECT_FALSE( windows->IsMinimised( id ) );
  EXPECT_FALSE( windows->IsMaximised( id ) );

  const WindowID resizable = windows->OpenWindow( WindowDesc{ .title = "Tools", .hidden = true } );
  EXPECT_TRUE( windows->IsResizable( resizable ) );
  EXPECT_TRUE( windows->IsHidden( resizable ) );
  EXPECT_EQ( windows->Size( resizable ), ( std::array<int32_t, 2>{ 1280, 720 } ) );
}

TEST_F( SDLWindowManagerTest, OpensAndClosesSeveralWindows ) {
  const WindowID a = windows->OpenWindow( WindowDesc{ .title = "A" } );
  const WindowID b = windows->OpenWindow( WindowDesc{ .title = "B" } );
  const WindowID c = windows->OpenWindow( WindowDesc{ .title = "C" } );
  EXPECT_EQ( windows->WindowCount(), 3u );
  EXPECT_EQ( windows->Windows(), ( std::vector<WindowID>{ a, b, c } ) );

  SDL_Window * native = windows->NativeWindow( b );
  ASSERT_NE( native, nullptr );
  const SDL_WindowID sdlID = SDL_GetWindowID( native );
  windows->CloseWindow( b );
  EXPECT_FALSE( windows->IsOpen( b ) );
  EXPECT_EQ( SDL_GetWindowFromID( sdlID ), nullptr );
  EXPECT_EQ( windows->Windows(), ( std::vector<WindowID>{ a, c } ) );
  EXPECT_EQ( windows->Title( a ), "A" );
  EXPECT_EQ( windows->Title( c ), "C" );

  int count = 0;
  SDL_free( SDL_GetWindows( &count ) );
  EXPECT_EQ( count, 2 );
}

TEST_F( SDLWindowManagerTest, DestructionClosesEveryWindow ) {
  std::ignore = windows->OpenWindow( WindowDesc{} );
  std::ignore = windows->OpenWindow( WindowDesc{} );

  // Another initialisation keeps video running, so SDL can be asked about windows after the manager is gone.
  ASSERT_TRUE( SDL_InitSubSystem( SDL_INIT_VIDEO ) );
  windows.reset();
  int count = 0;
  SDL_free( SDL_GetWindows( &count ) );
  EXPECT_EQ( count, 0 );
  SDL_QuitSubSystem( SDL_INIT_VIDEO );
}

TEST_F( SDLWindowManagerTest, MapsIDsToSDLWindows ) {
  const WindowID a = windows->OpenWindow( WindowDesc{} );
  const WindowID b = windows->OpenWindow( WindowDesc{} );

  SDL_Window * nativeA = windows->NativeWindow( a );
  SDL_Window * nativeB = windows->NativeWindow( b );
  ASSERT_NE( nativeA, nullptr );
  ASSERT_NE( nativeB, nullptr );
  EXPECT_NE( nativeA, nativeB );

  const SDL_WindowID sdlA = SDL_GetWindowID( nativeA );
  const SDL_WindowID sdlB = SDL_GetWindowID( nativeB );
  EXPECT_EQ( windows->FromSDLWindowID( sdlA ), a );
  EXPECT_EQ( windows->FromSDLWindowID( sdlB ), b );
  EXPECT_EQ( windows->FromSDLWindowID( 0 ), std::nullopt );
  EXPECT_EQ( windows->FromSDLWindowID( sdlA + sdlB + 100 ), std::nullopt );

  windows->CloseWindow( a );
  EXPECT_EQ( windows->FromSDLWindowID( sdlA ), std::nullopt );
  EXPECT_EQ( windows->FromSDLWindowID( sdlB ), b );
}

TEST_F( SDLWindowManagerTest, UnknownAndStaleIDsFail ) {
  if constexpr ( !skye::ID_GENERATIONS )
    GTEST_SKIP() << "Stale IDs are only detected when ID generations are enabled.";

  EXPECT_FALSE( windows->IsOpen( 0 ) );
  EXPECT_THROW( std::ignore = windows->NativeWindow( 0 ), Failure );
  EXPECT_THROW( std::ignore = windows->Title( 12345 ), Failure );

  const WindowID stale = windows->OpenWindow( WindowDesc{} );
  windows->CloseWindow( stale );
  const WindowID reused = windows->OpenWindow( WindowDesc{} );
  ASSERT_EQ( WindowIDs::IndexOf( reused ), WindowIDs::IndexOf( stale ) );
  EXPECT_NE( reused, stale );

  EXPECT_FALSE( windows->IsOpen( stale ) );
  EXPECT_THROW( windows->CloseWindow( stale ), Failure );
  EXPECT_THROW( std::ignore = windows->NativeWindow( stale ), Failure );
  EXPECT_THROW( std::ignore = windows->Title( stale ), Failure );
  EXPECT_THROW( std::ignore = windows->Size( stale ), Failure );
  EXPECT_THROW( std::ignore = windows->PixelSize( stale ), Failure );
  EXPECT_THROW( std::ignore = windows->DisplayScale( stale ), Failure );
  EXPECT_THROW( std::ignore = windows->Position( stale ), Failure );
  EXPECT_THROW( std::ignore = windows->MinimumSize( stale ), Failure );
  EXPECT_THROW( std::ignore = windows->MaximumSize( stale ), Failure );
  EXPECT_THROW( std::ignore = windows->Mode( stale ), Failure );
  EXPECT_THROW( std::ignore = windows->IsMinimised( stale ), Failure );
  EXPECT_THROW( std::ignore = windows->IsMaximised( stale ), Failure );
  EXPECT_THROW( std::ignore = windows->IsFocused( stale ), Failure );
  EXPECT_THROW( std::ignore = windows->IsHidden( stale ), Failure );
  EXPECT_THROW( std::ignore = windows->IsResizable( stale ), Failure );
  EXPECT_THROW( windows->SetTitle( stale, "x" ), Failure );
  EXPECT_THROW( windows->SetSize( stale, std::array<int32_t, 2>{ 1, 1 } ), Failure );
  EXPECT_THROW( windows->SetPosition( stale, std::array<int32_t, 2>{} ), Failure );
  EXPECT_THROW( windows->SetMode( stale, WindowMode::Windowed ), Failure );
  EXPECT_THROW( windows->SetResizable( stale, true ), Failure );
  EXPECT_THROW( windows->SetMinimumSize( stale, std::array<int32_t, 2>{} ), Failure );
  EXPECT_THROW( windows->SetMaximumSize( stale, std::array<int32_t, 2>{} ), Failure );
  EXPECT_THROW( windows->Minimise( stale ), Failure );
  EXPECT_THROW( windows->Maximise( stale ), Failure );
  EXPECT_THROW( windows->Restore( stale ), Failure );
  EXPECT_THROW( windows->Show( stale ), Failure );
  EXPECT_THROW( windows->Hide( stale ), Failure );
  EXPECT_THROW( windows->Raise( stale ), Failure );

  EXPECT_TRUE( windows->IsOpen( reused ) );
}

TEST_F( SDLWindowManagerTest, InvalidArgumentsFail ) {
  EXPECT_THROW( std::ignore = windows->OpenWindow( WindowDesc{ .size = std::array<int32_t, 2>{ 0, 100 } } ), Failure );
  EXPECT_THROW( std::ignore = windows->OpenWindow( WindowDesc{ .mode = static_cast<WindowMode>( 7 ) } ), Failure );
  EXPECT_EQ( windows->WindowCount(), 0u );

  const WindowID id = windows->OpenWindow( WindowDesc{} );
  EXPECT_THROW( windows->SetSize( id, std::array<int32_t, 2>{ -5, 10 } ), Failure );
  EXPECT_THROW( windows->SetMode( id, static_cast<WindowMode>( 7 ) ), Failure );
  EXPECT_THROW( windows->SetMinimumSize( id, std::array<int32_t, 2>{ -1, 0 } ), Failure );
  EXPECT_THROW( windows->SetMaximumSize( id, std::array<int32_t, 2>{ 0, -1 } ), Failure );
}

TEST_F( SDLWindowManagerTest, ChangesTitleAndSize ) {
  const WindowID id = windows->OpenWindow( WindowDesc{ .title = "Before" } );

  windows->SetTitle( id, "After" );
  EXPECT_EQ( windows->Title( id ), "After" );
  EXPECT_STREQ( SDL_GetWindowTitle( windows->NativeWindow( id ) ), "After" );

  windows->SetSize( id, std::array<int32_t, 2>{ 640, 480 } );
  EXPECT_EQ( windows->Size( id ), ( std::array<int32_t, 2>{ 640, 480 } ) );
  EXPECT_EQ( windows->PixelSize( id ), ( std::array<int32_t, 2>{ 640, 480 } ) );
}

TEST_F( SDLWindowManagerTest, SizeLimitsClampTheSize ) {
  const WindowID id = windows->OpenWindow( WindowDesc{ .size = std::array<int32_t, 2>{ 500, 500 } } );

  windows->SetMinimumSize( id, std::array<int32_t, 2>{ 200, 100 } );
  windows->SetMaximumSize( id, std::array<int32_t, 2>{ 900, 800 } );
  EXPECT_EQ( windows->MinimumSize( id ), ( std::array<int32_t, 2>{ 200, 100 } ) );
  EXPECT_EQ( windows->MaximumSize( id ), ( std::array<int32_t, 2>{ 900, 800 } ) );

  windows->SetSize( id, std::array<int32_t, 2>{ 50, 2000 } );
  EXPECT_EQ( windows->Size( id ), ( std::array<int32_t, 2>{ 200, 800 } ) );
}

TEST_F( SDLWindowManagerTest, ReadsStateChangedOutsideTheManager ) {
  const WindowID id = windows->OpenWindow( WindowDesc{ .title = "Mine" } );

  // Nothing is cached, so changes made straight through SDL show up.
  SDL_Window * native = windows->NativeWindow( id );
  ASSERT_TRUE( SDL_SetWindowTitle( native, "Changed" ) );
  ASSERT_TRUE( SDL_SetWindowSize( native, 320, 240 ) );
  EXPECT_EQ( windows->Title( id ), "Changed" );
  EXPECT_EQ( windows->Size( id ), ( std::array<int32_t, 2>{ 320, 240 } ) );
}

TEST_F( SDLWindowManagerTest, SwitchesBetweenWindowedAndFullscreen ) {
  const WindowID id = windows->OpenWindow( WindowDesc{} );

  windows->SetMode( id, WindowMode::Fullscreen );
  EXPECT_EQ( windows->Mode( id ), WindowMode::Fullscreen );
  EXPECT_EQ( SDL_GetWindowFullscreenMode( windows->NativeWindow( id ) ), nullptr ); // Borderless desktop fullscreen.

  windows->SetMode( id, WindowMode::Windowed );
  EXPECT_EQ( windows->Mode( id ), WindowMode::Windowed );

  const WindowID fullscreen = windows->OpenWindow( WindowDesc{ .mode = WindowMode::Fullscreen } );
  EXPECT_EQ( windows->Mode( fullscreen ), WindowMode::Fullscreen );
}

TEST_F( SDLWindowManagerTest, ShowsAndHides ) {
  const WindowID id = windows->OpenWindow( WindowDesc{ .hidden = true } );
  EXPECT_TRUE( windows->IsHidden( id ) );

  windows->Show( id );
  EXPECT_FALSE( windows->IsHidden( id ) );

  windows->Hide( id );
  EXPECT_TRUE( windows->IsHidden( id ) );
}

TEST_F( SDLWindowManagerTest, UnsupportedRequestsDoNotFail ) {
  // The offscreen driver cannot place, minimise, maximise or raise windows or change their resizability, so SDL
  // refuses or ignores these; the manager ignores the refusals.
  const WindowID id = windows->OpenWindow( WindowDesc{} );
  EXPECT_NO_THROW( windows->SetPosition( id, std::array<int32_t, 2>{ 10, 20 } ) );
  EXPECT_NO_THROW( windows->SetResizable( id, false ) );
  EXPECT_NO_THROW( windows->Minimise( id ) );
  EXPECT_NO_THROW( windows->Maximise( id ) );
  EXPECT_NO_THROW( windows->Restore( id ) );
  EXPECT_NO_THROW( windows->Raise( id ) );
  EXPECT_NO_THROW( std::ignore = windows->Position( id ) );
  EXPECT_NO_THROW( std::ignore = windows->IsFocused( id ) );
  EXPECT_TRUE( windows->IsOpen( id ) );
}

namespace {

// Records each window it is told about, and checks the window is still alive then.
class RecordingObserver final : public skye::window::SDLWindowObserver {
public:
  struct Closing {
    WindowID id         = 0;
    bool     nativeLive = false; // Whether SDL still knew the window when told.
  };

  std::vector<Closing> closing;

  void OnWindowClosing( WindowID window, SDL_Window * native ) override {
    closing.push_back( Closing{ .id = window, .nativeLive = SDL_GetWindowID( native ) != 0 } );
  }
};

}

TEST_F( SDLWindowManagerTest, TellsObserversBeforeClosingAWindow ) {
  auto           observer = RecordingObserver{};
  const WindowID a        = windows->OpenWindow( WindowDesc{ .title = "A" } );
  const WindowID b        = windows->OpenWindow( WindowDesc{ .title = "B" } );
  windows->AddObserver( observer );

  windows->CloseWindow( a );
  ASSERT_EQ( observer.closing.size(), 1u );
  EXPECT_EQ( observer.closing[0].id, a );
  EXPECT_TRUE( observer.closing[0].nativeLive );

  windows->RemoveObserver( observer );
  windows->CloseWindow( b );
  EXPECT_EQ( observer.closing.size(), 1u );
}

TEST_F( SDLWindowManagerTest, TellsObserversAboutWindowsOpenAtDestruction ) {
  auto           observer = RecordingObserver{};
  const WindowID a        = windows->OpenWindow( WindowDesc{ .title = "A" } );
  const WindowID b        = windows->OpenWindow( WindowDesc{ .title = "B" } );
  windows->CloseWindow( a );
  windows->AddObserver( observer );

  windows.reset();

  ASSERT_EQ( observer.closing.size(), 1u );
  EXPECT_EQ( observer.closing[0].id, b );
  EXPECT_TRUE( observer.closing[0].nativeLive );
}

TEST_F( SDLWindowManagerTest, FailsToAddAnObserverTwiceOrRemoveAnUnknownOne ) {
  auto observer = RecordingObserver{};
  EXPECT_THROW( windows->RemoveObserver( observer ), Failure );

  windows->AddObserver( observer );
  EXPECT_THROW( windows->AddObserver( observer ), Failure );
  windows->RemoveObserver( observer );
}

TEST_F( SDLWindowManagerTest, CheckIDFailsForClosedAndStaleWindows ) {
  if constexpr ( !skye::ID_GENERATIONS )
    GTEST_SKIP() << "Stale IDs are only detected when ID generations are enabled.";

  const WindowID stale = windows->OpenWindow( WindowDesc{} );
  EXPECT_NO_THROW( windows->CheckID( stale ) );
  EXPECT_THROW( windows->CheckID( 0 ), Failure );

  windows->CloseWindow( stale );
  EXPECT_THROW( windows->CheckID( stale ), Failure );

  const WindowID reused = windows->OpenWindow( WindowDesc{} );
  ASSERT_EQ( WindowIDs::IndexOf( reused ), WindowIDs::IndexOf( stale ) );
  EXPECT_NO_THROW( windows->CheckID( reused ) );
  EXPECT_THROW( windows->CheckID( stale ), Failure );
}
