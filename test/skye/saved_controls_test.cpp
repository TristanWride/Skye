#include "skye/Config.hpp"
#include "skye/Util.hpp"
#include "skye/gfx/RenderSystem2D.hpp"
#include "skye/input/InputBinding.hpp"
#include "skye/input/InputCodes.hpp"
#include "skye/input/InputEvent.hpp"
#include "skye/input/InputSystem.hpp"
#include "skye/testing/ExpectFailure.hpp"
#include "skye/testing/InputDriver.hpp"
#include "skye/testing/MockInputService.hpp"
#include "skye/testing/MockRenderSystem2D.hpp"
#include "skye/testing/MockStorage.hpp"
#include "skye/testing/MockWindowManager.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <format>
#include <memory>
#include <ranges>
#include <string>
#include <string_view>
#include <vector>

namespace {

using skye::input::ActionBinding;
using skye::input::InputEvent;
using skye::input::InputHandlerResult;
using skye::input::InputID;
using skye::input::InputListener;
using skye::input::InputSystem;
using skye::input::Key;
using skye::input::MouseButton;
using skye::input::StateBinding;
using skye::input::Trigger;
using skye::testing::InputDriver;
using skye::testing::MockInputService;
using skye::testing::MockRenderSystem2D;
using skye::testing::MockStorage;
using skye::testing::MockWindowManager;

constexpr std::string_view PATH = "config/controls.ini";

/// The game's inputs and their defaults, as a game defines them in its App constructor.
struct Inputs {
  InputID fire;
  InputID jump;
  InputID use;
  InputID move;
};

class SavedControlsTest : public ::testing::Test {
protected:
  MockWindowManager            windows;
  MockInputService             service{ windows };
  MockStorage                  storage;
  skye::ConfigManager          config{ storage };
  std::unique_ptr<InputSystem> input;

  /// Creates the input system, which reads whatever config/controls.ini the storage holds.
  InputSystem & Start() {
    input = std::make_unique<InputSystem>( service, config );
    return *input;
  }

  /// Creates the game's inputs and maps their defaults.
  Inputs Define() {
    const auto inputs = Inputs{
      .fire = input->NewAction( "character.fire_weapon", "Character.Fire Weapon" ),
      .jump = input->NewAction( "character.jump", "Character.Jump" ),
      .use  = input->NewAction( "character.use", "Character.Use" ),
      .move = input->NewState( "character.move_x", "Character.Move Horizontally" ),
    };
    input->MapAction( MouseButton::Left, Trigger::Pressed, inputs.fire );
    input->MapAction( Key::Space, Trigger::Pressed, inputs.jump );
    input->MapAction( Key::E, Trigger::Pressed, inputs.use );
    input->MapAction( Key::E, Trigger::Released, inputs.use );
    input->MapState( Key::D, inputs.move, 1.0f );
    input->MapState( Key::A, inputs.move, -1.0f );
    return inputs;
  }

  /// Returns the controls' messages, taking them.
  std::vector<std::string> Messages() { return input->TakeConfigMessages(); }

  std::vector<ActionBinding> ActionsOf( InputID action ) const { return { std::from_range, input->ActionBindings( action ) }; }
  std::vector<StateBinding>  StatesOf( InputID state ) const { return { std::from_range, input->StateBindings( state ) }; }
};

/// Logs the inputs it receives.
class LoggingListener final : public InputListener {
private:
  std::vector<InputID> & log_;

public:
  explicit LoggingListener( std::vector<InputID> & log )
    : log_{ log } {}

  InputHandlerResult OnInputEvent( const InputEvent & event, InputSystem & ) override {
    log_.push_back( event.input );
    return InputHandlerResult::Continue;
  }
};

}

TEST_F( SavedControlsTest, TheFileIsTheControlsConfig ) {
  Start();
  EXPECT_EQ( InputSystem::CONFIG_NAME, "controls" );
  EXPECT_TRUE( config.IsTaken( "controls" ) );
  EXPECT_EQ( config.PathFor( InputSystem::CONFIG_NAME ), PATH );

  // One input system per config manager: the name is taken.
  EXPECT_FAILURE( ( InputSystem{ service, config } ) );
}

TEST_F( SavedControlsTest, WithNoFileInputsFollowTheirDefaults ) {
  Start();
  const Inputs inputs = Define();
  EXPECT_EQ( ActionsOf( inputs.fire ), ( std::vector<ActionBinding>{ { MouseButton::Left, Trigger::Pressed } } ) );
  EXPECT_EQ( StatesOf( inputs.move ), ( std::vector<StateBinding>{ { Key::D, 1.0f }, { Key::A, -1.0f } } ) );
  EXPECT_TRUE( input->FollowsDefaults( inputs.fire ) );
  EXPECT_TRUE( Messages().empty() );

  // Nothing is written unless asked.
  EXPECT_EQ( storage.FileCount(), 0 );
  EXPECT_EQ( storage.WriteCount(), 0 );
}

TEST_F( SavedControlsTest, SavingWritesOnlyTheInputsThatDifferFromTheirDefaults ) {
  Start();
  const Inputs inputs = Define();
  input->Unbind( inputs.fire, MouseButton::Left );
  input->Bind( inputs.fire, ActionBinding{ .control = MouseButton::Right } );
  input->Bind( inputs.fire, ActionBinding{ .control = Key::F, .trigger = Trigger::Released } );
  input->ClearBindings( inputs.use );
  input->Bind( inputs.move, StateBinding{ .control = Key::Right, .value = 0.5f } );
  input->Bind( inputs.move, StateBinding{ .control = Key::Left, .value = -1e-7f } );

  // Rebound to the defaults in another order: still the defaults, so not saved.
  input->Unbind( inputs.jump, Key::Space );
  input->Bind( inputs.jump, ActionBinding{ .control = Key::Space } );

  ASSERT_TRUE( input->SaveConfig() );
  EXPECT_EQ( storage.FileContents( PATH ), "character.fire_weapon = mouse_right, f:released\n"
                                           "character.use = \n"
                                           "character.move_x = d:1, a:-1, right:0.5, left:-1e-07\n" );
}

TEST_F( SavedControlsTest, SavingWithEverythingAtItsDefaultsWritesAnEmptyFile ) {
  Start();
  Define();
  ASSERT_TRUE( input->SaveConfig() );
  EXPECT_EQ( storage.FileContents( PATH ), "" );
}

TEST_F( SavedControlsTest, SavedBindingsReplaceTheDefaultsWhenInputsAreCreated ) {
  storage.PutFile( PATH, "character.fire_weapon = mouse_left, f\n"
                         "character.use = left_ctrl, left_ctrl:released, q:pressed\n"
                         "character.move_x = right:1, left:-1\n" );
  Start();
  const Inputs inputs = Define();
  EXPECT_TRUE( Messages().empty() );

  // The game's defaults, mapped after creation, are recorded but leave the saved bindings in place.
  EXPECT_EQ( ActionsOf( inputs.fire ), ( std::vector<ActionBinding>{ { MouseButton::Left, Trigger::Pressed }, { Key::F, Trigger::Pressed } } ) );
  EXPECT_EQ( ActionsOf( inputs.use ), ( std::vector<ActionBinding>{ { Key::LeftCtrl, Trigger::Pressed }, { Key::LeftCtrl, Trigger::Released }, { Key::Q, Trigger::Pressed } } ) );
  EXPECT_EQ( StatesOf( inputs.move ), ( std::vector<StateBinding>{ { Key::Right, 1.0f }, { Key::Left, -1.0f } } ) );
  EXPECT_EQ( input->DefaultStateBindings( inputs.move ).size(), 2 );
  EXPECT_FALSE( input->FollowsDefaults( inputs.fire ) );

  // Inputs without an entry follow their defaults.
  EXPECT_EQ( ActionsOf( inputs.jump ), ( std::vector<ActionBinding>{ { Key::Space, Trigger::Pressed } } ) );
  EXPECT_TRUE( input->FollowsDefaults( inputs.jump ) );

  // The saved bindings fire.
  auto log      = std::vector<InputID>{};
  auto listener = LoggingListener{ log };
  input->AddListener( input->CreateLayer(), listener, { inputs.fire, inputs.use, inputs.move } );
  service.Press( InputDriver::EventHandler( *input ), Key::F );
  service.Press( InputDriver::EventHandler( *input ), Key::E );
  service.Press( InputDriver::EventHandler( *input ), Key::Right );
  InputDriver::PollStates( *input, std::chrono::nanoseconds::zero() );
  EXPECT_EQ( log, ( std::vector<InputID>{ inputs.fire, inputs.move } ) );
  EXPECT_EQ( input->State( inputs.move ), 1.0f );
  EXPECT_EQ( storage.WriteCount(), 0 );
}

TEST_F( SavedControlsTest, SavedBindingsApplyToInputsCreatedLater ) {
  storage.PutFile( PATH, "vehicle.horn = h\n" );
  Start();
  Define();

  // Created after the others, as a game might on first entering a vehicle; its default is mapped first this time.
  const InputID horn = input->NewAction( "vehicle.horn", "Vehicle.Horn" );
  input->MapAction( Key::Space, Trigger::Pressed, horn );
  EXPECT_EQ( ActionsOf( horn ), ( std::vector<ActionBinding>{ { Key::H, Trigger::Pressed } } ) );
  EXPECT_EQ( input->DefaultActionBindings( horn ).size(), 1 );
  EXPECT_TRUE( Messages().empty() );
}

TEST_F( SavedControlsTest, AnEmptyEntryMeansUnbound ) {
  storage.PutFile( PATH, "character.use =\n"
                         "character.move_x =   \n" );
  Start();
  const Inputs inputs = Define();
  EXPECT_TRUE( input->ActionBindings( inputs.use ).empty() );
  EXPECT_TRUE( input->StateBindings( inputs.move ).empty() );
  EXPECT_FALSE( input->HasDefaultBindings( inputs.use ) );
  EXPECT_TRUE( Messages().empty() );
}

TEST_F( SavedControlsTest, BadEntriesAreSkippedAndReported ) {
  storage.PutFile( PATH, "character.fire_weapon = mouse_left, banana\n" // Unknown control.
                         "character.jump = space:sideways\n"            // Unknown trigger.
                         "character.use = e, , q\n"                     // Empty binding.
                         "character.move_x = d:1, a:nan\n"              // Not a finite value.
                         "skye.quit = escape\n"                         // A built-in input.
                         "not an entry\n"                               // Not INI.
                         "[gamepad]\n"                                  // Config files have no sections.
                         "character.jump = button_a\n" );
  Start();
  const Inputs inputs = Define();

  const std::vector<std::string> messages = Messages();
  EXPECT_EQ( messages.size(), 7 );
  for ( const std::string_view expected : { "config/controls.ini:6:", "[gamepad]", "banana", "sideways", "empty", "nan", "skye.quit" } )
    EXPECT_TRUE( std::ranges::any_of( messages, [&]( const std::string & message ) { return message.contains( expected ); } ) ) << expected;
  EXPECT_TRUE( Messages().empty() ); // Taken.

  for ( const InputID each : { inputs.fire, inputs.jump, inputs.use, inputs.move } )
    EXPECT_TRUE( input->FollowsDefaults( each ) );
  EXPECT_EQ( ActionsOf( inputs.fire ), ( std::vector<ActionBinding>{ { MouseButton::Left, Trigger::Pressed } } ) );
}

TEST_F( SavedControlsTest, BindingsOfTheWrongKindAreSkippedWhenTheInputIsCreated ) {
  storage.PutFile( PATH, "character.fire_weapon = mouse_left:1\n"
                         "character.move_x = d, a:-1\n" );
  Start();
  EXPECT_TRUE( Messages().empty() ); // Nothing knows yet which inputs are actions.

  const Inputs                   inputs   = Define();
  const std::vector<std::string> messages = Messages();
  ASSERT_EQ( messages.size(), 2 );
  EXPECT_TRUE( messages[0].contains( "character.fire_weapon" ) );
  EXPECT_TRUE( messages[1].contains( "character.move_x" ) );
  EXPECT_TRUE( input->FollowsDefaults( inputs.fire ) );
  EXPECT_TRUE( input->FollowsDefaults( inputs.move ) );

  // Skipped entries are dropped, so saving does not write them back.
  ASSERT_TRUE( input->SaveConfig() );
  EXPECT_EQ( storage.FileContents( PATH ), "" );
}

TEST_F( SavedControlsTest, SavingKeepsEntriesForInputsNotCreatedYet ) {
  storage.PutFile( PATH, "vehicle.horn = h\n"
                         "character.jump = w\n" );
  Start();
  const Inputs inputs = Define();
  input->ResetBindings( inputs.jump );

  ASSERT_TRUE( input->SaveConfig() );
  EXPECT_EQ( storage.FileContents( PATH ), "vehicle.horn = h\n" );
}

TEST_F( SavedControlsTest, NothingIsCreatedUntilSaved ) {
  Start();
  const Inputs inputs = Define();
  input->Bind( inputs.jump, ActionBinding{ .control = Key::W } );
  EXPECT_EQ( storage.DirectoryCount(), 0u );
  EXPECT_EQ( storage.FileCount(), 0u );

  ASSERT_TRUE( input->SaveConfig() );
  EXPECT_TRUE( storage.HasDirectory( "config" ) );
  EXPECT_EQ( storage.FileContents( PATH ), "character.jump = space, w\n" );
}

TEST_F( SavedControlsTest, SavedControlsLoadBackTheSame ) {
  Start();
  Inputs inputs = Define();
  input->ClearBindings( inputs.fire );
  input->Bind( inputs.fire, ActionBinding{ .control = MouseButton::X1, .trigger = Trigger::Released } );
  input->Bind( inputs.move, StateBinding{ .control = Key::D, .value = 0.25f } );
  ASSERT_TRUE( input->SaveConfig() );
  const std::string saved = storage.FileContents( PATH );

  // A new run.
  input.reset();
  Start();
  inputs = Define();
  EXPECT_EQ( ActionsOf( inputs.fire ), ( std::vector<ActionBinding>{ { MouseButton::X1, Trigger::Released } } ) );
  EXPECT_EQ( StatesOf( inputs.move ), ( std::vector<StateBinding>{ { Key::D, 0.25f }, { Key::A, -1.0f } } ) );
  ASSERT_TRUE( input->SaveConfig() );
  EXPECT_EQ( storage.FileContents( PATH ), saved );
}

TEST_F( SavedControlsTest, RestoringTheDefaultsResetsBindingsAndDeletesTheFile ) {
  const std::string graphicsName = skye::gfx::GraphicsConfigName( MockRenderSystem2D::BACKEND_ID ); // Another system's config.
  storage.PutFile( PATH, "character.jump = w\n"
                         "vehicle.horn = h\n" );
  const std::string outside     = std::format( "{}.ini", skye::gfx::RENDER_SYSTEM_CONFIG_NAME );
  const std::string outsideText = std::format( "[{}]\nvsync = false\n", graphicsName );
  const std::string inside      = config.PathFor( graphicsName );
  const std::string insideText  = "vsync = false\n";
  storage.PutFile( outside, outsideText );
  storage.PutFile( inside, insideText );
  Start();
  const Inputs inputs = Define();
  input->Bind( inputs.fire, ActionBinding{ .control = Key::F } );

  ASSERT_TRUE( input->RestoreDefaults() );
  EXPECT_FALSE( storage.HasFile( PATH ) );
  for ( const InputID each : { inputs.fire, inputs.jump, inputs.use, inputs.move } ) {
    EXPECT_TRUE( input->HasDefaultBindings( each ) );
    EXPECT_TRUE( input->FollowsDefaults( each ) );
  }

  // Saved entries for inputs not created yet are forgotten too.
  const InputID horn = input->NewAction( "vehicle.horn", "Vehicle.Horn" );
  EXPECT_TRUE( input->FollowsDefaults( horn ) );

  // Other files stay, inside the config directory and outside it.
  EXPECT_EQ( storage.FileContents( outside ), outsideText );
  EXPECT_EQ( storage.FileContents( inside ), insideText );
}

TEST_F( SavedControlsTest, StorageFailuresAreReturned ) {
  Start();
  const Inputs inputs = Define();
  input->ClearBindings( inputs.fire );

  storage.FailWrites( true );
  EXPECT_FALSE( input->SaveConfig() );
  storage.FailRemoves( true );
  EXPECT_FALSE( input->RestoreDefaults() );
  EXPECT_TRUE( input->HasDefaultBindings( inputs.fire ) ); // Reset regardless.
}

TEST_F( SavedControlsTest, SavedBindingsApplyToInputsCreatedDuringDispatch ) {
  storage.PutFile( PATH, "vehicle.horn = h\n" );
  Start();
  const InputID enter = input->NewAction( "vehicle.enter", "Vehicle.Enter" );
  input->MapAction( Key::E, Trigger::Pressed, enter );
  auto horn   = InputID{ 0 };
  auto log    = std::vector<InputID>{};
  auto logger = LoggingListener{ log };
  input->AddListener( input->CreateLayer(), logger, { enter } );

  // Created from inside a handler, with its default mapped straight after: the saved binding still wins.
  struct Creator final : public InputListener {
    InputID & horn;

    explicit Creator( InputID & h )
      : horn{ h } {}

    InputHandlerResult OnInputEvent( const InputEvent &, InputSystem & system ) override {
      horn = system.NewAction( "vehicle.horn", "Vehicle.Horn" );
      system.MapAction( Key::Space, Trigger::Pressed, horn );
      return InputHandlerResult::Continue;
    }
  };
  auto creator = Creator{ horn };
  input->AddListener( input->CreateLayer(), creator, { enter } );

  service.Press( InputDriver::EventHandler( *input ), Key::E );
  ASSERT_NE( horn, 0 );
  EXPECT_EQ( ActionsOf( horn ), ( std::vector<ActionBinding>{ { Key::H, Trigger::Pressed } } ) );
  EXPECT_FALSE( input->FollowsDefaults( horn ) );
}
