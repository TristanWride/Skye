#include "skye/sdl/SDLStorage.hpp"

#include <SDL3/SDL.h>
#include <gtest/gtest.h>

#include <optional>
#include <string>
#include <string_view>
#include <tuple>

namespace {

using skye::SDLStorage;

// Names used only by this test, so it never touches a real application's files.
constexpr std::string_view ORGANISATION = "SkyeTest";
constexpr std::string_view APPLICATION  = "sdl_storage_test";

// Runs each test against real user storage under the test's own names, and removes its files and folders afterwards.
// Skips if user storage cannot be opened here.
class SDLStorageTest : public ::testing::Test {
protected:
  SDLStorage storage{ std::string{ ORGANISATION }, std::string{ APPLICATION } };

  void SetUp() override {
    SDL_Storage * probe = SDL_OpenUserStorage( ORGANISATION.data(), APPLICATION.data(), 0 );
    if ( probe == nullptr ) GTEST_SKIP() << "User storage cannot be opened here: " << SDL_GetError();
    std::ignore = SDL_CloseStorage( probe );
    RemoveTestFiles();
  }

  void TearDown() override {
    RemoveTestFiles();

    // The folders SDL made for the names, application then organisation; each is removed only if empty.
    char * path = SDL_GetPrefPath( ORGANISATION.data(), APPLICATION.data() );
    if ( path == nullptr ) return;
    const auto application = std::string{ path };
    SDL_free( path );
    std::ignore = SDL_RemovePath( application.c_str() );

    const std::string organisation = application.substr( 0, application.find_last_of( "/\\", application.size() - 2 ) + 1 );
    std::ignore                    = SDL_RemovePath( organisation.c_str() );
  }

  // Removes every file the tests write.
  void RemoveTestFiles() {
    for ( const std::string_view file : { "test.ini", "empty.ini" } )
      EXPECT_TRUE( storage.RemoveFile( file ) ) << file;
  }
};

}

TEST_F( SDLStorageTest, ReadsNothingForAMissingFile ) {
  EXPECT_EQ( storage.ReadFile( "test.ini" ), std::nullopt );
}

TEST_F( SDLStorageTest, WritesReadsAndRemovesAFile ) {
  const std::string contents = "[graphics.sdl_gpu]\nantialiasing = msaa4\n\xE6\x97\xA5 = \xC3\xA9\n";
  ASSERT_TRUE( storage.WriteFile( "test.ini", contents ) );
  EXPECT_EQ( storage.ReadFile( "test.ini" ), contents );

  // Writing again replaces the whole file, shorter or not.
  ASSERT_TRUE( storage.WriteFile( "test.ini", "x = 1\n" ) );
  EXPECT_EQ( storage.ReadFile( "test.ini" ), "x = 1\n" );

  EXPECT_TRUE( storage.RemoveFile( "test.ini" ) );
  EXPECT_EQ( storage.ReadFile( "test.ini" ), std::nullopt );
}

TEST_F( SDLStorageTest, ReadsAnEmptyFile ) {
  ASSERT_TRUE( storage.WriteFile( "empty.ini", "" ) );
  EXPECT_EQ( storage.ReadFile( "empty.ini" ), "" );
}

TEST_F( SDLStorageTest, RemovingAMissingFileSucceeds ) {
  EXPECT_TRUE( storage.RemoveFile( "test.ini" ) );
  EXPECT_TRUE( storage.RemoveFile( "test.ini" ) );
}

TEST_F( SDLStorageTest, KeepsFilesBetweenStorageObjects ) {
  ASSERT_TRUE( storage.WriteFile( "test.ini", "kept = yes\n" ) );

  auto other = SDLStorage{ std::string{ ORGANISATION }, std::string{ APPLICATION } };
  EXPECT_EQ( other.ReadFile( "test.ini" ), "kept = yes\n" );
}
