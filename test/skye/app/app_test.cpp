#include "app_test.hpp"

#include <SDL3/SDL.h>

#include <cstdio>
#include <string>

namespace {

/// Runs before main(), so the runner opens the test identity's storage rather than the default one.
const skye::AppIdentityRegistration REGISTRATION{ skye::app_test::APP_IDENTITY };

/// Removes the folders SDL makes for the test identity's user storage, application then organisation, once the program
/// is done with them. SDL removes only empty folders, so files a test left behind (and so the folders) stay to be seen.
struct StorageFolderRemover {
  ~StorageFolderRemover() {
    char * path = SDL_GetPrefPath( skye::app_test::APP_IDENTITY.organisation.c_str(), skye::app_test::APP_IDENTITY.application.c_str() );
    if ( path == nullptr ) return;
    const auto application = std::string{ path };
    SDL_free( path );

    SDL_RemovePath( application.c_str() );
    const std::string organisation = application.substr( 0, application.find_last_of( "/\\", application.size() - 2 ) + 1 );
    SDL_RemovePath( organisation.c_str() );
  }
};

const StorageFolderRemover REMOVER;

}

bool skye::app_test::UsesOffscreenDriver() {
  const char * driver = SDL_GetCurrentVideoDriver();

  // A real window would need a display; ctest sets SDL_VIDEO_DRIVER=offscreen.
  if ( driver == nullptr || std::string_view{ driver } != "offscreen" ) {
    std::fprintf( stderr, "sdl_app_test: needs SDL_VIDEO_DRIVER=offscreen\n" );
    return false;
  }
  return true;
}

void skye::app_test::ReportFailure( std::string_view why ) {
  std::fprintf( stderr, "sdl_app_test: %.*s\n", static_cast<int>( why.size() ), why.data() );
}

void skye::app_test::ReportCleanup( const std::expected<void, std::string> & result ) {
  if ( !result ) ReportFailure( "clean-up failed: " + result.error() );
}

skye::AppResult skye::app_test::Fail( std::string_view why ) {
  ReportFailure( why );
  return AppResult::Failure;
}
