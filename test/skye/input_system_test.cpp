#include "skye/Entity.hpp"
#include "skye/EntityID.hpp"
#include "skye/Util.hpp"
#include "skye/Vec2.hpp"
#include "skye/input/InputCodes.hpp"
#include "skye/input/InputEvent.hpp"
#include "skye/input/InputSystem.hpp"
#include "skye/testing/MockInputService.hpp"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <cstddef>
#include <functional>
#include <initializer_list>
#include <memory>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

using skye::EntityID;
using skye::Vec2;
using skye::input::CursorMode;
using skye::input::InputComponent;
using skye::input::InputEvent;
using skye::input::InputHandlerResult;
using skye::input::InputID;
using skye::input::InputLayerID;
using skye::input::InputSystem;
using skye::input::Key;
using skye::input::MouseButton;
using skye::input::Trigger;
using skye::testing::MockInputService;
using skye::util::Failure;

using Handler = std::function<InputHandlerResult( EntityID, const InputEvent &, InputSystem & )>;

struct Delivery {
  EntityID   entity;
  InputEvent event;
};

// Logs every event it receives, then runs an optional handler. Sets *deleted when destroyed.
class RecordingComponent final : public InputComponent {
private:
  std::vector<Delivery> & log_;
  Handler                 handler_;
  bool *                  deleted_;

public:
  explicit RecordingComponent( std::vector<Delivery> & log, Handler handler, bool * deleted )
    : log_{ log }
    , handler_{ std::move( handler ) }
    , deleted_{ deleted } {}

  ~RecordingComponent() override {
    if ( deleted_ != nullptr ) *deleted_ = true;
  }

  InputHandlerResult OnInputEvent( EntityID self, const InputEvent & event, InputSystem & input ) override {
    log_.push_back( Delivery{ self, event } );
    return handler_ ? handler_( self, event, input ) : InputHandlerResult::Continue;
  }
};

class MockInputComponent final : public InputComponent {
public:
  MOCK_METHOD( InputHandlerResult, OnInputEvent, ( EntityID self, const InputEvent & event, InputSystem & input ), ( override ) );
};

class InputSystemTest : public ::testing::Test {
protected:
  skye::EntityRegistry  registry;
  MockInputService      service;
  InputSystem           input{ registry, service };
  std::vector<Delivery> log;

  // Creates an entity with a recording component in the layer.
  EntityID Spawn( InputLayerID layer, std::initializer_list<InputID> subscribed, Handler handler = {}, bool * deleted = nullptr ) {
    const EntityID entity = registry.CreateEntity();
    input.AddComponent( layer, entity, MakeRecorder( std::move( handler ), deleted ), subscribed );
    return entity;
  }

  // Returns a recording component that logs to log.
  std::unique_ptr<RecordingComponent> MakeRecorder( Handler handler = {}, bool * deleted = nullptr ) {
    return std::make_unique<RecordingComponent>( log, std::move( handler ), deleted );
  }

  // Returns the entities that received events, in delivery order.
  std::vector<EntityID> Recipients() const {
    auto entities = std::vector<EntityID>{};
    for ( const Delivery & delivery : log )
      entities.push_back( delivery.entity );
    return entities;
  }

  // Returns the events the entity received, as ( input, trigger, value ).
  std::vector<std::tuple<InputID, Trigger, float>> EventsOf( EntityID entity ) const {
    auto events = std::vector<std::tuple<InputID, Trigger, float>>{};
    for ( const Delivery & delivery : log )
      if ( delivery.entity == entity )
        events.emplace_back( delivery.event.input, delivery.event.trigger, delivery.event.value );
    return events;
  }

  // Presses and releases the key, then updates.
  void Tap( Key key ) {
    service.Press( key );
    service.Release( key );
    input.Update();
  }
};

using Events = std::vector<std::tuple<InputID, Trigger, float>>;

constexpr auto CONSUME  = []( EntityID, const InputEvent &, InputSystem & ) { return InputHandlerResult::Consume; };
constexpr auto CONTINUE = InputHandlerResult::Continue;

}

static_assert( !std::is_copy_constructible_v<InputSystem> );
static_assert( !std::is_move_constructible_v<InputSystem> );

// Frame hand-off

TEST_F( InputSystemTest, UpdateTakesOneFramePerCall ) {
  input.Update();
  input.Update();
  EXPECT_EQ( service.FramesTaken(), 2 );
}

TEST_F( InputSystemTest, OnlyOneSystemPerRegistry ) {
  EXPECT_THROW( ( InputSystem{ registry, service } ), Failure );
}

// Actions

TEST_F( InputSystemTest, ActionsFireOnPressAndRelease ) {
  const InputID      jump   = input.NewAction();
  const InputID      land   = input.NewAction();
  const InputLayerID layer  = input.CreateLayer();
  const EntityID     entity = Spawn( layer, { jump, land } );
  input.MapAction( Key::Space, Trigger::Pressed, jump );
  input.MapAction( Key::Space, Trigger::Released, land );

  service.Press( Key::Space, 100 );
  input.Update();
  ASSERT_EQ( log.size(), 1 );
  EXPECT_EQ( log[0].entity, entity );
  EXPECT_EQ( log[0].event.input, jump );
  EXPECT_EQ( log[0].event.trigger, Trigger::Pressed );
  EXPECT_EQ( log[0].event.value, 1.0f );
  EXPECT_EQ( log[0].event.timestamp, 100 );

  service.Release( Key::Space, 200 );
  input.Update();
  ASSERT_EQ( log.size(), 2 );
  EXPECT_EQ( log[1].event.input, land );
  EXPECT_EQ( log[1].event.trigger, Trigger::Released );
  EXPECT_EQ( log[1].event.value, 0.0f );
  EXPECT_EQ( log[1].event.timestamp, 200 );
}

TEST_F( InputSystemTest, ActionsFireOnMouseButtons ) {
  const InputID  fire   = input.NewAction();
  const EntityID entity = Spawn( input.CreateLayer(), { fire } );
  input.MapAction( MouseButton::Left, Trigger::Pressed, fire );
  input.MapAction( MouseButton::Left, Trigger::Released, fire );

  service.PressButton( MouseButton::Left );
  service.PressButton( MouseButton::Right );
  service.ReleaseButton( MouseButton::Left );
  input.Update();
  EXPECT_EQ( EventsOf( entity ), ( Events{ { fire, Trigger::Pressed, 1.0f }, { fire, Trigger::Released, 0.0f } } ) );
}

TEST_F( InputSystemTest, KeyRepeatsAreNotPresses ) {
  const InputID  jump   = input.NewAction();
  const EntityID entity = Spawn( input.CreateLayer(), { jump } );
  input.MapAction( Key::Space, Trigger::Pressed, jump );
  input.MapAction( Key::Space, Trigger::Released, jump );

  service.Press( Key::Space );
  service.Press( Key::Space );
  input.Update();
  service.Press( Key::Space );
  input.Update();
  service.Release( Key::Space );
  service.Release( Key::Space ); // Not held any more: ignored too.
  input.Update();
  EXPECT_EQ( EventsOf( entity ), ( Events{ { jump, Trigger::Pressed, 1.0f }, { jump, Trigger::Released, 0.0f } } ) );
}

TEST_F( InputSystemTest, OneKeyCanFireSeveralActionsAndOneActionHaveSeveralKeys ) {
  const InputID  first  = input.NewAction();
  const InputID  second = input.NewAction();
  const EntityID entity = Spawn( input.CreateLayer(), { first, second } );
  input.MapAction( Key::E, Trigger::Pressed, first );
  input.MapAction( Key::E, Trigger::Pressed, second );
  input.MapAction( Key::Enter, Trigger::Pressed, first );
  input.MapAction( Key::Enter, Trigger::Pressed, first ); // Mapping twice does nothing.

  service.Press( Key::E );
  service.Press( Key::Enter );
  input.Update();
  EXPECT_EQ( EventsOf( entity ), ( Events{ { first, Trigger::Pressed, 1.0f }, { second, Trigger::Pressed, 1.0f }, { first, Trigger::Pressed, 1.0f } } ) );
}

TEST_F( InputSystemTest, UnmappedKeysSendNothing ) {
  const InputID jump = input.NewAction();
  std::ignore        = Spawn( input.CreateLayer(), { jump } );
  input.MapAction( Key::Space, Trigger::Pressed, jump );
  Tap( Key::A );
  EXPECT_TRUE( log.empty() );
}

TEST_F( InputSystemTest, IsDownPollsTheService ) {
  input.TrackForPolling( Key::W );
  input.TrackForPolling( MouseButton::X2 );
  EXPECT_TRUE( input.IsTracked( Key::W ) );
  EXPECT_TRUE( service.IsTracked( Key::W ) );
  EXPECT_TRUE( service.IsTracked( MouseButton::X2 ) );
  EXPECT_FALSE( input.IsDown( Key::W ) );

  // The answer comes straight from the service, without waiting for Update().
  service.Press( Key::W );
  service.PressButton( MouseButton::X2 );
  EXPECT_TRUE( input.IsDown( Key::W ) );
  EXPECT_TRUE( input.IsDown( MouseButton::X2 ) );

  service.Release( Key::W );
  EXPECT_FALSE( input.IsDown( Key::W ) );
  EXPECT_TRUE( input.IsDown( MouseButton::X2 ) );
}

TEST_F( InputSystemTest, IsDownNeedsRegistration ) {
  EXPECT_FALSE( input.IsTracked( Key::W ) );
  EXPECT_THROW( std::ignore = input.IsDown( Key::W ), Failure );
  EXPECT_THROW( std::ignore = input.IsDown( MouseButton::Left ), Failure );
  EXPECT_THROW( std::ignore = input.IsDown( Key::Unknown ), Failure );
  EXPECT_THROW( input.TrackForPolling( Key::Unknown ), Failure );
  EXPECT_THROW( input.TrackForPolling( static_cast<MouseButton>( 9 ) ), Failure );

  // Actions come from events, so mapping them registers nothing.
  const InputID jump = input.NewAction();
  input.MapAction( Key::Space, Trigger::Pressed, jump );
  EXPECT_FALSE( input.IsTracked( Key::Space ) );
  EXPECT_FALSE( service.IsTracked( Key::Space ) );

  // States are polled, so mapping them registers their keys and buttons.
  const InputID move = input.NewState();
  input.MapState( Key::D, move, 1.0f );
  input.MapState( MouseButton::Left, move, 1.0f );
  EXPECT_TRUE( input.IsTracked( Key::D ) );
  EXPECT_TRUE( input.IsTracked( MouseButton::Left ) );
  EXPECT_TRUE( service.IsTracked( Key::D ) );
  EXPECT_TRUE( service.IsTracked( MouseButton::Left ) );
  EXPECT_FALSE( input.IsDown( Key::D ) );
}

TEST_F( InputSystemTest, IsDownDuringDispatchReflectsTheServiceNotTheRawEvent ) {
  const InputID jump = input.NewAction();
  input.MapAction( Key::Space, Trigger::Pressed, jump );
  input.MapAction( Key::Space, Trigger::Released, jump );
  input.TrackForPolling( Key::Space );
  auto seen   = std::vector<bool>{};
  std::ignore = Spawn( input.CreateLayer(), { jump }, [&]( EntityID, const InputEvent &, InputSystem & system ) {
    seen.push_back( system.IsDown( Key::Space ) );
    return CONTINUE;
  } );

  // Tapped within one frame: by the time the events are delivered the key is already up.
  service.Press( Key::Space );
  service.Release( Key::Space );
  input.Update();
  EXPECT_EQ( seen, ( std::vector<bool>{ false, false } ) );
}

// States

TEST_F( InputSystemTest, StatesSumHeldValues ) {
  const InputID  move   = input.NewState();
  const EntityID entity = Spawn( input.CreateLayer(), { move } );
  input.MapState( Key::D, move, 1.0f );
  input.MapState( Key::A, move, -1.0f );
  EXPECT_EQ( input.State( move ), 0.0f );

  service.Press( Key::D );
  input.Update();
  EXPECT_EQ( input.State( move ), 1.0f );
  service.Press( Key::A );
  input.Update();
  EXPECT_EQ( input.State( move ), 0.0f );
  service.Release( Key::D );
  input.Update();
  EXPECT_EQ( input.State( move ), -1.0f );
  service.Release( Key::A );
  input.Update();
  EXPECT_EQ( input.State( move ), 0.0f );
  EXPECT_EQ( EventsOf( entity ), ( Events{ { move, Trigger::Changed, 1.0f }, { move, Trigger::Changed, 0.0f }, { move, Trigger::Changed, -1.0f }, { move, Trigger::Changed, 0.0f } } ) );
}

TEST_F( InputSystemTest, StatesClampAndSendChangedOnlyWhenTheValueChanges ) {
  const InputID  move   = input.NewState();
  const EntityID entity = Spawn( input.CreateLayer(), { move } );
  input.MapState( Key::D, move, 1.0f );
  input.MapState( Key::Right, move, 1.0f );

  service.Press( Key::D );
  service.Press( Key::Right ); // 2 clamps to 1.
  input.Update();
  EXPECT_EQ( input.State( move ), 1.0f );

  service.Release( Key::D ); // Still 1 from Right: no Changed.
  input.Update();
  input.Update(); // Nothing new: no Changed.
  service.Release( Key::Right );
  input.Update();
  EXPECT_EQ( EventsOf( entity ), ( Events{ { move, Trigger::Changed, 1.0f }, { move, Trigger::Changed, 0.0f } } ) );
}

TEST_F( InputSystemTest, StatesStartAtTheirDefault ) {
  const InputID  zoom   = input.NewState( 0.5f, 0.0f, 2.0f );
  const InputID  low    = input.NewState( -5.0f, 0.0f, 1.0f );
  const EntityID entity = Spawn( input.CreateLayer(), { zoom } );
  input.MapState( MouseButton::Right, zoom, 1.0f );
  EXPECT_EQ( input.State( zoom ), 0.5f );
  EXPECT_EQ( input.State( low ), 0.0f ); // The default is clamped too.

  input.Update(); // Nothing held: the default stands, without a Changed.
  service.PressButton( MouseButton::Right );
  input.Update();
  service.ReleaseButton( MouseButton::Right );
  input.Update();
  EXPECT_EQ( EventsOf( entity ), ( Events{ { zoom, Trigger::Changed, 1.5f }, { zoom, Trigger::Changed, 0.5f } } ) );
}

TEST_F( InputSystemTest, RemappingAKeyReplacesItsValue ) {
  const InputID move = input.NewState( 0.0f, -10.0f, 10.0f );
  input.MapState( Key::D, move, 1.0f );
  input.MapState( Key::D, move, 3.0f );
  service.Press( Key::D );
  input.Update();
  EXPECT_EQ( input.State( move ), 3.0f );
}

TEST_F( InputSystemTest, MappingAHeldKeyChangesTheStateAtTheNextUpdate ) {
  const InputID  move   = input.NewState();
  const EntityID entity = Spawn( input.CreateLayer(), { move } );
  service.Press( Key::D );
  input.Update();

  input.MapState( Key::D, move, 1.0f );
  EXPECT_EQ( input.State( move ), 0.0f );
  input.Update();
  EXPECT_EQ( input.State( move ), 1.0f );

  service.Release( Key::D );
  input.Update();
  EXPECT_EQ( EventsOf( entity ), ( Events{ { move, Trigger::Changed, 1.0f }, { move, Trigger::Changed, 0.0f } } ) );
}

TEST_F( InputSystemTest, StatesChangeAtMostOncePerUpdate ) {
  const InputID  move   = input.NewState();
  const EntityID entity = Spawn( input.CreateLayer(), { move } );
  input.MapState( Key::D, move, 1.0f );

  // A tap between two updates is invisible to polling.
  service.Press( Key::D );
  service.Release( Key::D );
  input.Update();
  EXPECT_TRUE( log.empty() );

  // However often the key moves, the state reports where it ends up, once.
  service.Press( Key::D );
  service.Release( Key::D );
  service.Press( Key::D );
  input.Update();
  EXPECT_EQ( EventsOf( entity ), ( Events{ { move, Trigger::Changed, 1.0f } } ) );
}

TEST_F( InputSystemTest, RemappingAStateDuringItsChangedSendsNoSecondChanged ) {
  const InputID move  = input.NewState( 0.0f, -10.0f, 10.0f );
  auto          calls = 0;
  input.MapState( Key::D, move, 1.0f );
  const EntityID entity = Spawn( input.CreateLayer(), { move }, [&]( EntityID, const InputEvent &, InputSystem & system ) {
    if ( calls++ == 0 ) system.MapState( Key::D, move, 5.0f );
    return CONTINUE;
  } );

  // The new value applies once the Changed has been delivered, but the state is not polled again until the next
  // Update().
  service.Press( Key::D );
  input.Update();
  EXPECT_EQ( input.State( move ), 1.0f );
  input.Update();
  EXPECT_EQ( input.State( move ), 5.0f );
  EXPECT_EQ( EventsOf( entity ), ( Events{ { move, Trigger::Changed, 1.0f }, { move, Trigger::Changed, 5.0f } } ) );
}

TEST_F( InputSystemTest, StateChangesComeBeforeTheFramesActionsInCreationOrder ) {
  const InputID  first  = input.NewState();
  const InputID  second = input.NewState();
  const InputID  step   = input.NewAction();
  const InputID  jump   = input.NewAction();
  const EntityID entity = Spawn( input.CreateLayer(), { first, second, step, jump } );
  input.MapState( Key::W, second, 1.0f );
  input.MapState( Key::Up, first, 1.0f );
  input.MapAction( Key::W, Trigger::Pressed, step );
  input.MapAction( Key::Space, Trigger::Pressed, jump );

  service.SetTime( 77 );
  service.Press( Key::W, 10 );
  service.Press( Key::Space, 20 );
  service.Press( Key::Up, 30 );
  input.Update();
  EXPECT_EQ( EventsOf( entity ), ( Events{ { first, Trigger::Changed, 1.0f }, { second, Trigger::Changed, 1.0f }, { step, Trigger::Pressed, 1.0f }, { jump, Trigger::Pressed, 1.0f } } ) );

  // State changes carry the frame's time; actions keep their raw event's.
  ASSERT_EQ( log.size(), 4 );
  EXPECT_EQ( log[0].event.timestamp, 77 );
  EXPECT_EQ( log[1].event.timestamp, 77 );
  EXPECT_EQ( log[2].event.timestamp, 10 );
  EXPECT_EQ( log[3].event.timestamp, 20 );
}

TEST_F( InputSystemTest, StateHandlersSeeEarlierStatesFromThisFrameAndLaterOnesFromTheLast ) {
  const InputID first  = input.NewState();
  const InputID second = input.NewState();
  input.MapState( Key::A, first, 1.0f );
  input.MapState( Key::B, second, 1.0f );
  auto seen   = std::vector<std::tuple<InputID, float, float>>{};
  std::ignore = Spawn( input.CreateLayer(), { first, second }, [&]( EntityID, const InputEvent & event, InputSystem & system ) {
    seen.emplace_back( event.input, system.State( first ), system.State( second ) );
    return CONTINUE;
  } );

  service.Press( Key::A );
  service.Press( Key::B );
  input.Update();
  EXPECT_EQ( seen, ( std::vector<std::tuple<InputID, float, float>>{ { first, 1.0f, 0.0f }, { second, 1.0f, 1.0f } } ) );
}

TEST_F( InputSystemTest, MappingDuringAStateChangeReachesStatesNotYetPolled ) {
  const InputID  first  = input.NewState();
  const InputID  second = input.NewState();
  auto           mapped = false;
  const EntityID entity = Spawn( input.CreateLayer(), { first, second }, [&]( EntityID, const InputEvent & event, InputSystem & system ) {
    if ( event.input != first || mapped ) return CONTINUE;

    mapped = true;
    system.MapState( Key::B, second, 1.0f );
    return CONTINUE;
  } );
  input.MapState( Key::A, first, 1.0f );

  // Applied once first's Changed has been delivered, before second is polled.
  service.Press( Key::A );
  service.Press( Key::B );
  input.Update();
  EXPECT_EQ( EventsOf( entity ), ( Events{ { first, Trigger::Changed, 1.0f }, { second, Trigger::Changed, 1.0f } } ) );
}

TEST_F( InputSystemTest, StatesCreatedDuringPollingWaitForTheNextUpdate ) {
  const InputID move    = input.NewState();
  auto          created = std::vector<InputID>{};
  input.MapState( Key::D, move, 1.0f );
  const EntityID entity = Spawn( input.CreateLayer(), { move }, [&]( EntityID self, const InputEvent & event, InputSystem & system ) {
    if ( event.input != move ) return CONTINUE;

    // Several, so the list of states grows past its capacity while the polling loop walks it.
    for ( auto i = 0; i < 8; ++i ) {
      const InputID state = system.NewState( 0.0f, -1.0f, 1.0f );
      system.MapState( Key::D, state, 1.0f );
      system.Subscribe( self, state );
      created.push_back( state );
    }
    return CONTINUE;
  } );

  service.Press( Key::D );
  input.Update();
  EXPECT_EQ( EventsOf( entity ), ( Events{ { move, Trigger::Changed, 1.0f } } ) );
  ASSERT_EQ( created.size(), 8 );
  EXPECT_EQ( input.State( created[0] ), 0.0f );

  log.clear();
  input.Update();
  auto expected = Events{};
  for ( const InputID state : created )
    expected.emplace_back( state, Trigger::Changed, 1.0f );
  EXPECT_EQ( EventsOf( entity ), expected );
}

TEST_F( InputSystemTest, ActionHandlersSeeThisFramesStates ) {
  const InputID move = input.NewState();
  const InputID step = input.NewAction();
  input.MapState( Key::W, move, 1.0f );
  input.MapAction( Key::W, Trigger::Pressed, step );
  auto seen   = std::vector<float>{};
  std::ignore = Spawn( input.CreateLayer(), { step }, [&]( EntityID, const InputEvent &, InputSystem & system ) {
    seen.push_back( system.State( move ) );
    return CONTINUE;
  } );

  service.Press( Key::W );
  input.Update();
  EXPECT_EQ( seen, ( std::vector<float>{ 1.0f } ) );
}

TEST_F( InputSystemTest, MisuseFails ) {
  const InputID action = input.NewAction();
  const InputID state  = input.NewState();

  EXPECT_THROW( input.MapAction( Key::A, Trigger::Pressed, state ), Failure );
  EXPECT_THROW( input.MapAction( Key::A, Trigger::Changed, action ), Failure );
  EXPECT_THROW( input.MapAction( Key::A, Trigger::Pressed, 999 ), Failure );
  EXPECT_THROW( input.MapAction( Key::A, Trigger::Pressed, 0 ), Failure );
  EXPECT_THROW( input.MapAction( Key::Unknown, Trigger::Pressed, action ), Failure );
  EXPECT_THROW( input.MapAction( Key::Count, Trigger::Pressed, action ), Failure );
  EXPECT_THROW( input.MapAction( static_cast<MouseButton>( 9 ), Trigger::Pressed, action ), Failure );
  EXPECT_THROW( input.MapState( Key::A, action, 1.0f ), Failure );
  EXPECT_THROW( input.MapState( MouseButton::Left, 999, 1.0f ), Failure );
  EXPECT_THROW( std::ignore = input.State( action ), Failure );
  EXPECT_THROW( std::ignore = input.State( 999 ), Failure );
  EXPECT_THROW( std::ignore = input.NewState( 0.0f, 1.0f, -1.0f ), Failure );
}

// Components and subscriptions

TEST_F( InputSystemTest, EventsOnlyReachSubscribedComponents ) {
  const InputID      jump  = input.NewAction();
  const InputID      duck  = input.NewAction();
  const InputLayerID layer = input.CreateLayer();
  input.MapAction( Key::Space, Trigger::Pressed, jump );
  input.MapAction( Key::C, Trigger::Pressed, duck );

  auto       jumper   = std::make_unique<MockInputComponent>();
  auto       ducker   = std::make_unique<MockInputComponent>();
  const auto jumperID = registry.CreateEntity();
  const auto duckerID = registry.CreateEntity();
  EXPECT_CALL( *jumper, OnInputEvent( jumperID, ::testing::Field( &InputEvent::input, jump ), ::testing::Ref( input ) ) ).WillOnce( ::testing::Return( CONTINUE ) );
  EXPECT_CALL( *ducker, OnInputEvent ).Times( 0 );
  input.AddComponent( layer, jumperID, std::move( jumper ), { jump } );
  input.AddComponent( layer, duckerID, std::move( ducker ), { duck } );

  Tap( Key::Space );
}

TEST_F( InputSystemTest, SubscribeAndUnsubscribe ) {
  const InputID  jump   = input.NewAction();
  const InputID  duck   = input.NewAction();
  const EntityID entity = Spawn( input.CreateLayer(), {} );
  input.MapAction( Key::Space, Trigger::Pressed, jump );
  input.MapAction( Key::C, Trigger::Pressed, duck );
  EXPECT_FALSE( input.IsSubscribed( entity, jump ) );

  input.Subscribe( entity, jump );
  input.Subscribe( entity, jump ); // Already subscribed: nothing happens.
  EXPECT_TRUE( input.IsSubscribed( entity, jump ) );
  EXPECT_FALSE( input.IsSubscribed( entity, duck ) );
  Tap( Key::Space );
  Tap( Key::C );
  EXPECT_EQ( EventsOf( entity ), ( Events{ { jump, Trigger::Pressed, 1.0f } } ) );

  input.Unsubscribe( entity, jump );
  input.Unsubscribe( entity, jump ); // Not subscribed: nothing happens.
  EXPECT_FALSE( input.IsSubscribed( entity, jump ) );
  Tap( Key::Space );
  EXPECT_EQ( log.size(), 1 );
}

TEST_F( InputSystemTest, DuplicateSubscriptionsCountOnce ) {
  const InputID  jump   = input.NewAction();
  const EntityID entity = Spawn( input.CreateLayer(), { jump, jump } );
  input.MapAction( Key::Space, Trigger::Pressed, jump );
  Tap( Key::Space );
  EXPECT_EQ( EventsOf( entity ).size(), 1 );
}

TEST_F( InputSystemTest, ComponentMisuseFails ) {
  const InputID      jump   = input.NewAction();
  const InputLayerID layer  = input.CreateLayer();
  const EntityID     entity = registry.CreateEntity();
  const EntityID     bare   = registry.CreateEntity();
  const EntityID     dead   = registry.CreateEntity();
  registry.DestroyEntity( dead );

  EXPECT_THROW( input.AddComponent( layer, entity, nullptr, { jump } ), Failure );
  EXPECT_THROW( input.AddComponent( 999, entity, MakeRecorder(), { jump } ), Failure );
  EXPECT_THROW( input.AddComponent( layer, entity, MakeRecorder(), { 999 } ), Failure );
  EXPECT_THROW( input.AddComponent( layer, dead, MakeRecorder(), { jump } ), Failure );
  EXPECT_FALSE( input.HasComponent( entity ) );

  input.AddComponent( layer, entity, MakeRecorder(), { jump } );
  EXPECT_TRUE( input.HasComponent( entity ) );
  EXPECT_NE( input.FindComponent( entity ), nullptr );
  EXPECT_THROW( input.AddComponent( layer, entity, MakeRecorder(), { jump } ), Failure );

  EXPECT_THROW( input.RemoveComponent( bare ), Failure );
  EXPECT_THROW( input.Subscribe( bare, jump ), Failure );
  EXPECT_THROW( input.Unsubscribe( bare, jump ), Failure );
  EXPECT_THROW( input.Subscribe( entity, 999 ), Failure );
  EXPECT_THROW( std::ignore = input.IsSubscribed( entity, 999 ), Failure );
  EXPECT_FALSE( input.IsSubscribed( bare, jump ) );
  EXPECT_EQ( input.FindComponent( bare ), nullptr );
}

TEST_F( InputSystemTest, RemoveComponentDeletesItAtOnce ) {
  const InputID jump    = input.NewAction();
  auto          deleted = false;
  input.MapAction( Key::Space, Trigger::Pressed, jump );
  const EntityID entity = Spawn( input.CreateLayer(), { jump }, {}, &deleted );

  input.RemoveComponent( entity );
  EXPECT_TRUE( deleted );
  EXPECT_FALSE( input.HasComponent( entity ) );
  EXPECT_TRUE( registry.IsAlive( entity ) );
  Tap( Key::Space );
  EXPECT_TRUE( log.empty() );

  // The entity can be given a new component afterwards.
  input.AddComponent( input.CreateLayer(), entity, MakeRecorder(), { jump } );
  Tap( Key::Space );
  EXPECT_EQ( EventsOf( entity ).size(), 1 );
}

TEST_F( InputSystemTest, DestroyingAnEntityDeletesItsComponent ) {
  const InputID      jump    = input.NewAction();
  const InputLayerID layer   = input.CreateLayer();
  auto               deleted = false;
  input.MapAction( Key::Space, Trigger::Pressed, jump );
  const EntityID entity = Spawn( layer, { jump }, {}, &deleted );

  registry.DestroyEntity( entity );
  EXPECT_TRUE( deleted );
  EXPECT_FALSE( input.HasComponent( entity ) );

  // The reused index belongs to a new entity, which must not inherit the old subscriptions.
  const EntityID newcomer = registry.CreateEntity();
  EXPECT_EQ( skye::EntityRegistry::IndexOf( newcomer ), skye::EntityRegistry::IndexOf( entity ) );
  input.AddComponent( layer, newcomer, MakeRecorder(), {} );
  Tap( Key::Space );
  EXPECT_TRUE( log.empty() );
}

TEST_F( InputSystemTest, DestroyingTheSystemDeletesRemainingComponents ) {
  // The fixture's system already uses the fixture's registry.
  auto deleted       = false;
  auto otherRegistry = skye::EntityRegistry{};
  {
    auto           system = InputSystem{ otherRegistry, service };
    const EntityID entity = otherRegistry.CreateEntity();
    system.AddComponent( system.CreateLayer(), entity, MakeRecorder( {}, &deleted ), {} );
  }
  EXPECT_TRUE( deleted );
}

// Layers

TEST_F( InputSystemTest, LayersDefaultToCreationOrder ) {
  const InputID      jump   = input.NewAction();
  const InputLayerID top    = input.CreateLayer();
  const InputLayerID bottom = input.CreateLayer();
  input.MapAction( Key::Space, Trigger::Pressed, jump );
  const EntityID low  = Spawn( bottom, { jump } );
  const EntityID high = Spawn( top, { jump } );

  EXPECT_EQ( std::vector<InputLayerID>( input.LayerOrder().begin(), input.LayerOrder().end() ), ( std::vector<InputLayerID>{ top, bottom } ) );
  Tap( Key::Space );
  EXPECT_EQ( Recipients(), ( std::vector<EntityID>{ high, low } ) );
}

TEST_F( InputSystemTest, SetLayerOrderChangesPriority ) {
  const InputID      jump   = input.NewAction();
  const InputLayerID first  = input.CreateLayer();
  const InputLayerID second = input.CreateLayer();
  const InputLayerID third  = input.CreateLayer();
  input.MapAction( Key::Space, Trigger::Pressed, jump );
  const EntityID a = Spawn( first, { jump } );
  const EntityID b = Spawn( second, { jump } );
  const EntityID c = Spawn( third, { jump } );

  input.SetLayerOrder( { third, first, second } );
  Tap( Key::Space );
  EXPECT_EQ( Recipients(), ( std::vector<EntityID>{ c, a, b } ) );

  // Layers created afterwards go last.
  const InputLayerID fourth = input.CreateLayer();
  const EntityID     d      = Spawn( fourth, { jump } );
  log.clear();
  Tap( Key::Space );
  EXPECT_EQ( Recipients(), ( std::vector<EntityID>{ c, a, b, d } ) );
}

TEST_F( InputSystemTest, SetLayerOrderMustListEveryLayerOnce ) {
  const InputLayerID first  = input.CreateLayer();
  const InputLayerID second = input.CreateLayer();

  EXPECT_THROW( input.SetLayerOrder( { first } ), Failure );
  EXPECT_THROW( input.SetLayerOrder( { first, first } ), Failure );
  EXPECT_THROW( input.SetLayerOrder( { first, second, first } ), Failure );
  EXPECT_THROW( input.SetLayerOrder( { first, 999 } ), Failure );
  EXPECT_THROW( input.SetLayerOrder( { first, 0 } ), Failure );
  EXPECT_EQ( std::vector<InputLayerID>( input.LayerOrder().begin(), input.LayerOrder().end() ), ( std::vector<InputLayerID>{ first, second } ) );

  const auto order = std::vector<InputLayerID>{ second, first };
  input.SetLayerOrder( order );
  EXPECT_EQ( std::vector<InputLayerID>( input.LayerOrder().begin(), input.LayerOrder().end() ), order );
}

// Consumption

TEST_F( InputSystemTest, ConsumingStopsLowerLayersButNotTheSameLayer ) {
  const InputID      jump   = input.NewAction();
  const InputLayerID top    = input.CreateLayer();
  const InputLayerID bottom = input.CreateLayer();
  input.MapAction( Key::Space, Trigger::Pressed, jump );
  const EntityID consumer = Spawn( top, { jump }, CONSUME );
  const EntityID sibling  = Spawn( top, { jump } );
  const EntityID below    = Spawn( bottom, { jump } );

  Tap( Key::Space );
  EXPECT_EQ( EventsOf( consumer ).size(), 1 );
  EXPECT_EQ( EventsOf( sibling ).size(), 1 );
  EXPECT_TRUE( EventsOf( below ).empty() );
}

TEST_F( InputSystemTest, ConsumingOnlyAffectsTheConsumedEvent ) {
  const InputID      jump   = input.NewAction();
  const InputID      duck   = input.NewAction();
  const InputLayerID top    = input.CreateLayer();
  const InputLayerID bottom = input.CreateLayer();
  input.MapAction( Key::Space, Trigger::Pressed, jump );
  input.MapAction( Key::C, Trigger::Pressed, duck );
  std::ignore          = Spawn( top, { jump }, CONSUME );
  const EntityID below = Spawn( bottom, { jump, duck } );

  Tap( Key::Space );
  Tap( Key::C );
  EXPECT_EQ( EventsOf( below ), ( Events{ { duck, Trigger::Pressed, 1.0f } } ) );
}

TEST_F( InputSystemTest, LayersWithoutSubscribersDoNotConsume ) {
  const InputID      jump   = input.NewAction();
  const InputLayerID top    = input.CreateLayer();
  const InputLayerID bottom = input.CreateLayer();
  input.MapAction( Key::Space, Trigger::Pressed, jump );
  std::ignore          = Spawn( top, {}, CONSUME );
  const EntityID below = Spawn( bottom, { jump } );

  Tap( Key::Space );
  EXPECT_EQ( EventsOf( below ).size(), 1 );
}

// Changes during dispatch

TEST_F( InputSystemTest, SubscribeDuringDispatchAppliesAfterTheEvent ) {
  const InputID      jump   = input.NewAction();
  const InputLayerID top    = input.CreateLayer();
  const InputLayerID bottom = input.CreateLayer();
  input.MapAction( Key::Space, Trigger::Pressed, jump );
  const EntityID late = Spawn( bottom, {} );
  std::ignore         = Spawn( top, { jump }, [&]( EntityID, const InputEvent &, InputSystem & system ) {
    if ( system.IsSubscribed( late, jump ) ) return CONTINUE;

    system.Subscribe( late, jump );
    EXPECT_FALSE( system.IsSubscribed( late, jump ) );
    return CONTINUE;
  } );

  Tap( Key::Space );
  EXPECT_TRUE( EventsOf( late ).empty() );
  EXPECT_TRUE( input.IsSubscribed( late, jump ) );

  Tap( Key::Space );
  EXPECT_EQ( EventsOf( late ).size(), 1 );
}

TEST_F( InputSystemTest, UnsubscribeDuringDispatchAppliesAfterTheEvent ) {
  const InputID      jump   = input.NewAction();
  const InputLayerID top    = input.CreateLayer();
  const InputLayerID bottom = input.CreateLayer();
  input.MapAction( Key::Space, Trigger::Pressed, jump );
  const EntityID leaving = Spawn( bottom, { jump } );
  std::ignore            = Spawn( top, { jump }, [&]( EntityID, const InputEvent &, InputSystem & system ) {
    system.Unsubscribe( leaving, jump );
    return CONTINUE;
  } );

  Tap( Key::Space );
  EXPECT_EQ( EventsOf( leaving ).size(), 1 );
  Tap( Key::Space );
  EXPECT_EQ( EventsOf( leaving ).size(), 1 );
}

TEST_F( InputSystemTest, AddAndRemoveComponentDuringDispatchApplyAfterTheEvent ) {
  const InputID      jump    = input.NewAction();
  const InputLayerID top     = input.CreateLayer();
  const InputLayerID bottom  = input.CreateLayer();
  const EntityID     added   = registry.CreateEntity();
  auto               deleted = false;
  input.MapAction( Key::Space, Trigger::Pressed, jump );
  const EntityID removed = Spawn( bottom, { jump }, {}, &deleted );

  auto calls  = 0;
  std::ignore = Spawn( top, { jump }, [&]( EntityID, const InputEvent &, InputSystem & system ) {
    if ( calls++ > 0 ) return CONTINUE;

    system.AddComponent( bottom, added, MakeRecorder(), { jump } );
    system.RemoveComponent( removed );
    EXPECT_FALSE( system.HasComponent( added ) );
    EXPECT_TRUE( system.HasComponent( removed ) );
    return CONTINUE;
  } );

  // A removed component still receives the event during which it was removed.
  Tap( Key::Space );
  EXPECT_EQ( EventsOf( removed ).size(), 1 );
  EXPECT_TRUE( EventsOf( added ).empty() );
  EXPECT_TRUE( deleted );
  EXPECT_TRUE( input.HasComponent( added ) );
  EXPECT_FALSE( input.HasComponent( removed ) );

  Tap( Key::Space );
  EXPECT_EQ( EventsOf( removed ).size(), 1 );
  EXPECT_EQ( EventsOf( added ).size(), 1 );
}

TEST_F( InputSystemTest, ComponentsCanRemoveAndReplaceThemselves ) {
  const InputID      jump  = input.NewAction();
  const InputLayerID layer = input.CreateLayer();
  auto               first = false;
  input.MapAction( Key::Space, Trigger::Pressed, jump );
  const auto replace = [&]( EntityID self, const InputEvent &, InputSystem & system ) {
    system.RemoveComponent( self );
    system.AddComponent( layer, self, MakeRecorder(), { jump } );
    return CONTINUE;
  };
  const EntityID entity = Spawn( layer, { jump }, replace, &first );

  Tap( Key::Space );
  EXPECT_TRUE( first );
  Tap( Key::Space );
  EXPECT_EQ( EventsOf( entity ).size(), 2 );
}

TEST_F( InputSystemTest, MappingDuringDispatchAppliesAfterTheEvent ) {
  const InputID jump = input.NewAction();
  const InputID move = input.NewState();
  input.MapAction( Key::Space, Trigger::Pressed, jump );
  auto           mapped = false;
  const EntityID entity = Spawn( input.CreateLayer(), { jump, move }, [&]( EntityID, const InputEvent & event, InputSystem & system ) {
    if ( event.input != jump || mapped ) return CONTINUE;

    mapped = true;
    system.MapAction( Key::Enter, Trigger::Pressed, jump );
    system.MapState( Key::D, move, 1.0f );
    return CONTINUE;
  } );

  // The action mapping is in place for the next raw event in the same frame. States were polled before any event
  // went out, so the state mapping shows from the next Update().
  service.Press( Key::Space );
  service.Press( Key::Enter );
  service.Press( Key::D );
  input.Update();
  EXPECT_EQ( EventsOf( entity ), ( Events{ { jump, Trigger::Pressed, 1.0f }, { jump, Trigger::Pressed, 1.0f } } ) );

  input.Update();
  EXPECT_EQ( EventsOf( entity ), ( Events{ { jump, Trigger::Pressed, 1.0f }, { jump, Trigger::Pressed, 1.0f }, { move, Trigger::Changed, 1.0f } } ) );
}

TEST_F( InputSystemTest, ARawEventsActionsAreDeliveredOneAtATimeInBindingOrder ) {
  const InputID      first  = input.NewAction();
  const InputID      second = input.NewAction();
  const InputID      third  = input.NewAction();
  const InputLayerID layer  = input.CreateLayer();
  input.MapAction( Key::E, Trigger::Pressed, second );
  input.MapAction( Key::E, Trigger::Pressed, first );
  input.MapAction( Key::E, Trigger::Released, first );
  input.MapAction( Key::E, Trigger::Pressed, third );
  const EntityID late    = Spawn( layer, {} );
  const EntityID watcher = Spawn( layer, { first, second, third }, [&]( EntityID, const InputEvent & event, InputSystem & system ) {
    if ( event.input == second ) system.Subscribe( late, third );
    return CONTINUE;
  } );

  // The subscription made during second's delivery is applied before third goes out.
  service.Press( Key::E );
  input.Update();
  EXPECT_EQ( EventsOf( watcher ), ( Events{ { second, Trigger::Pressed, 1.0f }, { first, Trigger::Pressed, 1.0f }, { third, Trigger::Pressed, 1.0f } } ) );
  EXPECT_EQ( EventsOf( late ), ( Events{ { third, Trigger::Pressed, 1.0f } } ) );
}

TEST_F( InputSystemTest, MappingAnActionDuringARawEventsDeliveryFiresFromTheNextRawEvent ) {
  const InputID first  = input.NewAction();
  const InputID second = input.NewAction();
  input.MapAction( Key::Space, Trigger::Pressed, first );
  input.MapAction( Key::Space, Trigger::Pressed, second );
  auto           added  = std::vector<InputID>{};
  const EntityID entity = Spawn( input.CreateLayer(), { first, second }, [&]( EntityID self, const InputEvent & event, InputSystem & system ) {
    if ( event.input != first || !added.empty() ) return CONTINUE;

    // Several, so Space's bindings grow past their capacity while they are being walked.
    for ( auto i = 0; i < 8; ++i ) {
      const InputID action = system.NewAction();
      system.MapAction( Key::Space, Trigger::Pressed, action );
      system.Subscribe( self, action );
      added.push_back( action );
    }
    return CONTINUE;
  } );

  // The new bindings are in place before second goes out, but only fire from the next raw event.
  service.Press( Key::Space );
  service.Release( Key::Space );
  service.Press( Key::Space );
  input.Update();

  auto expected = Events{ { first, Trigger::Pressed, 1.0f }, { second, Trigger::Pressed, 1.0f }, { first, Trigger::Pressed, 1.0f }, { second, Trigger::Pressed, 1.0f } };
  for ( const InputID action : added )
    expected.emplace_back( action, Trigger::Pressed, 1.0f );
  EXPECT_EQ( EventsOf( entity ), expected );
}

TEST_F( InputSystemTest, LayerChangesDuringDispatchApplyAfterTheEvent ) {
  const InputID      jump = input.NewAction();
  const InputLayerID base = input.CreateLayer();
  input.MapAction( Key::Space, Trigger::Pressed, jump );
  const EntityID popup  = registry.CreateEntity();
  auto           opened = false;
  std::ignore           = Spawn( base, { jump }, [&]( EntityID, const InputEvent &, InputSystem & system ) {
    if ( opened ) return CONTINUE;

    opened                   = true;
    const InputLayerID layer = system.CreateLayer();
    system.SetLayerOrder( { layer, base } );
    system.AddComponent( layer, popup, MakeRecorder( CONSUME ), { jump } );
    EXPECT_EQ( system.LayerOrder().size(), 1 );
    return CONTINUE;
  } );

  Tap( Key::Space );
  ASSERT_EQ( input.LayerOrder().size(), 2 );
  EXPECT_EQ( input.LayerOrder()[1], base );

  // The new top layer consumes the event before the base layer sees it.
  log.clear();
  Tap( Key::Space );
  EXPECT_EQ( Recipients(), ( std::vector<EntityID>{ popup } ) );
}

TEST_F( InputSystemTest, DeferredCallsForAnEntityDestroyedFirstAreDropped ) {
  const InputID      jump   = input.NewAction();
  const InputLayerID top    = input.CreateLayer();
  const InputLayerID bottom = input.CreateLayer();
  input.MapAction( Key::Space, Trigger::Pressed, jump );
  const EntityID doomed = Spawn( bottom, {} );
  const EntityID fresh  = registry.CreateEntity();
  std::ignore           = Spawn( top, { jump }, [&]( EntityID, const InputEvent &, InputSystem & system ) {
    if ( !registry.IsAlive( doomed ) ) return CONTINUE;

    system.Subscribe( doomed, jump );
    system.RemoveComponent( doomed );
    system.AddComponent( bottom, fresh, MakeRecorder(), { jump } );
    registry.DestroyEntity( doomed );
    registry.DestroyEntity( fresh );
    return CONTINUE;
  } );

  EXPECT_NO_THROW( Tap( Key::Space ) );
  EXPECT_FALSE( input.HasComponent( fresh ) );
  Tap( Key::Space );
  EXPECT_TRUE( EventsOf( doomed ).empty() );
  EXPECT_TRUE( EventsOf( fresh ).empty() );
}

TEST_F( InputSystemTest, UpdateDuringDispatchFails ) {
  const InputID jump = input.NewAction();
  input.MapAction( Key::Space, Trigger::Pressed, jump );
  auto threw  = false;
  std::ignore = Spawn( input.CreateLayer(), { jump }, [&]( EntityID, const InputEvent &, InputSystem & system ) {
    try {
      system.Update();
    } catch ( const Failure & ) {
      threw = true;
    }
    return CONTINUE;
  } );

  Tap( Key::Space );
  EXPECT_TRUE( threw );
}

TEST_F( InputSystemTest, AHandlerThatThrowsEndsTheDispatch ) {
  const InputID jump = input.NewAction();
  const InputID duck = input.NewAction();
  input.MapAction( Key::Space, Trigger::Pressed, jump );
  input.MapAction( Key::C, Trigger::Pressed, duck );
  const EntityID entity = Spawn( input.CreateLayer(), { jump, duck }, [&]( EntityID, const InputEvent & event, InputSystem & ) {
    if ( event.input == jump ) skye::util::Fail( "Handler failure." );
    return CONTINUE;
  } );

  service.Press( Key::Space );
  EXPECT_THROW( input.Update(), Failure );

  // Not stuck in dispatch: changes apply at once and later events are delivered.
  input.Unsubscribe( entity, jump );
  EXPECT_FALSE( input.IsSubscribed( entity, jump ) );
  Tap( Key::C );
  EXPECT_EQ( EventsOf( entity ).back(), ( std::tuple{ duck, Trigger::Pressed, 1.0f } ) );
}

// Destroying entities during dispatch

TEST_F( InputSystemTest, DestroyingAnotherEntityDuringDispatchStopsItsEvents ) {
  const InputID      jump  = input.NewAction();
  const InputLayerID layer = input.CreateLayer();
  input.MapAction( Key::Space, Trigger::Pressed, jump );

  // Whichever of the two runs first destroys the other, so exactly one receives the event.
  auto ids   = std::vector<EntityID>( 2 );
  auto rival = [&]( size_t other ) {
    return [&, other]( EntityID, const InputEvent &, InputSystem & ) {
      if ( registry.IsAlive( ids[other] ) ) registry.DestroyEntity( ids[other] );
      return CONTINUE;
    };
  };
  auto deletedFirst  = false;
  auto deletedSecond = false;
  ids[0]             = Spawn( layer, { jump }, rival( 1 ), &deletedFirst );
  ids[1]             = Spawn( layer, { jump }, rival( 0 ), &deletedSecond );

  Tap( Key::Space );
  EXPECT_EQ( log.size(), 1 );
  EXPECT_NE( deletedFirst, deletedSecond );
  EXPECT_NE( registry.IsAlive( ids[0] ), registry.IsAlive( ids[1] ) );
}

TEST_F( InputSystemTest, DestroyingALowerLayerEntityDuringDispatchStopsItsEvents ) {
  const InputID      jump    = input.NewAction();
  const InputLayerID top     = input.CreateLayer();
  const InputLayerID bottom  = input.CreateLayer();
  auto               deleted = false;
  input.MapAction( Key::Space, Trigger::Pressed, jump );
  const EntityID victim = Spawn( bottom, { jump }, {}, &deleted );
  std::ignore           = Spawn( top, { jump }, [&]( EntityID, const InputEvent &, InputSystem & ) {
    registry.DestroyEntity( victim );
    EXPECT_FALSE( deleted ); // Deleted only once the dispatch ends.
    return CONTINUE;
  } );

  Tap( Key::Space );
  EXPECT_TRUE( EventsOf( victim ).empty() );
  EXPECT_TRUE( deleted );
}

// Destroys its own entity, then keeps using its own members: ASan flags this if the object is deleted too early.
class SelfDestroyingComponent final : public InputComponent {
private:
  skye::EntityRegistry & registry_;
  bool &                 deleted_;
  int                    calls_{ 0 };

public:
  explicit SelfDestroyingComponent( skye::EntityRegistry & registry, bool & deleted )
    : registry_{ registry }
    , deleted_{ deleted } {}

  ~SelfDestroyingComponent() override {
    deleted_ = true;
  }

  InputHandlerResult OnInputEvent( EntityID self, const InputEvent &, InputSystem & input ) override {
    registry_.DestroyEntity( self );
    ++calls_;
    EXPECT_FALSE( deleted_ );
    EXPECT_FALSE( input.HasComponent( self ) );
    EXPECT_EQ( calls_, 1 );
    return InputHandlerResult::Consume;
  }
};

TEST_F( InputSystemTest, AHandlerCanDestroyItsOwnEntity ) {
  const InputID      jump    = input.NewAction();
  const InputID      move    = input.NewState();
  const InputLayerID top     = input.CreateLayer();
  const InputLayerID bottom  = input.CreateLayer();
  auto               deleted = false;
  input.MapAction( Key::Space, Trigger::Pressed, jump );
  input.MapState( Key::Space, move, 1.0f );

  const EntityID self = registry.CreateEntity();
  input.AddComponent( top, self, std::make_unique<SelfDestroyingComponent>( registry, deleted ), { jump, move } );
  const EntityID below = Spawn( bottom, { jump, move } );

  // Pressing Space produces a state change and then an action: the self-destroying component gets the first and
  // consumes it, but not the second.
  service.Press( Key::Space );
  input.Update();
  service.Release( Key::Space );
  input.Update();
  EXPECT_TRUE( deleted );
  EXPECT_FALSE( registry.IsAlive( self ) );
  EXPECT_EQ( EventsOf( below ), ( Events{ { jump, Trigger::Pressed, 1.0f }, { move, Trigger::Changed, 0.0f } } ) );
}

// Pass-through

TEST_F( InputSystemTest, MouseAndTextPassThroughForTheFrame ) {
  service.MoveMouse( Vec2{ 10, 5 } );
  service.Scroll( Vec2{ 0, -1 } );
  service.TypeText( "h\xC3\xA9" );
  input.Update();
  EXPECT_EQ( input.MouseDelta(), ( Vec2{ 10, 5 } ) );
  EXPECT_EQ( input.WheelDelta(), ( Vec2{ 0, -1 } ) );
  EXPECT_EQ( input.Text(), "h\xC3\xA9" );
  EXPECT_EQ( input.MousePosition(), ( Vec2{ 10, 5 } ) );

  input.Update();
  EXPECT_EQ( input.MouseDelta(), Vec2{} );
  EXPECT_EQ( input.WheelDelta(), Vec2{} );
  EXPECT_TRUE( input.Text().empty() );
  EXPECT_EQ( input.MousePosition(), ( Vec2{ 10, 5 } ) );
}

TEST_F( InputSystemTest, FrameQueriesWorkDuringDispatch ) {
  const InputID jump = input.NewAction();
  input.MapAction( Key::Space, Trigger::Pressed, jump );
  auto delta  = Vec2{};
  auto text   = std::string{};
  std::ignore = Spawn( input.CreateLayer(), { jump }, [&]( EntityID, const InputEvent &, InputSystem & system ) {
    delta = system.MouseDelta();
    text  = system.Text();
    return CONTINUE;
  } );

  service.MoveMouse( Vec2{ 1, 2 } );
  service.TypeText( "a" );
  service.Press( Key::Space );
  input.Update();
  EXPECT_EQ( delta, ( Vec2{ 1, 2 } ) );
  EXPECT_EQ( text, "a" );
}

TEST_F( InputSystemTest, CursorModeAndTextInputGoToTheService ) {
  input.SetCursorMode( CursorMode::Relative );
  EXPECT_EQ( service.CurrentCursorMode(), CursorMode::Relative );
  EXPECT_EQ( input.CurrentCursorMode(), CursorMode::Relative );

  input.StartTextInput();
  EXPECT_TRUE( service.IsTextInputActive() );
  EXPECT_TRUE( input.IsTextInputActive() );
  input.StopTextInput();
  EXPECT_FALSE( service.IsTextInputActive() );
  EXPECT_FALSE( input.IsTextInputActive() );
}
