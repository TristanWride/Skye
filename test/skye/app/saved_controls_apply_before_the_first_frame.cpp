#include "app_test.hpp"
#include "skye/App.hpp"
#include "skye/Config.hpp"
#include "skye/input/InputBinding.hpp"
#include "skye/input/InputCodes.hpp"
#include "skye/input/InputEvent.hpp"
#include "skye/input/InputSystem.hpp"
#include "skye/sdl/SDLStorage.hpp"

#include <algorithm>
#include <memory>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <vector>

/// @file
/// A config/controls.ini written before the runner starts is read by the input system itself: the bindings it saves are in
/// place as soon as CreateApp() creates their inputs, before the first frame, and the defaults mapped after them stay
/// defaults. Saving through the context writes only what differs from the defaults; restoring them deletes the file.

namespace {

using skye::App;
using skye::AppContext;
using skye::AppResult;
using skye::app_test::APP_IDENTITY;
using skye::app_test::Fail;
using skye::app_test::ReportCleanup;
using skye::app_test::ReportFailure;
using skye::input::ActionBinding;
using skye::input::InputID;
using skye::input::InputSystem;
using skye::input::Key;
using skye::input::StateBinding;
using skye::input::Trigger;
using skye::sdl::SDLStorage;

constexpr std::string_view PATH = "config/controls.ini";

/// The saved controls: jump moved to W, the state's keys swapped, and a binding to no known control (skipped).
constexpr std::string_view SAVED = "test.jump = w\n"
                                   "test.move_x = a:1, d:-1\n"
                                   "test.fire = banana\n";

/// What saving writes once the state is back to its defaults.
constexpr std::string_view RESAVED = "test.jump = w\n";

/// Returns the test identity's storage.
SDLStorage TestStorage() {
  return SDLStorage{ APP_IDENTITY.organisation, APP_IDENTITY.application };
}

/// Writes SAVED during static initialisation, before main(), so it is there when the runner creates the input system.
struct SavedControlsWriter {
  bool written{ false };

  explicit SavedControlsWriter() {
    SDLStorage storage = TestStorage();
    written            = storage.MakeDirectory( "config" ) && storage.WriteFile( PATH, SAVED );
  }
};

const SavedControlsWriter WRITER;

/// Checks the bindings on the first frame, then saving and restoring the defaults.
class ControlsApp final : public App {
private:
  InputSystem & input_;
  InputID       jump_;
  InputID       move_;
  InputID       fire_;

public:
  explicit ControlsApp( InputSystem & input )
    : input_{ input }
    , jump_{ input.NewAction( "test.jump", "Test.Jump" ) }
    , move_{ input.NewState( "test.move_x", "Test.Move Horizontally" ) }
    , fire_{ input.NewAction( "test.fire", "Test.Fire" ) } {
    input.MapAction( Key::Space, Trigger::Pressed, jump_ );
    input.MapState( Key::D, move_, 1.0f );
    input.MapState( Key::A, move_, -1.0f );
  }

  /// Leaves no file or directory behind, whatever happened, so the test's storage folders can be removed.
  ~ControlsApp() override {
    ReportCleanup( input_.RestoreDefaults() );
    ReportCleanup( TestStorage().RemoveFile( "config" ) );
  }

  /// Returns whether the saved bindings are in place.
  [[nodiscard]] bool HasSavedBindings() const {
    // The saved value for fire is not a binding, so fire keeps no bindings.
    return input_.ActionBindings( fire_ ).empty() && std::ranges::equal( input_.ActionBindings( jump_ ), std::vector<ActionBinding>{ { Key::W, Trigger::Pressed } } ) && std::ranges::equal( input_.StateBindings( move_ ), std::vector<StateBinding>{ { Key::A, 1.0f }, { Key::D, -1.0f } } );
  }

  AppResult Iterate( const skye::FrameTime & ) override {
    if ( !HasSavedBindings() ) return Fail( "The saved bindings were not in place on the first frame" );

    input_.ResetBindings( move_ );
    if ( !input_.SaveConfig() ) return Fail( "Saving failed" );
    if ( TestStorage().ReadFile( PATH ) != RESAVED ) return Fail( "Saving wrote something unexpected" );

    if ( !input_.RestoreDefaults() ) return Fail( "Restoring the defaults failed" );
    if ( TestStorage().ReadFile( PATH ) ) return Fail( "Restoring the defaults left the file" );
    if ( !std::ranges::equal( input_.ActionBindings( jump_ ), std::vector<ActionBinding>{ { Key::Space, Trigger::Pressed } } ) ) return Fail( "Restoring the defaults kept jump on W" );
    return AppResult::Success;
  }
};

}

std::unique_ptr<App> skye::CreateApp( AppContext & context, std::span<char * const> ) {
  if ( !app_test::UsesOffscreenDriver() ) return nullptr;

  const auto fail = []( std::string_view why ) {
    ReportFailure( why );
    return nullptr;
  };
  if ( !WRITER.written ) return fail( "Could not write the saved controls" );

  if ( context.config.PathFor( InputSystem::CONFIG_NAME ) != PATH ) return fail( "The controls are not saved in config/controls.ini" );

  auto app = std::make_unique<ControlsApp>( context.input ); // Cleans up if a check fails.
  if ( !app->HasSavedBindings() ) return fail( "The saved bindings were not applied when the inputs were created" );

  // The runner logs the messages after CreateApp(); taken here, they are checked instead.
  const std::vector<std::string> messages = context.input.TakeConfigMessages();
  if ( messages.size() != 1 || !messages[0].contains( "banana" ) ) return fail( "The unknown control was not reported" );
  return app;
}
