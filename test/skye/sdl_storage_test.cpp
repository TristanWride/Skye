#include "skye/sdl/SDLStorage.hpp"

#include <SDL3/SDL.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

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

  // Removes every file and directory the tests write, innermost first. SDL removes empty directories like files.
  void RemoveTestFiles() {
    for ( const std::string_view file : { "test.ini", "empty.ini", "dir/sub/c.ini", "dir/b.ini", "dir/sub", "dir" } )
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

TEST_F( SDLStorageTest, MakesDirectoriesAndListsTheirFiles ) {
  ASSERT_TRUE( storage.MakeDirectory( "dir" ) );
  EXPECT_TRUE( storage.MakeDirectory( "dir" ) ); // Already there: still a success.
  ASSERT_TRUE( storage.MakeDirectory( "dir/sub" ) );
  ASSERT_TRUE( storage.WriteFile( "dir/b.ini", "b = 1\n" ) );
  ASSERT_TRUE( storage.WriteFile( "dir/sub/c.ini", "c = 1\n" ) );
  ASSERT_TRUE( storage.WriteFile( "test.ini", "" ) ); // Not under dir.
  EXPECT_EQ( storage.ReadFile( "dir/sub/c.ini" ), "c = 1\n" );

  std::vector<std::string> files = storage.ListFiles( "dir" );
  std::ranges::sort( files );
  EXPECT_EQ( files, ( std::vector<std::string>{ "dir/b.ini", "dir/sub/c.ini" } ) );
  EXPECT_TRUE( storage.ListFiles( "missing" ).empty() );
}

TEST_F( SDLStorageTest, KeepsFilesBetweenStorageObjects ) {
  ASSERT_TRUE( storage.WriteFile( "test.ini", "kept = yes\n" ) );

  auto other = SDLStorage{ std::string{ ORGANISATION }, std::string{ APPLICATION } };
  EXPECT_EQ( other.ReadFile( "test.ini" ), "kept = yes\n" );
}
