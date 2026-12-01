#pragma once

#include "skye/App.hpp"

#include <expected>
#include <string>
#include <string_view>

/// @file
/// Helpers shared by the SDL app test programs. Each program in this folder is run by Skye's SDL runner
/// (skye::sdl_main), which supplies main(), and defines its own skye::CreateApp() for one scenario. ctest runs it under
/// SDL's offscreen video driver (SDL_VIDEO_DRIVER=offscreen, read when the runner initialises video) and checks its
/// exit code.
///
/// Linking these helpers registers APP_IDENTITY, so the programs' settings are kept apart from any real game's, and
/// removes its user storage folders, if empty, when the program exits.

namespace skye::app_test {

/// The identity every app test program runs under.
inline const auto APP_IDENTITY = AppIdentity{ .organisation = "SkyeTest", .application = "sdl_app_test" };

/// Returns whether SDL is running its offscreen video driver, printing why the program will not run otherwise.
[[nodiscard]] bool UsesOffscreenDriver();

/// Prints why the scenario failed.
void ReportFailure( std::string_view why );

/// Prints why a clean-up step failed, if it did. Clean-up runs on every path, so a failure in it cannot fail the scenario
/// again; the message is for whoever reads the log.
void ReportCleanup( const std::expected<void, std::string> & result );

/// Prints why the scenario failed and returns Failure.
AppResult Fail( std::string_view why );

}
