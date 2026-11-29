#include "skye/Config.hpp"
#include "skye/Util.hpp"
#include "skye/testing/MockStorage.hpp"

#include <gtest/gtest.h>

#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

using skye::ConfigHandler;
using skye::ConfigManager;
using skye::ConfigPair;
using skye::testing::MockStorage;
using skye::util::Failure;

// Returns the handler's pairs as a vector, to compare.
std::vector<ConfigPair> PairsOf( const ConfigHandler & handler ) {
  return { handler.Pairs().begin(), handler.Pairs().end() };
}

}

static_assert( std::is_nothrow_move_constructible_v<ConfigHandler> );
static_assert( !std::is_copy_constructible_v<ConfigHandler> );
static_assert( !std::is_move_constructible_v<ConfigManager> );

TEST( ConfigManagerTest, NamesMapToPathsUnderTheRoot ) {
  auto storage = MockStorage{};
  auto config  = ConfigManager{ storage };
  EXPECT_EQ( config.Root(), "config" );
  EXPECT_EQ( config.PathFor( "controls" ), "config/controls.ini" );
  EXPECT_EQ( config.PathFor( "graphics.sdl_gpu" ), "config/graphics/sdl_gpu.ini" );
  EXPECT_EQ( config.PathFor( "a.b.c-d" ), "config/a/b/c-d.ini" );

  auto other = ConfigManager{ storage, "saves/settings" };
  EXPECT_EQ( other.PathFor( "controls" ), "saves/settings/controls.ini" );
}

TEST( ConfigManagerTest, InvalidNamesAndRootsFail ) {
  auto storage = MockStorage{};
  auto config  = ConfigManager{ storage };
  for ( const std::string_view name : { "", "..", "a..b", ".a", "a.", "a/b", "a\\b", "../a", "a b", "a:b" } ) {
    EXPECT_THROW( std::ignore = config.HandlerFor( name ), Failure ) << name;
    EXPECT_THROW( std::ignore = config.PathFor( name ), Failure ) << name;
  }

  for ( const std::string_view root : { "", "/config", "config/", "a//b", "..", "../config", "a/../b", "c:/config" } )
    EXPECT_THROW( ( ConfigManager{ storage, std::string{ root } } ), Failure ) << root;
}

TEST( ConfigManagerTest, ANameCanBeTakenOnlyOnceAtATime ) {
  auto storage = MockStorage{};
  auto config  = ConfigManager{ storage };
  {
    const ConfigHandler controls = config.HandlerFor( "controls" );
    EXPECT_EQ( controls.Name(), "controls" );
    EXPECT_TRUE( config.IsTaken( "controls" ) );
    EXPECT_THROW( std::ignore = config.HandlerFor( "controls" ), Failure );
    EXPECT_THROW( std::ignore = config.HandlerFor( "Controls" ), Failure ); // Some file systems ignore case.

    // Different names, including nested ones, are fine.
    const ConfigHandler graphics = config.HandlerFor( "graphics" );
    const ConfigHandler sdlGPU   = config.HandlerFor( "graphics.sdl_gpu" );
  }

  // Destroying a handler frees its name.
  EXPECT_FALSE( config.IsTaken( "controls" ) );
  EXPECT_NO_THROW( std::ignore = config.HandlerFor( "controls" ) );
}

TEST( ConfigManagerTest, MovingAHandlerKeepsItsName ) {
  auto storage = MockStorage{};
  auto config  = ConfigManager{ storage };
  auto first   = config.HandlerFor( "controls" );
  auto moved   = std::move( first );
  EXPECT_EQ( moved.Name(), "controls" );
  EXPECT_TRUE( config.IsTaken( "controls" ) );
  EXPECT_THROW( std::ignore = first.Write( {} ), Failure ); // Moved from on purpose.

  // Assigning gives up the old name and takes the new one.
  auto other = config.HandlerFor( "other" );
  other      = std::move( moved );
  EXPECT_EQ( other.Name(), "controls" );
  EXPECT_TRUE( config.IsTaken( "controls" ) );
  EXPECT_FALSE( config.IsTaken( "other" ) );

  // A moved-from handler frees nothing when destroyed.
  {
    auto temporary = std::move( other );
  }
  EXPECT_FALSE( config.IsTaken( "controls" ) );
}

TEST( ConfigHandlerTest, ReadsItsFileOnceAtCreation ) {
  auto storage = MockStorage{};
  storage.PutFile( "config/graphics/sdl_gpu.ini", "vsync = true\nantialiasing = msaa4\n" );
  auto config = ConfigManager{ storage };

  const ConfigHandler handler = config.HandlerFor( "graphics.sdl_gpu" );
  EXPECT_EQ( PairsOf( handler ), ( std::vector<ConfigPair>{ { "vsync", "true" }, { "antialiasing", "msaa4" } } ) );
  EXPECT_TRUE( handler.Problems().empty() );

  // Later changes to the file are not read.
  storage.PutFile( "config/graphics/sdl_gpu.ini", "vsync = false\n" );
  EXPECT_EQ( handler.Pairs().size(), 2u );
}

TEST( ConfigHandlerTest, AMissingFileHasNoPairsAndCreatesNothing ) {
  auto storage = MockStorage{};
  auto config  = ConfigManager{ storage };

  const ConfigHandler handler = config.HandlerFor( "graphics.sdl_gpu" );
  EXPECT_TRUE( handler.Pairs().empty() );
  EXPECT_TRUE( handler.Problems().empty() );
  EXPECT_EQ( storage.FileCount(), 0u );
  EXPECT_EQ( storage.DirectoryCount(), 0u );
}

TEST( ConfigHandlerTest, SkipsAndReportsWhatItCannotRead ) {
  auto storage = MockStorage{};
  storage.PutFile( "config/controls.ini", "a = 1\n"
                                          "not an entry\n"
                                          "a = 2\n"
                                          "[section]\n"
                                          "b = 3\n" );
  auto config = ConfigManager{ storage };

  const ConfigHandler handler = config.HandlerFor( "controls" );
  EXPECT_EQ( PairsOf( handler ), ( std::vector<ConfigPair>{ { "a", "2" } } ) );
  ASSERT_EQ( handler.Problems().size(), 3u );
  EXPECT_TRUE( handler.Problems()[0].starts_with( "config/controls.ini:2:" ) ) << handler.Problems()[0];
  EXPECT_TRUE( handler.Problems()[1].starts_with( "config/controls.ini:3:" ) ) << handler.Problems()[1];
  EXPECT_TRUE( handler.Problems()[2].contains( "[section]" ) ) << handler.Problems()[2];
}

TEST( ConfigHandlerTest, WritingCreatesTheDirectoriesItNeeds ) {
  auto storage = MockStorage{};
  auto config  = ConfigManager{ storage };
  auto handler = config.HandlerFor( "graphics.sdl_gpu" );

  const auto pairs = std::vector<ConfigPair>{ { "vsync", "false" }, { "name", "a = b, c" }, { "empty", "" } };
  ASSERT_TRUE( handler.Write( pairs ) );
  EXPECT_TRUE( storage.HasDirectory( "config" ) );
  EXPECT_TRUE( storage.HasDirectory( "config/graphics" ) );
  EXPECT_EQ( storage.FileContents( "config/graphics/sdl_gpu.ini" ), "vsync = false\nname = a = b, c\nempty = \n" );
  EXPECT_EQ( PairsOf( handler ), pairs );

  // Written again, the file is replaced whole, and reads back the same.
  ASSERT_TRUE( handler.Write( std::vector<ConfigPair>{ { "vsync", "true" } } ) );
  EXPECT_EQ( storage.FileContents( "config/graphics/sdl_gpu.ini" ), "vsync = true\n" );

  auto       other  = ConfigManager{ storage };
  const auto reread = other.HandlerFor( "graphics.sdl_gpu" );
  EXPECT_EQ( PairsOf( reread ), ( std::vector<ConfigPair>{ { "vsync", "true" } } ) );
}

TEST( ConfigHandlerTest, PairsThatCannotBeReadBackFailWithoutWriting ) {
  auto storage = MockStorage{};
  storage.PutFile( "config/controls.ini", "a = 1\n" );
  auto config  = ConfigManager{ storage };
  auto handler = config.HandlerFor( "controls" );

  for ( const auto & bad : { ConfigPair{ "", "x" }, ConfigPair{ "a=b", "x" }, ConfigPair{ "#a", "x" }, ConfigPair{ "a", "x\ny" }, ConfigPair{ "a", " x" } } )
    EXPECT_THROW( std::ignore = handler.Write( std::vector<ConfigPair>{ { "fine", "1" }, bad } ), Failure ) << bad.key << bad.value;
  EXPECT_THROW( std::ignore = handler.Write( std::vector<ConfigPair>{ { "a", "1" }, { "a", "2" } } ), Failure );

  EXPECT_EQ( storage.FileContents( "config/controls.ini" ), "a = 1\n" );
  EXPECT_EQ( storage.WriteCount(), 0u );
  EXPECT_EQ( PairsOf( handler ), ( std::vector<ConfigPair>{ { "a", "1" } } ) );
}

TEST( ConfigHandlerTest, StorageFailuresAreReturned ) {
  auto storage = MockStorage{};
  auto config  = ConfigManager{ storage };
  auto handler = config.HandlerFor( "controls" );

  storage.FailWrites( true );
  EXPECT_FALSE( handler.Write( std::vector<ConfigPair>{ { "a", "1" } } ) );
  EXPECT_TRUE( handler.Pairs().empty() );

  storage.FailWrites( false );
  ASSERT_TRUE( handler.Write( std::vector<ConfigPair>{ { "a", "1" } } ) );
  storage.FailRemoves( true );
  EXPECT_FALSE( handler.Remove() );
  EXPECT_EQ( handler.Pairs().size(), 1u );
}

TEST( ConfigHandlerTest, RemovingDeletesOnlyItsFile ) {
  auto storage = MockStorage{};
  storage.PutFile( "config/graphics/sdl_gpu.ini", "vsync = true\n" );
  storage.PutFile( "config/graphics/other.ini", "vsync = true\n" );
  auto config  = ConfigManager{ storage };
  auto handler = config.HandlerFor( "graphics.sdl_gpu" );

  ASSERT_TRUE( handler.Remove() );
  EXPECT_FALSE( storage.HasFile( "config/graphics/sdl_gpu.ini" ) );
  EXPECT_TRUE( storage.HasFile( "config/graphics/other.ini" ) );
  EXPECT_TRUE( storage.HasDirectory( "config/graphics" ) ); // Directories stay.
  EXPECT_TRUE( handler.Pairs().empty() );
  EXPECT_TRUE( handler.Remove() ); // Already gone: still a success.
}

TEST( ConfigManagerTest, RemovingAllDeletesOnlyFilesUnderTheRoot ) {
  auto storage = MockStorage{};
  storage.PutFile( "config/controls.ini", "a = 1\n" );
  storage.PutFile( "config/graphics/sdl_gpu.ini", "vsync = true\n" );
  storage.PutFile( "config.ini", "kept = yes\n" );
  storage.PutFile( "configuration/x.ini", "kept = yes\n" );
  storage.PutFile( "saves/slot1.sav", "kept" );
  auto       config   = ConfigManager{ storage };
  const auto controls = config.HandlerFor( "controls" );
  EXPECT_EQ( controls.Pairs().size(), 1u );

  ASSERT_TRUE( config.RemoveAll() );
  EXPECT_FALSE( storage.HasFile( "config/controls.ini" ) );
  EXPECT_FALSE( storage.HasFile( "config/graphics/sdl_gpu.ini" ) );
  EXPECT_TRUE( storage.HasFile( "config.ini" ) );
  EXPECT_TRUE( storage.HasFile( "configuration/x.ini" ) );
  EXPECT_TRUE( storage.HasFile( "saves/slot1.sav" ) );
  EXPECT_EQ( storage.FileCount(), 3u );

  // Live handlers forget their pairs.
  EXPECT_TRUE( controls.Pairs().empty() );

  // With nothing there, it still succeeds.
  EXPECT_TRUE( config.RemoveAll() );
}

TEST( ConfigManagerTest, RemovingAllReportsAFailure ) {
  auto storage = MockStorage{};
  storage.PutFile( "config/controls.ini", "a = 1\n" );
  auto config = ConfigManager{ storage };

  storage.FailRemoves( true );
  EXPECT_FALSE( config.RemoveAll() );
  EXPECT_TRUE( storage.HasFile( "config/controls.ini" ) );
}
