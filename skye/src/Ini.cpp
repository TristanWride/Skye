#include "skye/Ini.hpp"

#include "skye/Text.hpp"
#include "skye/Util.hpp"

#include <algorithm>
#include <cstddef>
#include <format>

namespace skye {

namespace {

constexpr std::string_view BOM = "\xEF\xBB\xBF";

constexpr char             LINE_FEED                = '\n';
constexpr char             CARRIAGE_RETURN          = '\r';
constexpr std::string_view LINE_BREAKS              = "\r\n";
constexpr char             SECTION_OPEN             = '[';
constexpr char             SECTION_CLOSE            = ']';
constexpr size_t           SECTION_OPEN_LENGTH      = sizeof( SECTION_OPEN );
constexpr size_t           SECTION_CLOSE_LENGTH     = sizeof( SECTION_CLOSE );
constexpr std::string_view BRACKETS                 = "[]";
constexpr std::string_view BRACKETS_AND_LINE_BREAKS = "[]\r\n";
constexpr char             ASSIGNMENT               = '=';
constexpr std::string_view ENTRY_SEPARATOR          = " = "; ///< As written: padded for reading.
constexpr char             HASH_COMMENT             = '#';
constexpr char             SEMICOLON_COMMENT        = ';';

/// Returns whether the text has a line break in it.
[[nodiscard]] bool HasLineBreak( std::string_view text ) noexcept {
  return text.find_first_of( LINE_BREAKS ) != std::string_view::npos;
}

/// Returns whether the text starts a comment line.
[[nodiscard]] bool StartsComment( std::string_view text ) noexcept {
  return text.front() == HASH_COMMENT || text.front() == SEMICOLON_COMMENT;
}

/// Returns the section with the name, as a const pointer in a const vector, or null.
template <class Sections>
[[nodiscard]] auto * FindIn( Sections & sections, std::string_view name ) noexcept {
  const auto found = std::ranges::find( sections, name, &IniDocument::Section::name );
  return found == sections.end() ? nullptr : &*found;
}

}

std::span<const IniDocument::Section> IniDocument::Sections() const noexcept {
  return sections_;
}

const IniDocument::Section * IniDocument::FindSection( std::string_view name ) const noexcept {
  return FindIn( sections_, name );
}

std::optional<std::string_view> IniDocument::Find( std::string_view section, std::string_view key ) const noexcept {
  const Section * found = FindSection( section );
  if ( found == nullptr ) return std::nullopt;

  const auto entry = std::ranges::find( found->entries, key, &Entry::key );
  if ( entry == found->entries.end() ) return std::nullopt;

  return entry->value;
}

void IniDocument::Set( std::string_view section, std::string_view key, std::string_view value ) {
  ValidateIniSection( section );
  ValidateIniKey( key );
  ValidateIniValue( value );

  Section * found = FindIn( sections_, section );
  if ( found == nullptr ) found = &sections_.emplace_back( Section{ .name = std::string{ section }, .entries = {} } );

  const auto entry = std::ranges::find( found->entries, key, &Entry::key );
  if ( entry != found->entries.end() )
    entry->value = value;
  else
    found->entries.push_back( Entry{ .key = std::string{ key }, .value = std::string{ value } } );
}

void IniDocument::ReplaceSection( const Section & section ) {
  ValidateIniSection( section.name );
  for ( auto entry = section.entries.begin(); entry != section.entries.end(); ++entry ) {
    ValidateIniKey( entry->key );
    ValidateIniValue( entry->value );
    if ( std::ranges::find( section.entries.begin(), entry, entry->key, &Entry::key ) != entry )
      util::Fail( "Key '{}' repeats in section '{}'.", entry->key, section.name );
  }

  Section * found = FindIn( sections_, section.name );
  if ( found != nullptr )
    found->entries = section.entries;
  else
    sections_.push_back( section );
}

bool IniDocument::RemoveSection( std::string_view name ) {
  return std::erase_if( sections_, [&]( const Section & section ) { return section.name == name; } ) != 0;
}

IniParseResult ParseIni( std::string_view text ) {
  auto result = IniParseResult{};
  if ( text.starts_with( BOM ) ) text.remove_prefix( BOM.size() );

  // Entries go to the section named by the latest header, kept by name since appending may move the sections.
  auto section = std::string{};
  auto line    = size_t{ 0 };
  while ( !text.empty() ) {
    ++line;
    const size_t     end     = text.find( LINE_FEED );
    std::string_view current = text.substr( 0, end );
    text.remove_prefix( end == std::string_view::npos ? text.size() : end + 1 );
    if ( current.ends_with( CARRIAGE_RETURN ) ) current.remove_suffix( 1 );

    current = text::Trim( current );
    if ( current.empty() || StartsComment( current ) ) continue;

    const auto problem = [&]( std::string message ) {
      result.problems.push_back( IniProblem{ .line = line, .message = std::move( message ) } );
    };

    // A lone carriage return could not be written back, so it never gets into the document.
    if ( current.find( CARRIAGE_RETURN ) != std::string_view::npos ) {
      problem( "Line has a carriage return in it." );
      continue;
    }

    if ( current.front() == SECTION_OPEN ) {
      if ( current.back() != SECTION_CLOSE ) {
        problem( std::format( "Section header '{}' has no closing '{}'.", current, SECTION_CLOSE ) );
        continue;
      }
      current.remove_prefix( SECTION_OPEN_LENGTH );
      current.remove_suffix( SECTION_CLOSE_LENGTH );
      const std::string_view name = text::Trim( current );
      if ( name.empty() || name.find_first_of( BRACKETS ) != std::string_view::npos ) {
        problem( std::format( "Section header '{}{}{}' has an invalid name.", SECTION_OPEN, current, SECTION_CLOSE ) );
        continue;
      }
      section = name;
      if ( result.document.FindSection( section ) == nullptr ) result.document.ReplaceSection( IniDocument::Section{ .name = section, .entries = {} } );
      continue;
    }

    const size_t equals = current.find( ASSIGNMENT );
    if ( equals == std::string_view::npos ) {
      problem( std::format( "Line '{}' is neither a section header nor a key = value entry.", current ) );
      continue;
    }
    const std::string_view key   = text::Trim( current.substr( 0, equals ) );
    const std::string_view value = text::Trim( current.substr( equals + 1 ) );
    if ( key.empty() ) {
      problem( std::format( "Entry '{}' has no key.", current ) );
      continue;
    }

    if ( result.document.Find( section, key ) )
      problem( std::format( "Key '{}' repeats in section '{}'; the later value is kept.", key, section ) );
    result.document.Set( section, key, value );
  }

  return result;
}

std::string WriteIni( const IniDocument & document ) {
  auto text = std::string{};

  const auto writeEntries = [&]( const IniDocument::Section & section ) {
    for ( const IniDocument::Entry & entry : section.entries )
      text += std::format( "{}{}{}{}", entry.key, ENTRY_SEPARATOR, entry.value, LINE_FEED );
  };

  // The unnamed section has no header, so it must come first to be read back into itself.
  const IniDocument::Section * unnamed = document.FindSection( INI_UNNAMED_SECTION );
  if ( unnamed != nullptr ) writeEntries( *unnamed );

  for ( const IniDocument::Section & section : document.Sections() ) {
    if ( section.name.empty() ) continue;

    if ( !text.empty() ) text += LINE_FEED;
    text += std::format( "{}{}{}{}", SECTION_OPEN, section.name, SECTION_CLOSE, LINE_FEED );
    writeEntries( section );
  }
  return text;
}

void ValidateIniSection( std::string_view name ) {
  if ( name.find_first_of( BRACKETS_AND_LINE_BREAKS ) != std::string_view::npos || text::HasOuterSpace( name ) )
    util::Fail( "'{}' cannot be an INI section name.", name );
}

void ValidateIniKey( std::string_view key ) {
  if ( key.empty() || key.find( ASSIGNMENT ) != std::string_view::npos || HasLineBreak( key ) || text::HasOuterSpace( key ) || StartsComment( key ) || key.front() == SECTION_OPEN )
    util::Fail( "'{}' cannot be an INI key.", key );
}

void ValidateIniValue( std::string_view value ) {
  if ( HasLineBreak( value ) || text::HasOuterSpace( value ) )
    util::Fail( "'{}' cannot be an INI value.", value );
}
}
