#include "skye/Entity.hpp"
#include "skye/EntityID.hpp"
#include "skye/Util.hpp"
#include "skye/Vec2.hpp"
#include "skye/input/InputCodes.hpp"
#include "skye/input/InputEvent.hpp"
#include "skye/input/InputService.hpp"
#include "skye/input/InputSystem.hpp"
#include "skye/sdl/SDLInputService.hpp"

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
using skye::input::InputFrame;
using skye::input::Key;
using skye::input::MouseButton;
using skye::input::RawInputType;
using skye::input::SDLInputService;

// Builds a keyboard event as SDL would deliver it.
SDL_Event KeyEvent( SDL_Scancode scancode, bool down, uint64_t timestamp = 0, bool repeat = false ) {
  auto event          = SDL_Event{};
  event.type          = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
  event.key.scancode  = scancode;
  event.key.down      = down;
  event.key.repeat    = repeat;
  event.key.timestamp = timestamp;
  return event;
}

// Builds a mouse button event as SDL would deliver it.
SDL_Event ButtonEvent( Uint8 button, bool down, Vec2 position = {}, uint64_t timestamp = 0 ) {
  auto event             = SDL_Event{};
  event.type             = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
  event.button.button    = button;
  event.button.down      = down;
  event.button.x         = position.x;
  event.button.y         = position.y;
  event.button.timestamp = timestamp;
  return event;
}

SDL_Event MotionEvent( Vec2 position, Vec2 delta ) {
  auto event        = SDL_Event{};
  event.type        = SDL_EVENT_MOUSE_MOTION;
  event.motion.x    = position.x;
  event.motion.y    = position.y;
  event.motion.xrel = delta.x;
  event.motion.yrel = delta.y;
  return event;
}

SDL_Event WheelEvent( Vec2 delta, SDL_MouseWheelDirection direction = SDL_MOUSEWHEEL_NORMAL ) {
  auto event            = SDL_Event{};
  event.type            = SDL_EVENT_MOUSE_WHEEL;
  event.wheel.x         = delta.x;
  event.wheel.y         = delta.y;
  event.wheel.direction = direction;
  return event;
}

SDL_Event TextEvent( const char * text ) {
  auto event      = SDL_Event{};
  event.type      = SDL_EVENT_TEXT_INPUT;
  event.text.text = text;
  return event;
}

// Returns the frame gathered so far.
InputFrame Take( SDLInputService & service ) {
  auto frame = InputFrame{};
  service.TakeFrame( frame );
  return frame;
}

}

TEST( SDLInputServiceTest, TranslatesKeyPressesAndReleases ) {
  auto service = SDLInputService{ nullptr };
  EXPECT_TRUE( service.ProcessEvent( KeyEvent( SDL_SCANCODE_W, true, 1000 ) ) );
  EXPECT_TRUE( service.ProcessEvent( KeyEvent( SDL_SCANCODE_W, false, 2000 ) ) );

  const InputFrame frame = Take( service );
  ASSERT_EQ( frame.events.size(), 2 );
  EXPECT_EQ( frame.events[0].type, RawInputType::KeyDown );
  EXPECT_EQ( frame.events[0].key, Key::W );
  EXPECT_EQ( frame.events[0].timestamp, 1000 );
  EXPECT_EQ( frame.events[1].type, RawInputType::KeyUp );
  EXPECT_EQ( frame.events[1].key, Key::W );
  EXPECT_EQ( frame.events[1].timestamp, 2000 );
}

TEST( SDLInputServiceTest, MapsScancodesToKeys ) {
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

  auto service = SDLInputService{ nullptr };
  for ( const auto & [scancode, key] : expected )
    std::ignore = service.ProcessEvent( KeyEvent( scancode, true ) );

  const InputFrame frame = Take( service );
  ASSERT_EQ( frame.events.size(), expected.size() );
  for ( size_t i = 0; i < expected.size(); ++i )
    EXPECT_EQ( frame.events[i].key, expected[i].second ) << "scancode " << expected[i].first;
}

TEST( SDLInputServiceTest, DropsRepeatsAndUnknownKeys ) {
  auto service = SDLInputService{ nullptr };
  EXPECT_TRUE( service.ProcessEvent( KeyEvent( SDL_SCANCODE_A, true, 0, true ) ) );
  EXPECT_TRUE( service.ProcessEvent( KeyEvent( SDL_SCANCODE_MUTE, true ) ) );
  EXPECT_TRUE( Take( service ).events.empty() );
}

TEST( SDLInputServiceTest, TranslatesMouseButtons ) {
  auto service = SDLInputService{ nullptr };
  EXPECT_TRUE( service.ProcessEvent( ButtonEvent( SDL_BUTTON_LEFT, true, Vec2{ 5, 6 }, 10 ) ) );
  EXPECT_TRUE( service.ProcessEvent( ButtonEvent( SDL_BUTTON_RIGHT, true ) ) );
  EXPECT_TRUE( service.ProcessEvent( ButtonEvent( SDL_BUTTON_MIDDLE, true ) ) );
  EXPECT_TRUE( service.ProcessEvent( ButtonEvent( SDL_BUTTON_X1, true ) ) );
  EXPECT_TRUE( service.ProcessEvent( ButtonEvent( SDL_BUTTON_X2, false, Vec2{ 7, 8 } ) ) );

  const InputFrame frame = Take( service );
  ASSERT_EQ( frame.events.size(), 5 );
  EXPECT_EQ( frame.events[0].type, RawInputType::MouseButtonDown );
  EXPECT_EQ( frame.events[0].button, MouseButton::Left );
  EXPECT_EQ( frame.events[0].timestamp, 10 );
  EXPECT_EQ( frame.events[1].button, MouseButton::Right );
  EXPECT_EQ( frame.events[2].button, MouseButton::Middle );
  EXPECT_EQ( frame.events[3].button, MouseButton::X1 );
  EXPECT_EQ( frame.events[4].type, RawInputType::MouseButtonUp );
  EXPECT_EQ( frame.events[4].button, MouseButton::X2 );
  EXPECT_EQ( service.MousePosition(), ( Vec2{ 7, 8 } ) );
}

TEST( SDLInputServiceTest, DropsUnknownButtonsButKeepsTheirPosition ) {
  auto service = SDLInputService{ nullptr };
  EXPECT_TRUE( service.ProcessEvent( ButtonEvent( 9, true, Vec2{ 3, 4 } ) ) );
  EXPECT_TRUE( Take( service ).events.empty() );
  EXPECT_EQ( service.MousePosition(), ( Vec2{ 3, 4 } ) );
}

TEST( SDLInputServiceTest, AccumulatesMotionAndWheel ) {
  auto service = SDLInputService{ nullptr };
  EXPECT_TRUE( service.ProcessEvent( MotionEvent( Vec2{ 10, 10 }, Vec2{ 2, 3 } ) ) );
  EXPECT_TRUE( service.ProcessEvent( MotionEvent( Vec2{ 11, 9 }, Vec2{ 1, -1 } ) ) );
  EXPECT_TRUE( service.ProcessEvent( WheelEvent( Vec2{ 0, 1 } ) ) );
  EXPECT_TRUE( service.ProcessEvent( WheelEvent( Vec2{ 1, 2 }, SDL_MOUSEWHEEL_FLIPPED ) ) );

  const InputFrame frame = Take( service );
  EXPECT_EQ( frame.mouseDelta, ( Vec2{ 3, 2 } ) );
  EXPECT_EQ( frame.wheelDelta, ( Vec2{ -1, -1 } ) );
  EXPECT_EQ( service.MousePosition(), ( Vec2{ 11, 9 } ) );

  const InputFrame next = Take( service );
  EXPECT_EQ( next.mouseDelta, Vec2{} );
  EXPECT_EQ( next.wheelDelta, Vec2{} );
}

TEST( SDLInputServiceTest, GathersText ) {
  auto service = SDLInputService{ nullptr };
  EXPECT_TRUE( service.ProcessEvent( TextEvent( "ab" ) ) );
  EXPECT_TRUE( service.ProcessEvent( TextEvent( "c" ) ) );
  EXPECT_EQ( Take( service ).text, "abc" );
  EXPECT_TRUE( Take( service ).text.empty() );
}

TEST( SDLInputServiceTest, IgnoresNonInputEvents ) {
  auto service = SDLInputService{ nullptr };
  auto quit    = SDL_Event{};
  quit.type    = SDL_EVENT_QUIT;
  EXPECT_FALSE( service.ProcessEvent( quit ) );

  auto resized = SDL_Event{};
  resized.type = SDL_EVENT_WINDOW_RESIZED;
  EXPECT_FALSE( service.ProcessEvent( resized ) );
}

TEST( SDLInputServiceTest, RecordsCursorModeAndTextInputWithoutAWindow ) {
  auto service = SDLInputService{ nullptr };
  EXPECT_EQ( service.CurrentCursorMode(), CursorMode::Normal );
  service.SetCursorMode( CursorMode::Relative );
  EXPECT_EQ( service.CurrentCursorMode(), CursorMode::Relative );

  EXPECT_FALSE( service.IsTextInputActive() );
  service.StartTextInput();
  EXPECT_TRUE( service.IsTextInputActive() );
  service.StopTextInput();
  EXPECT_FALSE( service.IsTextInputActive() );
}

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

TEST( SDLInputServiceTest, DrivesAnInputSystemsActions ) {
  // States and IsDown() poll SDL's device state, which needs SDL's video subsystem, so only actions are driven here.
  auto       registry = skye::EntityRegistry{};
  auto       service  = SDLInputService{ nullptr };
  auto       input    = skye::input::InputSystem{ registry, service };
  const auto jump     = input.NewAction();
  auto       count    = 0;
  input.MapAction( Key::Space, skye::input::Trigger::Pressed, jump );
  input.AddComponent( input.CreateLayer(), registry.CreateEntity(), std::make_unique<CountingComponent>( count ), { jump } );

  std::ignore = service.ProcessEvent( KeyEvent( SDL_SCANCODE_SPACE, true ) );
  std::ignore = service.ProcessEvent( KeyEvent( SDL_SCANCODE_SPACE, true, 0, true ) );
  input.Update();
  EXPECT_EQ( count, 1 );
  EXPECT_TRUE( input.WasPressed( jump ) );
}

// Reading SDL's keyboard and mouse state needs SDL's video subsystem and real device events, so only the
// registration checks, which fail before SDL is asked, are tested here.
TEST( SDLInputServiceTest, PollingUnregisteredInputsFails ) {
  auto service = SDLInputService{ nullptr };
  EXPECT_THROW( std::ignore = service.IsDown( Key::W ), skye::util::Failure );
  EXPECT_THROW( std::ignore = service.IsDown( MouseButton::Left ), skye::util::Failure );
  EXPECT_THROW( service.TrackForPolling( Key::Unknown ), skye::util::Failure );
  EXPECT_THROW( service.TrackForPolling( Key::Count ), skye::util::Failure );
  EXPECT_THROW( service.TrackForPolling( static_cast<MouseButton>( 9 ) ), skye::util::Failure );

  service.TrackForPolling( Key::W );
  EXPECT_THROW( std::ignore = service.IsDown( Key::S ), skye::util::Failure );
}

TEST( SDLInputServiceTest, StampsFramesWithSDLTime ) {
  auto           service = SDLInputService{ nullptr };
  const uint64_t before  = SDL_GetTicksNS();
  const auto     frame   = Take( service );
  EXPECT_GE( frame.timestamp, before );
  EXPECT_LE( frame.timestamp, SDL_GetTicksNS() );
}
