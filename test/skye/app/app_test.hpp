#pragma once

#include "skye/App.hpp"

#include <string_view>

// Helpers shared by the SDL app test programs. Each program in this folder is run by Skye's SDL runner
// (skye::sdl_main), which supplies main(), and defines its own skye::CreateApp() for one scenario. ctest runs it under
// SDL's offscreen video driver (SDL_VIDEO_DRIVER=offscreen, read when the runner initialises video) and checks its exit
// code.

namespace skye::app_test {

// Returns whether SDL is running its offscreen video driver, printing why the program will not run otherwise.
[[nodiscard]] bool UsesOffscreenDriver();

// Prints why the scenario failed and returns Failure.
AppResult Fail( std::string_view why );

}
