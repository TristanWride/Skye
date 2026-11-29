#include "skye/Util.hpp"
#include "skye/testing/ExpectFailure.hpp"
#include "skye/testing/MockStorage.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

namespace {

using skye::testing::MockStorage;
using skye::util::Failure;

}

TEST( MockStorageTest, WritesReadsAndRemovesFiles ) {
  auto storage = MockStorage{};
  EXPECT_EQ( storage.ReadFile( "a.ini" ), std::nullopt );

  EXPECT_TRUE( storage.WriteFile( "a.ini", "x = 1\n" ) );
  EXPECT_FALSE( storage.WriteFile( "dir/b.ini", "" ) ); // Its directory does not exist yet.
  EXPECT_TRUE( storage.MakeDirectory( "dir" ) );
  EXPECT_TRUE( storage.WriteFile( "dir/b.ini", "" ) );
  EXPECT_EQ( storage.ReadFile( "a.ini" ), "x = 1\n" );
  EXPECT_EQ( storage.ReadFile( "dir/b.ini" ), "" ); // An empty file exists.
  EXPECT_EQ( storage.FileCount(), 2u );
  EXPECT_EQ( storage.WriteCount(), 2u );

  EXPECT_TRUE( storage.WriteFile( "a.ini", "x = 2\n" ) );
  EXPECT_EQ( storage.FileContents( "a.ini" ), "x = 2\n" );

  EXPECT_TRUE( storage.RemoveFile( "a.ini" ) );
  EXPECT_TRUE( storage.RemoveFile( "a.ini" ) ); // Already gone: still a success.
  EXPECT_FALSE( storage.HasFile( "a.ini" ) );
  EXPECT_FAILURE( storage.FileContents( "a.ini" ) );
}

TEST( MockStorageTest, FailsWritesAndRemovesOnRequest ) {
  auto storage = MockStorage{};
  storage.PutFile( "a.ini", "x = 1\n" );

  storage.FailWrites( true );
  storage.FailRemoves( true );
  EXPECT_FALSE( storage.WriteFile( "a.ini", "x = 2\n" ) );
  EXPECT_FALSE( storage.RemoveFile( "a.ini" ) );
  EXPECT_FALSE( storage.WriteFile( "a.ini", "" ).error().empty() );
  EXPECT_EQ( storage.FileContents( "a.ini" ), "x = 1\n" );
  EXPECT_EQ( storage.WriteCount(), 0u );

  storage.FailWrites( false );
  storage.FailRemoves( false );
  EXPECT_TRUE( storage.WriteFile( "a.ini", "x = 2\n" ) );
  EXPECT_TRUE( storage.RemoveFile( "a.ini" ) );
}

TEST( MockStorageTest, MakesDirectoriesOneLevelAtATime ) {
  auto storage = MockStorage{};
  EXPECT_FALSE( storage.MakeDirectory( "a/b" ) ); // Its parent does not exist.
  EXPECT_TRUE( storage.MakeDirectory( "a" ) );
  EXPECT_TRUE( storage.MakeDirectory( "a" ) ); // Already there: still a success.
  EXPECT_TRUE( storage.MakeDirectory( "a/b" ) );
  EXPECT_TRUE( storage.HasDirectory( "a/b" ) );
  EXPECT_EQ( storage.DirectoryCount(), 2u );

  // A file is not a directory.
  EXPECT_TRUE( storage.WriteFile( "a/c.ini", "" ) );
  EXPECT_FALSE( storage.MakeDirectory( "a/c.ini" ) );

  storage.FailWrites( true );
  EXPECT_FALSE( storage.MakeDirectory( "a/d" ) );
}

TEST( MockStorageTest, PuttingAFileMakesItsDirectories ) {
  auto storage = MockStorage{};
  storage.PutFile( "a/b/c.ini", "" );
  EXPECT_TRUE( storage.HasDirectory( "a" ) );
  EXPECT_TRUE( storage.HasDirectory( "a/b" ) );
  EXPECT_TRUE( storage.WriteFile( "a/b/d.ini", "" ) );
}

TEST( MockStorageTest, ListsTheFilesUnderADirectory ) {
  auto storage = MockStorage{};
  storage.PutFile( "top.ini", "" );
  storage.PutFile( "config/a.ini", "" );
  storage.PutFile( "config/sub/b.ini", "" );
  storage.PutFile( "configuration/c.ini", "" ); // Shares a prefix, but is not under config.

  std::vector<std::string> files = storage.ListFiles( "config" );
  std::ranges::sort( files );
  EXPECT_EQ( files, ( std::vector<std::string>{ "config/a.ini", "config/sub/b.ini" } ) );
  EXPECT_TRUE( storage.ListFiles( "missing" ).empty() );
  EXPECT_EQ( storage.ListFiles( "" ).size(), 4u );
}
