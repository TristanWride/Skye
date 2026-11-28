#include "app_test.hpp"

#include <SDL3/SDL.h>

#include <cstdio>

bool skye::app_test::UsesOffscreenDriver() {
  const char * driver = SDL_GetCurrentVideoDriver();

  // A real window would need a display; ctest sets SDL_VIDEO_DRIVER=offscreen.
  if ( driver == nullptr || std::string_view{ driver } != "offscreen" ) {
    std::fprintf( stderr, "sdl_app_test: needs SDL_VIDEO_DRIVER=offscreen\n" );
    return false;
  }
  return true;
}

skye::AppResult skye::app_test::Fail( std::string_view why ) {
  std::fprintf( stderr, "sdl_app_test: %.*s\n", static_cast<int>( why.size() ), why.data() );
  return AppResult::Failure;
}
