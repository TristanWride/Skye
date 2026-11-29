#include "skye/Config.hpp"
#include "skye/Entity.hpp"
#include "skye/EntityID.hpp"
#include "skye/IDConfig.hpp"
#include "skye/Util.hpp"
#include "skye/WindowID.hpp"
#include "skye/input/InputCodes.hpp"
#include "skye/input/InputEvent.hpp"
#include "skye/input/InputService.hpp"
#include "skye/input/InputSystem.hpp"
#include "skye/sdl/SDLInputService.hpp"
#include "skye/sdl/SDLWindowManager.hpp"
#include "skye/testing/InputDriver.hpp"
#include "skye/testing/MockStorage.hpp"
#include "skye/testing/PlatformInput.hpp"
#include "skye/testing/RecordingEventHandler.hpp"
#include "skye/window/WindowManager.hpp"

#include <SDL3/SDL.h>
#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

namespace {

using skye::WindowID;
using skye::input::CursorMode;
using skye::input::Key;
using skye::input::MouseButton;
using skye::input::SDLInputService;
using skye::testing::PlatformInput;
using skye::testing::PlatformInputType;
using skye::testing::RecordingEventHandler;
using skye::util::Failure;
using skye::window::SDLWindowManager;
using skye::window::WindowDesc;

// Builds a keyboard event as SDL would deliver it.
SDL_Event KeyEvent( SDL_Scancode scancode, bool down, uint64_t timestamp = 1, bool repeat = false ) {
  auto event          = SDL_Event{};
  event.type          = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
  event.key.scancode  = scancode;
  event.key.down      = down;
  event.key.repeat    = repeat;
  event.key.timestamp = timestamp;
  return event;
}

// Builds a mouse button event as SDL would deliver it.
SDL_Event ButtonEvent( Uint8 button, bool down, std::array<float, 2> position = {}, uint64_t timestamp = 1 ) {
  auto event             = SDL_Event{};
  event.type             = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
  event.button.button    = button;
  event.button.down      = down;
  event.button.x         = position[0];
  event.button.y         = position[1];
  event.button.timestamp = timestamp;
  return event;
}

// Builds a mouse motion event.
SDL_Event MotionEvent( std::array<float, 2> position, std::array<float, 2> delta, uint64_t timestamp = 1 ) {
  auto event             = SDL_Event{};
  event.type             = SDL_EVENT_MOUSE_MOTION;
  event.motion.x         = position[0];
  event.motion.y         = position[1];
  event.motion.xrel      = delta[0];
  event.motion.yrel      = delta[1];
  event.motion.timestamp = timestamp;
  return event;
}

// Builds a mouse wheel event.
SDL_Event WheelEvent( std::array<float, 2> delta, SDL_MouseWheelDirection direction = SDL_MOUSEWHEEL_NORMAL, uint64_t timestamp = 1 ) {
  auto event            = SDL_Event{};
  event.type            = SDL_EVENT_MOUSE_WHEEL;
  event.wheel.x         = delta[0];
  event.wheel.y         = delta[1];
  event.wheel.direction = direction;
  event.wheel.timestamp = timestamp;
  return event;
}

// Builds a text input event viewing text, which must outlive the event.
SDL_Event TextEvent( const char * text, uint64_t timestamp = 1 ) {
  auto event           = SDL_Event{};
  event.type           = SDL_EVENT_TEXT_INPUT;
  event.text.text      = text;
  event.text.timestamp = timestamp;
  return event;
}

// Builds an event that carries only a type and a timestamp.
SDL_Event PlainEvent( SDL_EventType type, uint64_t timestamp = 1 ) {
  auto event             = SDL_Event{};
  event.type             = type;
  event.common.timestamp = timestamp;
  return event;
}

// Builds a window event with its two data values.
SDL_Event WindowEvent( SDL_EventType type, int data1 = 0, int data2 = 0, uint64_t timestamp = 1 ) {
  auto event             = SDL_Event{};
  event.type             = type;
  event.window.data1     = data1;
  event.window.data2     = data2;
  event.window.timestamp = timestamp;
  return event;
}

// Returns the event with its SDL window ID set, in whichever member its type uses.
SDL_Event InWindow( SDL_Event event, SDL_WindowID windowID ) {
  switch ( event.type ) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
      event.key.windowID = windowID;
      break;

    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
      event.button.windowID = windowID;
      break;

    case SDL_EVENT_MOUSE_MOTION:
      event.motion.windowID = windowID;
      break;

    case SDL_EVENT_MOUSE_WHEEL:
      event.wheel.windowID = windowID;
      break;

    case SDL_EVENT_TEXT_INPUT:
      event.text.windowID = windowID;
      break;

    default:
      event.window.windowID = windowID;
      break;
  }
  return event;
}

// Runs SDL's offscreen video driver through a window manager, which needs no display, so that SDL window IDs can be
// mapped to WindowIDs. Events are built directly and handed to the service; SDL's queue is never used.
class SDLInputServiceTest : public ::testing::Test {
protected:
  std::optional<SDLWindowManager> windows;
  std::optional<SDLInputService>  service;
  RecordingEventHandler           handler;

  void SetUp() override {
    ASSERT_TRUE( SDL_SetHint( SDL_HINT_VIDEO_DRIVER, "offscreen" ) );
    windows.emplace();
    ASSERT_STREQ( SDL_GetCurrentVideoDriver(), "offscreen" );
    service.emplace( *windows );
  }

  void TearDown() override {
    service.reset();
    windows.reset();
    SDL_Quit();
  }

  // Hands the event to the service.
  void Handle( const SDL_Event & event ) {
    service->HandleEvent( event, handler );
  }

  // Returns the SDL window ID of a window the manager opened.
  SDL_WindowID SDLIDOf( WindowID window ) const {
    return SDL_GetWindowID( windows->NativeWindow( window ) );
  }
};

}

TEST_F( SDLInputServiceTest, HandleEventInvokesOneCallbackBeforeReturning ) {
  Handle( KeyEvent( SDL_SCANCODE_W, true ) );
  EXPECT_EQ( handler.Events().size(), 1 );
  Handle( KeyEvent( SDL_SCANCODE_W, false ) );
  EXPECT_EQ( handler.Events().size(), 2 );
}

TEST_F( SDLInputServiceTest, TranslatesKeyPressesAndReleases ) {
  Handle( KeyEvent( SDL_SCANCODE_W, true, 1000 ) );
  Handle( KeyEvent( SDL_SCANCODE_W, false, 2000 ) );

  ASSERT_EQ( handler.Events().size(), 2 );
  EXPECT_EQ( handler.Events()[0], ( PlatformInput{ .type = PlatformInputType::Key, .key = Key::W, .down = true, .timestamp = 1000 } ) );
  EXPECT_EQ( handler.Events()[1], ( PlatformInput{ .type = PlatformInputType::Key, .key = Key::W, .down = false, .timestamp = 2000 } ) );
}

TEST_F( SDLInputServiceTest, MapsScancodesToKeys ) {
  const auto expected = std::vector<std::pair<SDL_Scancode, Key>>{
    { SDL_SCANCODE_A, Key::A },
    { SDL_SCANCODE_Z, Key::Z },
    { SDL_SCANCODE_0, Key::Num0 },
    { SDL_SCANCODE_1, Key::Num1 },
    { SDL_SCANCODE_9, Key::Num9 },
    { SDL_SCANCODE_F1, Key::F1 },
    { SDL_SCANCODE_F12, Key::F12 },
    { SDL_SCANCODE_UP, Key::Up },
    { SDL_SCANCODE_RIGHT, Key::Right },
    { SDL_SCANCODE_SPACE, Key::Space },
    { SDL_SCANCODE_RETURN, Key::Enter },
    { SDL_SCANCODE_ESCAPE, Key::Escape },
    { SDL_SCANCODE_PAGEDOWN, Key::PageDown },
    { SDL_SCANCODE_LSHIFT, Key::LeftShift },
    { SDL_SCANCODE_RCTRL, Key::RightCtrl },
    { SDL_SCANCODE_RALT, Key::RightAlt },
    { SDL_SCANCODE_LGUI, Key::LeftSuper },
    { SDL_SCANCODE_GRAVE, Key::Grave },
    { SDL_SCANCODE_SLASH, Key::Slash },
    { SDL_SCANCODE_KP_0, Key::Keypad0 },
    { SDL_SCANCODE_KP_1, Key::Keypad1 },
    { SDL_SCANCODE_KP_9, Key::Keypad9 },
    { SDL_SCANCODE_KP_ENTER, Key::KeypadEnter },
    { SDL_SCANCODE_KP_PERIOD, Key::KeypadPeriod },
  };

  for ( const auto & [scancode, key] : expected )
    Handle( KeyEvent( scancode, true ) );

  ASSERT_EQ( handler.Events().size(), expected.size() );
  for ( size_t i = 0; i < expected.size(); ++i )
    EXPECT_EQ( handler.Events()[i].key, expected[i].second ) << "scancode " << expected[i].first;
}

TEST_F( SDLInputServiceTest, DropsRepeatsAndUnknownKeys ) {
  Handle( KeyEvent( SDL_SCANCODE_A, true, 1, true ) );
  Handle( KeyEvent( SDL_SCANCODE_MUTE, true ) );
  EXPECT_TRUE( handler.Events().empty() );
}

TEST_F( SDLInputServiceTest, TranslatesMouseButtons ) {
  Handle( ButtonEvent( SDL_BUTTON_LEFT, true, std::array<float, 2>{ 5, 6 }, 10 ) );
  Handle( ButtonEvent( SDL_BUTTON_RIGHT, true ) );
  Handle( ButtonEvent( SDL_BUTTON_MIDDLE, true ) );
  Handle( ButtonEvent( SDL_BUTTON_X1, true ) );
  Handle( ButtonEvent( SDL_BUTTON_X2, false, std::array<float, 2>{ 7, 8 } ) );
  Handle( ButtonEvent( 9, true ) ); // Skye has no code for it: dropped.

  ASSERT_EQ( handler.Events().size(), 5 );
  EXPECT_EQ( handler.Events()[0], ( PlatformInput{ .type = PlatformInputType::MouseButton, .button = MouseButton::Left, .down = true, .position = std::array<float, 2>{ 5, 6 }, .timestamp = 10 } ) );
  EXPECT_EQ( handler.Events()[1].button, MouseButton::Right );
  EXPECT_EQ( handler.Events()[2].button, MouseButton::Middle );
  EXPECT_EQ( handler.Events()[3].button, MouseButton::X1 );
  EXPECT_EQ( handler.Events()[4], ( PlatformInput{ .type = PlatformInputType::MouseButton, .button = MouseButton::X2, .down = false, .position = std::array<float, 2>{ 7, 8 }, .timestamp = 1 } ) );
}

TEST_F( SDLInputServiceTest, TranslatesMotionWithoutAccumulating ) {
  Handle( MotionEvent( std::array<float, 2>{ 10, 10 }, std::array<float, 2>{ 2, 3 }, 5 ) );
  Handle( MotionEvent( std::array<float, 2>{ 11, 9 }, std::array<float, 2>{ 1, -1 }, 6 ) );

  ASSERT_EQ( handler.Events().size(), 2 );
  EXPECT_EQ( handler.Events()[0], ( PlatformInput{ .type = PlatformInputType::MouseMotion, .position = std::array<float, 2>{ 10, 10 }, .vector = std::array<float, 2>{ 2, 3 }, .timestamp = 5 } ) );
  EXPECT_EQ( handler.Events()[1], ( PlatformInput{ .type = PlatformInputType::MouseMotion, .position = std::array<float, 2>{ 11, 9 }, .vector = std::array<float, 2>{ 1, -1 }, .timestamp = 6 } ) );
}

TEST_F( SDLInputServiceTest, UndoesFlippedWheels ) {
  Handle( WheelEvent( std::array<float, 2>{ 0, 1 }, SDL_MOUSEWHEEL_NORMAL, 7 ) );
  Handle( WheelEvent( std::array<float, 2>{ 1, 2 }, SDL_MOUSEWHEEL_FLIPPED ) );

  ASSERT_EQ( handler.Events().size(), 2 );
  EXPECT_EQ( handler.Events()[0], ( PlatformInput{ .type = PlatformInputType::MouseWheel, .vector = std::array<float, 2>{ 0, 1 }, .timestamp = 7 } ) );
  EXPECT_EQ( handler.Events()[1].vector, ( std::array<float, 2>{ -1, -2 } ) );
}

TEST_F( SDLInputServiceTest, TranslatesTextOneEventAtATime ) {
  Handle( TextEvent( "ab", 3 ) );
  Handle( TextEvent( "\xC3\xA9" ) );
  Handle( TextEvent( nullptr ) ); // No text: dropped.

  ASSERT_EQ( handler.Events().size(), 2 );
  EXPECT_EQ( handler.Events()[0], ( PlatformInput{ .type = PlatformInputType::Text, .text = "ab", .timestamp = 3 } ) );
  EXPECT_EQ( handler.Events()[1].text, "\xC3\xA9" );
}

TEST_F( SDLInputServiceTest, TranslatesQuitAndWindowEvents ) {
  const WindowID window = windows->OpenWindow( WindowDesc{ .title = "Main" } );
  const auto     sdlID  = SDLIDOf( window );
  Handle( PlainEvent( SDL_EVENT_QUIT, 11 ) );
  Handle( InWindow( WindowEvent( SDL_EVENT_WINDOW_RESIZED, 1280, 720, 12 ), sdlID ) );
  Handle( InWindow( WindowEvent( SDL_EVENT_WINDOW_FOCUS_LOST, 0, 0, 13 ), sdlID ) );
  Handle( InWindow( WindowEvent( SDL_EVENT_WINDOW_FOCUS_GAINED, 0, 0, 14 ), sdlID ) );
  Handle( InWindow( WindowEvent( SDL_EVENT_WINDOW_CLOSE_REQUESTED, 0, 0, 15 ), sdlID ) );

  const auto expected = std::vector<PlatformInput>{
    { .type = PlatformInputType::Quit, .timestamp = 11 },
    { .type = PlatformInputType::WindowResized, .vector = std::array<float, 2>{ 1280, 720 }, .window = window, .timestamp = 12 },
    { .type = PlatformInputType::WindowFocus, .down = false, .window = window, .timestamp = 13 },
    { .type = PlatformInputType::WindowFocus, .down = true, .window = window, .timestamp = 14 },
    { .type = PlatformInputType::WindowCloseRequested, .window = window, .timestamp = 15 },
  };
  ASSERT_EQ( handler.Events().size(), expected.size() );
  for ( size_t i = 0; i < expected.size(); ++i )
    EXPECT_EQ( handler.Events()[i], expected[i] ) << "event " << i;

  // A close request is only a request: the window stays open.
  EXPECT_TRUE( windows->IsOpen( window ) );
}

TEST_F( SDLInputServiceTest, OtherEventsInvokeNothing ) {
  // Pixel size changes are not resizes: sizes are reported in window coordinates only.
  Handle( WindowEvent( SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED, 2560, 1440 ) );
  Handle( WindowEvent( SDL_EVENT_WINDOW_MOVED, 10, 10 ) );
  Handle( PlainEvent( SDL_EVENT_USER ) );
  EXPECT_TRUE( handler.Events().empty() );
}

TEST_F( SDLInputServiceTest, EventsCarryTheirWindow ) {
  const WindowID first  = windows->OpenWindow( WindowDesc{ .title = "First" } );
  const WindowID second = windows->OpenWindow( WindowDesc{ .title = "Second" } );
  const auto     events = std::vector<SDL_Event>{
    KeyEvent( SDL_SCANCODE_A, true ),
    ButtonEvent( SDL_BUTTON_LEFT, true ),
    MotionEvent( std::array<float, 2>{ 1, 1 }, std::array<float, 2>{ 1, 1 } ),
    WheelEvent( std::array<float, 2>{ 0, 1 } ),
    TextEvent( "a" ),
    WindowEvent( SDL_EVENT_WINDOW_CLOSE_REQUESTED ),
    WindowEvent( SDL_EVENT_WINDOW_RESIZED, 10, 10 ),
    WindowEvent( SDL_EVENT_WINDOW_FOCUS_GAINED ),
  };

  for ( const WindowID window : { first, second } ) {
    handler.Clear();
    for ( const SDL_Event & event : events )
      Handle( InWindow( event, SDLIDOf( window ) ) );

    ASSERT_EQ( handler.Events().size(), events.size() );
    for ( size_t i = 0; i < events.size(); ++i )
      EXPECT_EQ( handler.Events()[i].window, window ) << "event " << i;
  }
}

TEST_F( SDLInputServiceTest, EventsFromUnknownWindowsCarryWindowZero ) {
  // A window SDL has but the manager did not open, one the manager has closed, and no window at all.
  SDL_Window * foreign = SDL_CreateWindow( "Foreign", 100, 100, 0 );
  ASSERT_NE( foreign, nullptr ) << SDL_GetError();
  const WindowID closed   = windows->OpenWindow( WindowDesc{} );
  const auto     closedID = SDLIDOf( closed );
  windows->CloseWindow( closed );

  for ( const SDL_WindowID sdlID : { SDL_GetWindowID( foreign ), closedID, SDL_WindowID{ 0 } } ) {
    handler.Clear();
    Handle( InWindow( KeyEvent( SDL_SCANCODE_A, true ), sdlID ) );
    Handle( InWindow( ButtonEvent( SDL_BUTTON_LEFT, true ), sdlID ) );
    Handle( InWindow( MotionEvent( std::array<float, 2>{}, std::array<float, 2>{} ), sdlID ) );
    Handle( InWindow( WheelEvent( std::array<float, 2>{ 0, 1 } ), sdlID ) );
    Handle( InWindow( TextEvent( "a" ), sdlID ) );
    Handle( InWindow( WindowEvent( SDL_EVENT_WINDOW_CLOSE_REQUESTED ), sdlID ) );
    Handle( InWindow( WindowEvent( SDL_EVENT_WINDOW_RESIZED, 1, 1 ), sdlID ) );
    Handle( InWindow( WindowEvent( SDL_EVENT_WINDOW_FOCUS_LOST ), sdlID ) );

    ASSERT_EQ( handler.Events().size(), 8 );
    for ( const PlatformInput & event : handler.Events() )
      EXPECT_EQ( event.window, 0u );
  }
  SDL_DestroyWindow( foreign );
}

TEST_F( SDLInputServiceTest, CursorModeIsPerWindowAndReadFromSDL ) {
  const WindowID first  = windows->OpenWindow( WindowDesc{ .title = "First" } );
  const WindowID second = windows->OpenWindow( WindowDesc{ .title = "Second" } );
  EXPECT_EQ( service->CurrentCursorMode( first ), CursorMode::Normal );

  // Relative mode is a per-window SDL flag, which the offscreen driver keeps.
  service->SetCursorMode( first, CursorMode::Relative );
  EXPECT_TRUE( SDL_GetWindowRelativeMouseMode( windows->NativeWindow( first ) ) );
  EXPECT_EQ( service->CurrentCursorMode( first ), CursorMode::Relative );
  EXPECT_EQ( service->CurrentCursorMode( second ), CursorMode::Normal );

  // Hiding is global in SDL, so every window not in relative mode reports Hidden.
  service->SetCursorMode( second, CursorMode::Hidden );
  EXPECT_FALSE( SDL_CursorVisible() );
  EXPECT_EQ( service->CurrentCursorMode( second ), CursorMode::Hidden );
  EXPECT_EQ( service->CurrentCursorMode( first ), CursorMode::Relative );

  service->SetCursorMode( first, CursorMode::Normal );
  EXPECT_FALSE( SDL_GetWindowRelativeMouseMode( windows->NativeWindow( first ) ) );
  EXPECT_TRUE( SDL_CursorVisible() );
  EXPECT_EQ( service->CurrentCursorMode( first ), CursorMode::Normal );
  EXPECT_EQ( service->CurrentCursorMode( second ), CursorMode::Normal );
}

TEST_F( SDLInputServiceTest, TextInputIsPerWindowAndReadFromSDL ) {
  const WindowID first  = windows->OpenWindow( WindowDesc{ .title = "First" } );
  const WindowID second = windows->OpenWindow( WindowDesc{ .title = "Second" } );
  EXPECT_FALSE( service->IsTextInputActive( first ) );

  service->StartTextInput( first );
  EXPECT_TRUE( SDL_TextInputActive( windows->NativeWindow( first ) ) );
  EXPECT_TRUE( service->IsTextInputActive( first ) );
  EXPECT_FALSE( service->IsTextInputActive( second ) );

  service->StopTextInput( first );
  EXPECT_FALSE( service->IsTextInputActive( first ) );
}

TEST_F( SDLInputServiceTest, ClosedAndUnknownWindowIDsFail ) {
  if constexpr ( !skye::ID_GENERATIONS )
    GTEST_SKIP() << "Stale IDs are only detected when ID generations are enabled.";

  const WindowID closed = windows->OpenWindow( WindowDesc{} );
  windows->CloseWindow( closed );
  for ( const WindowID window : { WindowID{ 0 }, closed } ) {
    EXPECT_THROW( service->SetCursorMode( window, CursorMode::Hidden ), Failure );
    EXPECT_THROW( std::ignore = service->CurrentCursorMode( window ), Failure );
    EXPECT_THROW( service->StartTextInput( window ), Failure );
    EXPECT_THROW( service->StopTextInput( window ), Failure );
    EXPECT_THROW( std::ignore = service->IsTextInputActive( window ), Failure );
  }
}

TEST_F( SDLInputServiceTest, InvalidCursorModesFail ) {
  const WindowID open = windows->OpenWindow( WindowDesc{} );
  EXPECT_THROW( service->SetCursorMode( open, static_cast<CursorMode>( 7 ) ), Failure );
}

// The offscreen driver gives a newly shown window mouse focus, which stands in for the mouse entering it.
TEST_F( SDLInputServiceTest, MouseFocusWindowMapsSDLsMouseFocus ) {
  EXPECT_EQ( SDL_GetMouseFocus(), nullptr );
  EXPECT_EQ( service->MouseFocusWindow(), 0u );

  const WindowID window = windows->OpenWindow( WindowDesc{} );
  ASSERT_EQ( SDL_GetMouseFocus(), windows->NativeWindow( window ) );
  EXPECT_EQ( service->MouseFocusWindow(), window );

  // A window the manager does not know maps to 0.
  SDL_Window * foreign = SDL_CreateWindow( "Foreign", 100, 100, 0 );
  ASSERT_NE( foreign, nullptr ) << SDL_GetError();
  ASSERT_EQ( SDL_GetMouseFocus(), foreign );
  EXPECT_EQ( service->MouseFocusWindow(), 0u );
  SDL_DestroyWindow( foreign );

  windows->CloseWindow( window );
  EXPECT_EQ( service->MouseFocusWindow(), 0u );
}

namespace {

// Logs the events it receives.
class LoggingComponent final : public skye::input::InputComponent {
private:
  std::vector<skye::input::InputEvent> & log_;

public:
  explicit LoggingComponent( std::vector<skye::input::InputEvent> & log )
    : log_{ log } {}

  skye::input::InputHandlerResult OnInputEvent( skye::EntityID, const skye::input::InputEvent & event, skye::input::InputSystem & ) override {
    log_.push_back( event );
    return skye::input::InputHandlerResult::Continue;
  }
};

}

TEST_F( SDLInputServiceTest, DrivesAnInputSystem ) {
  // States and IsDown() poll SDL's device state, which only SDL's own event pumping updates, so only events are driven
  // here.
  const WindowID window   = windows->OpenWindow( WindowDesc{} );
  auto           registry = skye::EntityRegistry{};
  auto           storage  = skye::testing::MockStorage{};
  auto           config   = skye::ConfigManager{ storage };
  auto           input    = skye::input::InputSystem{ registry, *service, config };
  const auto     jump     = input.NewAction( "test.jump", "Test.Jump" );
  auto           log      = std::vector<skye::input::InputEvent>{};
  input.MapAction( Key::Space, skye::input::Trigger::Pressed, jump );
  input.AddComponent( input.CreateLayer(), registry.CreateEntity(), std::make_unique<LoggingComponent>( log ), { jump, input.Quit(), input.WindowCloseRequested() } );

  service->HandleEvent( InWindow( KeyEvent( SDL_SCANCODE_SPACE, true ), SDLIDOf( window ) ), skye::testing::InputDriver::EventHandler( input ) );
  service->HandleEvent( KeyEvent( SDL_SCANCODE_SPACE, true, 1, true ), skye::testing::InputDriver::EventHandler( input ) );
  service->HandleEvent( InWindow( WindowEvent( SDL_EVENT_WINDOW_CLOSE_REQUESTED ), SDLIDOf( window ) ), skye::testing::InputDriver::EventHandler( input ) );
  service->HandleEvent( PlainEvent( SDL_EVENT_QUIT ), skye::testing::InputDriver::EventHandler( input ) );
  skye::testing::InputDriver::PollStates( input );

  ASSERT_EQ( log.size(), 3 );
  EXPECT_EQ( log[0].input, jump );
  EXPECT_EQ( log[0].window, window );
  EXPECT_EQ( log[1].input, input.WindowCloseRequested() );
  EXPECT_EQ( log[1].window, window );
  EXPECT_EQ( log[2].input, input.Quit() );
  EXPECT_EQ( log[2].window, 0u );
}

// Reading SDL's keyboard and mouse state needs real device events, so only the registration checks, which fail before
// SDL is asked, are tested here.
TEST_F( SDLInputServiceTest, PollingUnregisteredInputsFails ) {
  EXPECT_THROW( std::ignore = service->IsDown( Key::W ), Failure );
  EXPECT_THROW( std::ignore = service->IsDown( MouseButton::Left ), Failure );
  EXPECT_THROW( service->TrackForPolling( Key::Unknown ), Failure );
  EXPECT_THROW( service->TrackForPolling( Key::Count ), Failure );
  EXPECT_THROW( service->TrackForPolling( static_cast<MouseButton>( 9 ) ), Failure );

  service->TrackForPolling( Key::W );
  EXPECT_THROW( std::ignore = service->IsDown( Key::S ), Failure );
  EXPECT_FALSE( service->IsDown( Key::W ) );
}

TEST_F( SDLInputServiceTest, NowIsSDLTime ) {
  const uint64_t before = SDL_GetTicksNS();
  const uint64_t now    = service->Now();
  EXPECT_GE( now, before );
  EXPECT_LE( now, SDL_GetTicksNS() );
}
