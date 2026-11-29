#include "app_test.hpp"
#include "skye/App.hpp"
#include "skye/Options.hpp"
#include "skye/OptionsStore.hpp"
#include "skye/sdl/SDLStorage.hpp"

#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>

// A graphics.ini written before the runner starts is loaded before CreateApp(): its valid values are in effect and the
// rest skipped. Saving through the context keeps the other backend's section; restoring the defaults deletes the file.

namespace {

using skye::App;
using skye::AppContext;
using skye::AppResult;
using skye::OptionsStore;
using skye::SDLStorage;
using skye::app_test::APP_IDENTITY;
using skye::app_test::Fail;

constexpr std::string_view PATH = "graphics.ini";

// The saved settings: vsync and antialiasing off, an unknown option and a malformed line (both skipped), and another
// backend's section.
constexpr std::string_view SAVED = "[graphics.sdl_gpu]\n"
                                   "vsync = false\n"
                                   "antialiasing = off\n"
                                   "shadows = high\n"
                                   "not an entry\n"
                                   "\n"
                                   "[graphics.other]\n"
                                   "vsync = true\n";

// What saving writes once vsync is back on.
constexpr std::string_view RESAVED = "[graphics.sdl_gpu]\n"
                                     "antialiasing = off\n"
                                     "vsync = true\n"
                                     "\n"
                                     "[graphics.other]\n"
                                     "vsync = true\n";

// Returns the test identity's storage.
SDLStorage TestStorage() {
  return SDLStorage{ APP_IDENTITY.organisation, APP_IDENTITY.application };
}

// Writes SAVED during static initialisation, before main(), so it is there when the runner loads the settings.
struct SavedSettingsWriter {
  bool written = false;

  explicit SavedSettingsWriter()
    : written{ TestStorage().WriteFile( PATH, SAVED ).has_value() } {}
};

const SavedSettingsWriter WRITER;

// Returns the option's value as it is saved, or nothing if there is no such option.
std::optional<std::string> SavedValue( skye::Options & options, std::string_view key ) {
  const std::optional<skye::OptionID> option = skye::FindOption( options, key );
  if ( !option ) return std::nullopt;

  return skye::FormatOptionValue( options.Descriptors()[*option], options.Get( *option ) );
}

// Checks saving and restoring the defaults on its first frame.
class SettingsApp final : public App {
private:
  OptionsStore & graphics_;

public:
  explicit SettingsApp( OptionsStore & graphics )
    : graphics_{ graphics } {}

  // Leaves no file behind, whatever happened.
  ~SettingsApp() override {
    std::ignore = graphics_.RestoreDefaults();
  }

  AppResult Iterate() override {
    skye::Options & options = graphics_.GetOptions();
    const auto      vsync   = skye::FindOption( options, "vsync" );
    if ( !vsync ) return Fail( "There is no vsync option" );

    options.Set( *vsync, true );
    if ( !graphics_.Save() ) return Fail( "Saving failed" );
    if ( TestStorage().ReadFile( PATH ) != RESAVED ) return Fail( "Saving wrote something unexpected" );

    if ( !graphics_.RestoreDefaults() ) return Fail( "Restoring the defaults failed" );
    if ( TestStorage().ReadFile( PATH ) ) return Fail( "Restoring the defaults left the file" );
    if ( SavedValue( options, "antialiasing" ) == "off" ) return Fail( "Restoring the defaults kept antialiasing off" );
    return AppResult::Success;
  }
};

}

std::unique_ptr<App> skye::CreateApp( AppContext & context, std::span<char * const> ) {
  if ( !app_test::UsesOffscreenDriver() ) return nullptr;

  OptionsStore & graphics = context.settings.graphics;
  auto           app      = std::make_unique<SettingsApp>( graphics ); // Cleans up if a check fails.
  const auto     fail     = [&]( std::string_view why ) {
    std::ignore = Fail( why );
    return nullptr;
  };

  if ( !WRITER.written ) return fail( "Could not write the saved settings" );
  if ( graphics.Path() != PATH || graphics.Section() != "graphics.sdl_gpu" ) return fail( "The graphics settings are not graphics.ini's [graphics.sdl_gpu]" );
  if ( SavedValue( graphics.GetOptions(), "vsync" ) != "false" ) return fail( "vsync = false was not loaded before CreateApp()" );
  if ( SavedValue( graphics.GetOptions(), "antialiasing" ) != "off" ) return fail( "antialiasing = off was not loaded before CreateApp()" );
  return app;
}
