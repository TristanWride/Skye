#include "skye/Ini.hpp"
#include "skye/Util.hpp"

#include <gtest/gtest.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

using skye::IniDocument;
using skye::IniProblem;
using skye::ParseIni;
using skye::WriteIni;
using skye::util::Failure;

using Entries = std::vector<IniDocument::Entry>;

// Returns the lines the parse reported problems on.
std::vector<size_t> ProblemLines( std::string_view text ) {
  auto lines = std::vector<size_t>{};
  for ( const IniProblem & problem : ParseIni( text ).problems )
    lines.push_back( problem.line );
  return lines;
}

}

TEST( IniTest, ParsesSectionsAndEntriesInOrder ) {
  const auto result = ParseIni( "[graphics.sdl_gpu]\nantialiasing = msaa4\nvsync = true\n[graphics.other]\nscale = 1.5\n" );

  EXPECT_TRUE( result.problems.empty() );
  ASSERT_EQ( result.document.Sections().size(), 2u );
  EXPECT_EQ( result.document.Sections()[0].name, "graphics.sdl_gpu" );
  EXPECT_EQ( result.document.Sections()[0].entries, ( Entries{ { "antialiasing", "msaa4" }, { "vsync", "true" } } ) );
  EXPECT_EQ( result.document.Sections()[1].name, "graphics.other" );
  EXPECT_EQ( result.document.Find( "graphics.other", "scale" ), "1.5" );
  EXPECT_EQ( result.document.Find( "graphics.other", "vsync" ), std::nullopt );
  EXPECT_EQ( result.document.Find( "missing", "scale" ), std::nullopt );
}

TEST( IniTest, PutsEntriesBeforeTheFirstHeaderInTheUnnamedSection ) {
  const auto result = ParseIni( "version = 2\n[a]\nx = 1\n" );

  EXPECT_EQ( result.document.Find( "", "version" ), "2" );
  EXPECT_EQ( result.document.Find( "a", "x" ), "1" );
}

TEST( IniTest, SkipsCommentsAndBlankLines ) {
  const auto result = ParseIni( "# A comment\n\n; Another\n   \n[a]\n  # Indented comment\nx = 1\n\n\t\n" );

  EXPECT_TRUE( result.problems.empty() );
  ASSERT_EQ( result.document.Sections().size(), 1u );
  EXPECT_EQ( result.document.Sections()[0].entries, ( Entries{ { "x", "1" } } ) );
}

TEST( IniTest, KeepsCommentCharactersAfterAValue ) {
  const auto result = ParseIni( "[a]\ncolour = #ff0000 ; red\n" );

  EXPECT_EQ( result.document.Find( "a", "colour" ), "#ff0000 ; red" );
}

TEST( IniTest, TrimsWhitespaceEverywhere ) {
  const auto result = ParseIni( "  [  a b  ]  \n\t key one \t=\t value  two \t\n" );

  EXPECT_TRUE( result.problems.empty() );
  EXPECT_EQ( result.document.Find( "a b", "key one" ), "value  two" );
}

TEST( IniTest, ReadsEmptyValuesAndValuesWithEquals ) {
  const auto result = ParseIni( "[a]\nempty =\nspaces =    \nformula = x = y + 1\n" );

  EXPECT_TRUE( result.problems.empty() );
  EXPECT_EQ( result.document.Find( "a", "empty" ), "" );
  EXPECT_EQ( result.document.Find( "a", "spaces" ), "" );
  EXPECT_EQ( result.document.Find( "a", "formula" ), "x = y + 1" );
}

TEST( IniTest, ReadsWindowsLineEndingsAByteOrderMarkAndNoFinalNewline ) {
  const auto result = ParseIni( "\xEF\xBB\xBF[a]\r\nx = 1\r\ny = 2" );

  EXPECT_TRUE( result.problems.empty() );
  EXPECT_EQ( result.document.Find( "a", "x" ), "1" );
  EXPECT_EQ( result.document.Find( "a", "y" ), "2" );
}

TEST( IniTest, PassesUTF8Through ) {
  const auto result = ParseIni( "[d\xC3\xA9j\xC3\xA0]\nnom = \xE6\x97\xA5\xE6\x9C\xAC\n" );

  EXPECT_EQ( result.document.Find( "d\xC3\xA9j\xC3\xA0", "nom" ), "\xE6\x97\xA5\xE6\x9C\xAC" );
}

TEST( IniTest, SkipsAndReportsMalformedLines ) {
  const std::string_view text = "[a]\n"            // 1
                                "x = 1\n"          // 2
                                "no equals sign\n" // 3
                                "= no key\n"       // 4
                                "[unclosed\n"      // 5
                                "[]\n"             // 6
                                "[ ]\n"            // 7
                                "[a]b]\n"          // 8
                                "y = 2\n"          // 9
                                "z\r = 3\n";       // 10: a stray carriage return.

  const auto result = ParseIni( text );
  EXPECT_EQ( ProblemLines( text ), ( std::vector<size_t>{ 3, 4, 5, 6, 7, 8, 10 } ) );
  for ( const IniProblem & problem : result.problems )
    EXPECT_FALSE( problem.message.empty() );

  // The bad headers did not change the section, so y is still in a.
  ASSERT_EQ( result.document.Sections().size(), 1u );
  EXPECT_EQ( result.document.Sections()[0].entries, ( Entries{ { "x", "1" }, { "y", "2" } } ) );
}

TEST( IniTest, KeepsTheLaterOfDuplicateKeysAndReportsIt ) {
  const auto result = ParseIni( "[a]\nx = 1\ny = 2\nx = 3\n" );

  EXPECT_EQ( ProblemLines( "[a]\nx = 1\ny = 2\nx = 3\n" ), ( std::vector<size_t>{ 4 } ) );
  EXPECT_EQ( result.document.Sections()[0].entries, ( Entries{ { "x", "3" }, { "y", "2" } } ) );
}

TEST( IniTest, AllowsTheSameKeyInDifferentSections ) {
  const auto result = ParseIni( "[a]\nx = 1\n[b]\nx = 2\n" );

  EXPECT_TRUE( result.problems.empty() );
  EXPECT_EQ( result.document.Find( "a", "x" ), "1" );
  EXPECT_EQ( result.document.Find( "b", "x" ), "2" );
}

TEST( IniTest, ContinuesARepeatedSection ) {
  const auto result = ParseIni( "[a]\nx = 1\n[b]\ny = 2\n[a]\nz = 3\n" );

  EXPECT_TRUE( result.problems.empty() );
  ASSERT_EQ( result.document.Sections().size(), 2u );
  EXPECT_EQ( result.document.Sections()[0].entries, ( Entries{ { "x", "1" }, { "z", "3" } } ) );
}

TEST( IniTest, KeysAreCaseSensitive ) {
  const auto result = ParseIni( "[a]\nKey = 1\nkey = 2\n" );

  EXPECT_TRUE( result.problems.empty() );
  EXPECT_EQ( result.document.Find( "a", "Key" ), "1" );
  EXPECT_EQ( result.document.Find( "a", "key" ), "2" );
}

TEST( IniTest, ParsesEmptyText ) {
  const auto result = ParseIni( "" );

  EXPECT_TRUE( result.problems.empty() );
  EXPECT_TRUE( result.document.Sections().empty() );
  EXPECT_EQ( WriteIni( result.document ), "" );
}

TEST( IniTest, WritesTheExpectedText ) {
  auto document = IniDocument{};
  document.Set( "graphics.sdl_gpu", "antialiasing", "msaa4" );
  document.Set( "graphics.sdl_gpu", "vsync", "true" );
  document.Set( "graphics.other", "scale", "" );
  document.Set( "", "version", "1" ); // Written first, though set last.

  EXPECT_EQ( WriteIni( document ), "version = 1\n"
                                   "\n"
                                   "[graphics.sdl_gpu]\n"
                                   "antialiasing = msaa4\n"
                                   "vsync = true\n"
                                   "\n"
                                   "[graphics.other]\n"
                                   "scale = \n" );
}

TEST( IniTest, RoundTrips ) {
  auto document = IniDocument{};
  document.Set( "", "top", "level" );
  document.Set( "a", "x", "1" );
  document.Set( "a", "empty", "" );
  document.Set( "a", "spaced value", "has  inner  spaces" );
  document.Set( "b.c", "symbols", "= # ; [ ] = " + std::string{ "x" } );
  document.Set( "d\xC3\xA9j\xC3\xA0", "k", "\xE6\x97\xA5" );
  document.ReplaceSection( IniDocument::Section{ .name = "empty section", .entries = {} } );

  const auto result = ParseIni( WriteIni( document ) );
  EXPECT_TRUE( result.problems.empty() );
  EXPECT_EQ( result.document, document );
  EXPECT_EQ( WriteIni( result.document ), WriteIni( document ) );
}

TEST( IniTest, SetReplacesValuesInPlace ) {
  auto document = IniDocument{};
  document.Set( "a", "x", "1" );
  document.Set( "a", "y", "2" );
  document.Set( "a", "x", "3" );

  EXPECT_EQ( document.Sections()[0].entries, ( Entries{ { "x", "3" }, { "y", "2" } } ) );
}

TEST( IniTest, ReplacesAndRemovesSections ) {
  auto document = ParseIni( "[a]\nx = 1\n[b]\ny = 2\n" ).document;

  document.ReplaceSection( IniDocument::Section{ .name = "a", .entries = { { "z", "3" } } } );
  EXPECT_EQ( document.Sections()[0].name, "a" ); // Kept in place.
  EXPECT_EQ( document.Sections()[0].entries, ( Entries{ { "z", "3" } } ) );

  EXPECT_TRUE( document.RemoveSection( "b" ) );
  EXPECT_FALSE( document.RemoveSection( "b" ) );
  EXPECT_EQ( WriteIni( document ), "[a]\nz = 3\n" );

  EXPECT_THROW( document.ReplaceSection( IniDocument::Section{ .name = "c", .entries = { { "k", "1" }, { "k", "2" } } } ), Failure );
}

TEST( IniTest, RefusesWhatCannotBeReadBack ) {
  auto document = IniDocument{};
  for ( const std::string_view section : { "[x", "x]", " x", "x\n", "x\ry" } )
    EXPECT_THROW( document.Set( section, "k", "v" ), Failure ) << section;
  for ( const std::string_view key : { "", "a=b", "#a", ";a", "[a", " a", "a\t", "a\nb" } )
    EXPECT_THROW( document.Set( "s", key, "v" ), Failure ) << key;
  for ( const std::string_view value : { " v", "v ", "a\nb", "a\rb" } )
    EXPECT_THROW( document.Set( "s", "k", value ), Failure ) << value;

  EXPECT_TRUE( document.Sections().empty() );
}
