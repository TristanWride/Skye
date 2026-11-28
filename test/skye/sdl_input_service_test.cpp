#include "skye/Entity.hpp"
#include "skye/EntityID.hpp"
#include "skye/Util.hpp"
#include "skye/Vec2.hpp"
#include "skye/input/InputCodes.hpp"
#include "skye/input/InputEvent.hpp"
#include "skye/input/InputService.hpp"
#include "skye/input/InputSystem.hpp"
#include "skye/sdl/SDLInputService.hpp"
#include "skye/testing/PlatformInput.hpp"
#include "skye/testing/RecordingEventHandler.hpp"

#include <SDL3/SDL.h>
#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <tuple>
#include <utility>
#include <vector>

namespace {

using skye::Vec2;
using skye::input::CursorMode;
using skye::input::Key;
using skye::input::MouseButton;
using skye::input::SDLInputService;
using skye::testing::PlatformInput;
using skye::testing::PlatformInputType;
using skye::testing::RecordingEventHandler;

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
SDL_Event ButtonEvent( Uint8 button, bool down, Vec2 position = {}, uint64_t timestamp = 1 ) {
  auto event             = SDL_Event{};
  event.type             = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
  event.button.button    = button;
  event.button.down      = down;
  event.button.x         = position.x;
  event.button.y         = position.y;
  event.button.timestamp = timestamp;
  return event;
}

// Builds a mouse motion event.
SDL_Event MotionEvent( Vec2 position, Vec2 delta, uint64_t timestamp = 1 ) {
  auto event             = SDL_Event{};
  event.type             = SDL_EVENT_MOUSE_MOTION;
  event.motion.x         = position.x;
  event.motion.y         = position.y;
  event.motion.xrel      = delta.x;
  event.motion.yrel      = delta.y;
  event.motion.timestamp = timestamp;
  return event;
}

// Builds a mouse wheel event.
SDL_Event WheelEvent( Vec2 delta, SDL_MouseWheelDirection direction = SDL_MOUSEWHEEL_NORMAL, uint64_t timestamp = 1 ) {
  auto event            = SDL_Event{};
  event.type            = SDL_EVENT_MOUSE_WHEEL;
  event.wheel.x         = delta.x;
  event.wheel.y         = delta.y;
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

// Runs SDL's events subsystem, which works without a display, so tests can push events for the service to poll.
class SDLInputServiceTest : public ::testing::Test {
protected:
  SDLInputService       service{ nullptr };
  RecordingEventHandler handler;

  void SetUp() override {
    ASSERT_TRUE( SDL_Init( SDL_INIT_EVENTS ) ) << SDL_GetError();
    SDL_FlushEvents( SDL_EVENT_FIRST, SDL_EVENT_LAST );
  }

  void TearDown() override {
    SDL_Quit();
  }

  // Adds an event to SDL's queue.
  static void Push( SDL_Event event ) {
    ASSERT_TRUE( SDL_PushEvent( &event ) ) << SDL_GetError();
  }

  // Polls until SDL's queue is empty. Returns how many events were taken.
  int Drain() {
    auto taken = 0;
    while ( service.PollEvent( handler ) )
      ++taken;
    return taken;
  }
};

}

TEST_F( SDLInputServiceTest, PollEventTakesOneEventPerCallAndReturnsFalseWhenEmpty ) {
  EXPECT_FALSE( service.PollEvent( handler ) );

  Push( KeyEvent( SDL_SCANCODE_W, true ) );
  Push( KeyEvent( SDL_SCANCODE_W, false ) );
  EXPECT_TRUE( service.PollEvent( handler ) );
  EXPECT_EQ( handler.Events().size(), 1 );
  EXPECT_TRUE( service.PollEvent( handler ) );
  EXPECT_EQ( handler.Events().size(), 2 );
  EXPECT_FALSE( service.PollEvent( handler ) );
}

TEST_F( SDLInputServiceTest, StoppingMidQueueLeavesTheRestInSDL ) {
  Push( PlainEvent( SDL_EVENT_QUIT ) );
  Push( KeyEvent( SDL_SCANCODE_A, true ) );
  EXPECT_TRUE( service.PollEvent( handler ) );
  EXPECT_EQ( SDL_PeepEvents( nullptr, 0, SDL_PEEKEVENT, SDL_EVENT_FIRST, SDL_EVENT_LAST ), 1 );

  EXPECT_EQ( Drain(), 1 );
  ASSERT_EQ( handler.Events().size(), 2 );
  EXPECT_EQ( handler.Events()[0].type, PlatformInputType::Quit );
  EXPECT_EQ( handler.Events()[1].key, Key::A );
}

TEST_F( SDLInputServiceTest, TranslatesKeyPressesAndReleases ) {
  Push( KeyEvent( SDL_SCANCODE_W, true, 1000 ) );
  Push( KeyEvent( SDL_SCANCODE_W, false, 2000 ) );
  EXPECT_EQ( Drain(), 2 );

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
    Push( KeyEvent( scancode, true ) );
  std::ignore = Drain();

  ASSERT_EQ( handler.Events().size(), expected.size() );
  for ( size_t i = 0; i < expected.size(); ++i )
    EXPECT_EQ( handler.Events()[i].key, expected[i].second ) << "scancode " << expected[i].first;
}

TEST_F( SDLInputServiceTest, DropsRepeatsAndUnknownKeysButStillTakesThem ) {
  Push( KeyEvent( SDL_SCANCODE_A, true, 1, true ) );
  Push( KeyEvent( SDL_SCANCODE_MUTE, true ) );
  EXPECT_TRUE( service.PollEvent( handler ) );
  EXPECT_TRUE( service.PollEvent( handler ) );
  EXPECT_FALSE( service.PollEvent( handler ) );
  EXPECT_TRUE( handler.Events().empty() );
}

TEST_F( SDLInputServiceTest, TranslatesMouseButtons ) {
  Push( ButtonEvent( SDL_BUTTON_LEFT, true, Vec2{ 5, 6 }, 10 ) );
  Push( ButtonEvent( SDL_BUTTON_RIGHT, true ) );
  Push( ButtonEvent( SDL_BUTTON_MIDDLE, true ) );
  Push( ButtonEvent( SDL_BUTTON_X1, true ) );
  Push( ButtonEvent( SDL_BUTTON_X2, false, Vec2{ 7, 8 } ) );
  Push( ButtonEvent( 9, true ) ); // Skye has no code for it: taken, but dropped.
  EXPECT_EQ( Drain(), 6 );

  ASSERT_EQ( handler.Events().size(), 5 );
  EXPECT_EQ( handler.Events()[0], ( PlatformInput{ .type = PlatformInputType::MouseButton, .button = MouseButton::Left, .down = true, .position = Vec2{ 5, 6 }, .timestamp = 10 } ) );
  EXPECT_EQ( handler.Events()[1].button, MouseButton::Right );
  EXPECT_EQ( handler.Events()[2].button, MouseButton::Middle );
  EXPECT_EQ( handler.Events()[3].button, MouseButton::X1 );
  EXPECT_EQ( handler.Events()[4], ( PlatformInput{ .type = PlatformInputType::MouseButton, .button = MouseButton::X2, .down = false, .position = Vec2{ 7, 8 }, .timestamp = 1 } ) );
}

TEST_F( SDLInputServiceTest, TranslatesMotionWithoutAccumulating ) {
  Push( MotionEvent( Vec2{ 10, 10 }, Vec2{ 2, 3 }, 5 ) );
  Push( MotionEvent( Vec2{ 11, 9 }, Vec2{ 1, -1 }, 6 ) );
  EXPECT_EQ( Drain(), 2 );

  ASSERT_EQ( handler.Events().size(), 2 );
  EXPECT_EQ( handler.Events()[0], ( PlatformInput{ .type = PlatformInputType::MouseMotion, .position = Vec2{ 10, 10 }, .vector = Vec2{ 2, 3 }, .timestamp = 5 } ) );
  EXPECT_EQ( handler.Events()[1], ( PlatformInput{ .type = PlatformInputType::MouseMotion, .position = Vec2{ 11, 9 }, .vector = Vec2{ 1, -1 }, .timestamp = 6 } ) );
}

TEST_F( SDLInputServiceTest, UndoesFlippedWheels ) {
  Push( WheelEvent( Vec2{ 0, 1 }, SDL_MOUSEWHEEL_NORMAL, 7 ) );
  Push( WheelEvent( Vec2{ 1, 2 }, SDL_MOUSEWHEEL_FLIPPED ) );
  EXPECT_EQ( Drain(), 2 );

  ASSERT_EQ( handler.Events().size(), 2 );
  EXPECT_EQ( handler.Events()[0], ( PlatformInput{ .type = PlatformInputType::MouseWheel, .vector = Vec2{ 0, 1 }, .timestamp = 7 } ) );
  EXPECT_EQ( handler.Events()[1].vector, ( Vec2{ -1, -2 } ) );
}

TEST_F( SDLInputServiceTest, TranslatesTextOneEventAtATime ) {
  Push( TextEvent( "ab", 3 ) );
  Push( TextEvent( "\xC3\xA9" ) );
  EXPECT_EQ( Drain(), 2 );

  ASSERT_EQ( handler.Events().size(), 2 );
  EXPECT_EQ( handler.Events()[0], ( PlatformInput{ .type = PlatformInputType::Text, .text = "ab", .timestamp = 3 } ) );
  EXPECT_EQ( handler.Events()[1].text, "\xC3\xA9" );
}

TEST_F( SDLInputServiceTest, TranslatesQuitAndWindowEvents ) {
  Push( PlainEvent( SDL_EVENT_QUIT, 11 ) );
  Push( WindowEvent( SDL_EVENT_WINDOW_RESIZED, 1280, 720, 12 ) );
  Push( WindowEvent( SDL_EVENT_WINDOW_FOCUS_LOST, 0, 0, 13 ) );
  Push( WindowEvent( SDL_EVENT_WINDOW_FOCUS_GAINED, 0, 0, 14 ) );
  EXPECT_EQ( Drain(), 4 );

  const auto expected = std::vector<PlatformInput>{
    { .type = PlatformInputType::Quit, .timestamp = 11 },
    { .type = PlatformInputType::WindowResized, .vector = Vec2{ 1280, 720 }, .timestamp = 12 },
    { .type = PlatformInputType::WindowFocus, .down = false, .timestamp = 13 },
    { .type = PlatformInputType::WindowFocus, .down = true, .timestamp = 14 },
  };
  ASSERT_EQ( handler.Events().size(), expected.size() );
  for ( size_t i = 0; i < expected.size(); ++i )
    EXPECT_EQ( handler.Events()[i], expected[i] ) << "event " << i;
}

TEST_F( SDLInputServiceTest, OtherEventsAreTakenButInvokeNothing ) {
  // Pixel size changes are not resizes: sizes are reported in window coordinates only.
  Push( WindowEvent( SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED, 2560, 1440 ) );
  Push( WindowEvent( SDL_EVENT_WINDOW_MOVED, 10, 10 ) );
  Push( PlainEvent( SDL_EVENT_USER ) );
  EXPECT_EQ( Drain(), 3 );
  EXPECT_TRUE( handler.Events().empty() );
}

TEST_F( SDLInputServiceTest, RecordsCursorModeAndTextInputWithoutAWindow ) {
  EXPECT_EQ( service.CurrentCursorMode(), CursorMode::Normal );
  service.SetCursorMode( CursorMode::Relative );
  EXPECT_EQ( service.CurrentCursorMode(), CursorMode::Relative );

  EXPECT_FALSE( service.IsTextInputActive() );
  service.StartTextInput();
  EXPECT_TRUE( service.IsTextInputActive() );
  service.StopTextInput();
  EXPECT_FALSE( service.IsTextInputActive() );
}

namespace {

// Counts the events it receives.
class CountingComponent final : public skye::input::InputComponent {
private:
  int & count_;

public:
  explicit CountingComponent( int & count )
    : count_{ count } {}

  skye::input::InputHandlerResult OnInputEvent( skye::EntityID, const skye::input::InputEvent &, skye::input::InputSystem & ) override {
    ++count_;
    return skye::input::InputHandlerResult::Continue;
  }
};

}

TEST_F( SDLInputServiceTest, DrivesAnInputSystem ) {
  // States and IsDown() poll SDL's device state, which needs SDL's video subsystem, so only events are driven here.
  auto       registry = skye::EntityRegistry{};
  auto       input    = skye::input::InputSystem{ registry, service };
  const auto jump     = input.NewAction();
  auto       jumps    = 0;
  auto       quits    = 0;
  input.MapAction( Key::Space, skye::input::Trigger::Pressed, jump );
  const skye::input::InputLayerID layer = input.CreateLayer();
  input.AddComponent( layer, registry.CreateEntity(), std::make_unique<CountingComponent>( jumps ), { jump } );
  input.AddComponent( layer, registry.CreateEntity(), std::make_unique<CountingComponent>( quits ), { input.Quit() } );

  Push( KeyEvent( SDL_SCANCODE_SPACE, true ) );
  Push( KeyEvent( SDL_SCANCODE_SPACE, true, 1, true ) );
  Push( PlainEvent( SDL_EVENT_QUIT ) );
  while ( input.PollEvent() ) {
  }
  EXPECT_EQ( jumps, 1 );
  EXPECT_EQ( quits, 1 );
}

// Reading SDL's keyboard and mouse state needs SDL's video subsystem and real device events, so only the
// registration checks, which fail before SDL is asked, are tested here.
TEST_F( SDLInputServiceTest, PollingUnregisteredInputsFails ) {
  EXPECT_THROW( std::ignore = service.IsDown( Key::W ), skye::util::Failure );
  EXPECT_THROW( std::ignore = service.IsDown( MouseButton::Left ), skye::util::Failure );
  EXPECT_THROW( service.TrackForPolling( Key::Unknown ), skye::util::Failure );
  EXPECT_THROW( service.TrackForPolling( Key::Count ), skye::util::Failure );
  EXPECT_THROW( service.TrackForPolling( static_cast<MouseButton>( 9 ) ), skye::util::Failure );

  service.TrackForPolling( Key::W );
  EXPECT_THROW( std::ignore = service.IsDown( Key::S ), skye::util::Failure );
}

TEST_F( SDLInputServiceTest, NowIsSDLTime ) {
  const uint64_t before = SDL_GetTicksNS();
  const uint64_t now    = service.Now();
  EXPECT_GE( now, before );
  EXPECT_LE( now, SDL_GetTicksNS() );
}
