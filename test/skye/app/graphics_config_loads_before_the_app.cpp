#include "app_test.hpp"
#include "skye/App.hpp"
#include "skye/Options.hpp"
#include "skye/gfx/RenderSystem2D.hpp"
#include "skye/sdl/SDLGPURenderSystem2D.hpp"
#include "skye/sdl/SDLStorage.hpp"

#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

/// @file
/// A config/graphics/sdl_gpu.ini written before the runner starts is read by the backend itself when the runner creates
/// it: its valid values are in effect inside CreateApp() and the rest reported. Saving through the context writes only
/// what differs from the defaults; restoring them deletes the file.

namespace {

using skye::App;
using skye::AppContext;
using skye::AppResult;
using skye::app_test::APP_IDENTITY;
using skye::app_test::Fail;
using skye::app_test::ReportCleanup;
using skye::app_test::ReportFailure;
using skye::gfx::RenderSystem2D;
using skye::sdl::SDLGPURenderSystem2D;
using skye::sdl::SDLStorage;

/// The antialiasing choice that turns it off.
constexpr std::string_view OFF_KEY = SDLGPURenderSystem2D::ANTIALIASING_CHOICES.front().key;

constexpr std::string_view PATH = "config/graphics/sdl_gpu.ini";

/// The saved options: vsync and antialiasing off, and an unknown option and a malformed line (both skipped).
constexpr std::string_view SAVED = "vsync = false\n"
                                   "antialiasing = off\n"
                                   "shadows = high\n"
                                   "not an entry\n";

/// What saving writes once vsync is back on.
constexpr std::string_view RESAVED = "antialiasing = off\n";

/// Returns the test identity's storage.
SDLStorage TestStorage() {
  return SDLStorage{ APP_IDENTITY.organisation, APP_IDENTITY.application };
}

/// Writes SAVED during static initialisation, before main(), so it is there when the runner creates the render system.
struct SavedOptionsWriter {
  bool written{ false };

  explicit SavedOptionsWriter() {
    SDLStorage storage = TestStorage();
    written            = storage.MakeDirectory( "config" ) && storage.MakeDirectory( "config/graphics" ) && storage.WriteFile( PATH, SAVED );
  }
};

const SavedOptionsWriter WRITER;

/// Returns the option's value as it is saved, or nothing if there is no such option.
std::optional<std::string> SavedValue( skye::Options & options, std::string_view key ) {
  const std::optional<skye::OptionID> option = skye::FindOption( options, key );
  if ( !option ) return std::nullopt;

  return skye::FormatOptionValue( options.Descriptors()[*option], options.Get( *option ) );
}

/// Checks saving and restoring the defaults on its first frame.
class GraphicsApp final : public App {
private:
  RenderSystem2D & renderSystem_;

public:
  explicit GraphicsApp( RenderSystem2D & renderSystem )
    : renderSystem_{ renderSystem } {}

  /// Leaves no file or directory behind, whatever happened, so the test's storage folders can be removed.
  ~GraphicsApp() override {
    ReportCleanup( renderSystem_.RestoreDefaults() );
    ReportCleanup( TestStorage().RemoveFile( "config/graphics" ) );
    ReportCleanup( TestStorage().RemoveFile( "config" ) );
  }

  AppResult Iterate( const skye::FrameTime & ) override {
    skye::Options & options = renderSystem_.GetOptions();
    const auto      vsync   = skye::FindOption( options, SDLGPURenderSystem2D::VSYNC_KEY );
    if ( !vsync ) return Fail( "There is no vsync option" );

    options.Set( *vsync, true );
    if ( !renderSystem_.SaveConfig() ) return Fail( "Saving failed" );
    if ( TestStorage().ReadFile( PATH ) != RESAVED ) return Fail( "Saving wrote something unexpected" );

    if ( !renderSystem_.RestoreDefaults() ) return Fail( "Restoring the defaults failed" );
    if ( TestStorage().ReadFile( PATH ) ) return Fail( "Restoring the defaults left the file" );
    if ( SavedValue( options, SDLGPURenderSystem2D::ANTIALIASING_KEY ) == OFF_KEY ) return Fail( "Restoring the defaults kept antialiasing off" );
    return AppResult::Success;
  }
};

}

std::unique_ptr<App> skye::CreateApp( AppContext & context, std::span<char * const> ) {
  if ( !app_test::UsesOffscreenDriver() ) return nullptr;

  RenderSystem2D & renderSystem = context.render;
  auto             app          = std::make_unique<GraphicsApp>( renderSystem ); // Cleans up if a check fails.
  const auto       fail         = [&]( std::string_view why ) {
    ReportFailure( why );
    return nullptr;
  };

  if ( !WRITER.written ) return fail( "Could not write the saved options" );
  if ( context.config.PathFor( gfx::GraphicsConfigName( renderSystem.BackendID() ) ) != PATH ) return fail( "The graphics options are not saved in config/graphics/sdl_gpu.ini" );
  if ( SavedValue( renderSystem.GetOptions(), SDLGPURenderSystem2D::VSYNC_KEY ) != "false" ) return fail( "vsync = false was not loaded before CreateApp()" );
  if ( SavedValue( renderSystem.GetOptions(), SDLGPURenderSystem2D::ANTIALIASING_KEY ) != OFF_KEY ) return fail( "antialiasing = off was not loaded before CreateApp()" );

  // The runner logs the messages after CreateApp(); taken here, they are checked instead.
  const std::vector<std::string> messages = renderSystem.TakeConfigMessages();
  if ( messages.size() != 2 ) return fail( "The unknown option and the malformed line were not both reported" );
  return app;
}
