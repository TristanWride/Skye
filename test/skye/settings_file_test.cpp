#include "skye/Ini.hpp"
#include "skye/SettingsFile.hpp"
#include "skye/Util.hpp"
#include "skye/testing/MockStorage.hpp"

#include <gtest/gtest.h>

#include <optional>
#include <string>
#include <tuple>

namespace {

using skye::IniDocument;
using skye::SettingsFile;
using skye::testing::MockStorage;
using skye::util::Failure;

}

TEST( MockStorageTest, WritesReadsAndRemovesFiles ) {
  auto storage = MockStorage{};
  EXPECT_EQ( storage.ReadFile( "a.ini" ), std::nullopt );

  EXPECT_TRUE( storage.WriteFile( "a.ini", "x = 1\n" ) );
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
  EXPECT_THROW( std::ignore = storage.FileContents( "a.ini" ), Failure );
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

TEST( SettingsFileTest, ReadsAMissingFileAsEmpty ) {
  auto storage = MockStorage{};
  auto file    = SettingsFile{ storage, "graphics.ini" };

  const auto result = file.Read();
  EXPECT_TRUE( result.document.Sections().empty() );
  EXPECT_TRUE( result.problems.empty() );
  EXPECT_EQ( file.Path(), "graphics.ini" );
}

TEST( SettingsFileTest, WritesOneSectionAndKeepsTheOthers ) {
  auto storage = MockStorage{};
  storage.PutFile( "graphics.ini", "[graphics.a]\nx = 1\n\n[graphics.b]\ny = 2\n" );
  auto file = SettingsFile{ storage, "graphics.ini" };

  EXPECT_TRUE( file.WriteSection( IniDocument::Section{ .name = "graphics.a", .entries = { { "x", "3" }, { "z", "4" } } } ) );
  EXPECT_EQ( storage.FileContents( "graphics.ini" ), "[graphics.a]\nx = 3\nz = 4\n\n[graphics.b]\ny = 2\n" );

  EXPECT_TRUE( file.WriteSection( IniDocument::Section{ .name = "graphics.c", .entries = { { "w", "5" } } } ) );
  EXPECT_EQ( file.Read().document.Find( "graphics.c", "w" ), "5" );
  EXPECT_EQ( file.Read().document.Find( "graphics.b", "y" ), "2" );
}

TEST( SettingsFileTest, ReportsAndDropsLinesThatDoNotParse ) {
  auto storage = MockStorage{};
  storage.PutFile( "a.ini", "[s]\nx = 1\ngarbage\n[t]\ny = 2\n" );
  auto file = SettingsFile{ storage, "a.ini" };

  EXPECT_EQ( file.Read().problems.size(), 1u );
  EXPECT_TRUE( file.WriteSection( IniDocument::Section{ .name = "s", .entries = { { "x", "9" } } } ) );
  EXPECT_EQ( storage.FileContents( "a.ini" ), "[s]\nx = 9\n\n[t]\ny = 2\n" );
}

TEST( SettingsFileTest, RemovesTheFile ) {
  auto storage = MockStorage{};
  storage.PutFile( "a.ini", "[s]\nx = 1\n" );
  storage.PutFile( "b.ini", "[s]\nx = 1\n" );
  auto file = SettingsFile{ storage, "a.ini" };

  EXPECT_TRUE( file.Remove() );
  EXPECT_FALSE( storage.HasFile( "a.ini" ) );
  EXPECT_TRUE( storage.HasFile( "b.ini" ) );
  EXPECT_TRUE( file.Read().document.Sections().empty() );
}

TEST( SettingsFileTest, ReturnsStorageFailures ) {
  auto storage = MockStorage{};
  storage.PutFile( "a.ini", "[s]\nx = 1\n" );
  auto file = SettingsFile{ storage, "a.ini" };

  storage.FailWrites( true );
  storage.FailRemoves( true );
  EXPECT_FALSE( file.WriteSection( IniDocument::Section{ .name = "s", .entries = {} } ) );
  EXPECT_FALSE( file.Remove() );
  EXPECT_EQ( storage.FileContents( "a.ini" ), "[s]\nx = 1\n" );
}

TEST( SettingsFileTest, FailsForAnInvalidSection ) {
  auto storage = MockStorage{};
  auto file    = SettingsFile{ storage, "a.ini" };

  EXPECT_THROW( std::ignore = file.WriteSection( IniDocument::Section{ .name = "s", .entries = { { "bad=key", "1" } } } ), Failure );
  EXPECT_FALSE( storage.HasFile( "a.ini" ) );
}
