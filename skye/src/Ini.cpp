#include "skye/Ini.hpp"

#include "skye/Util.hpp"

#include <algorithm>
#include <format>

namespace skye {

namespace {

constexpr std::string_view WHITESPACE = " \t";
constexpr std::string_view BOM        = "\xEF\xBB\xBF";

// Returns the text without its leading and trailing spaces and tabs.
[[nodiscard]] std::string_view Trim( std::string_view text ) noexcept {
  const size_t first = text.find_first_not_of( WHITESPACE );
  if ( first == std::string_view::npos ) return {};

  return text.substr( first, text.find_last_not_of( WHITESPACE ) - first + 1 );
}

// Returns whether the text has a leading or trailing space or tab.
[[nodiscard]] bool HasOuterWhitespace( std::string_view text ) noexcept {
  return !text.empty() && ( WHITESPACE.contains( text.front() ) || WHITESPACE.contains( text.back() ) );
}

// Returns whether the text has a line break in it.
[[nodiscard]] bool HasLineBreak( std::string_view text ) noexcept {
  return text.find_first_of( "\r\n" ) != std::string_view::npos;
}

// Returns the section with the name, as a const pointer in a const vector, or null.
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
    const size_t     end     = text.find( '\n' );
    std::string_view current = text.substr( 0, end );
    text.remove_prefix( end == std::string_view::npos ? text.size() : end + 1 );
    if ( current.ends_with( '\r' ) ) current.remove_suffix( 1 );

    current = Trim( current );
    if ( current.empty() || current.front() == '#' || current.front() == ';' ) continue;

    const auto problem = [&]( std::string message ) {
      result.problems.push_back( IniProblem{ .line = line, .message = std::move( message ) } );
    };

    // A lone carriage return could not be written back, so it never gets into the document.
    if ( current.find( '' ) != std::string_view::npos ) {
      problem( "Line has a carriage return in it." );
      continue;
  }

  if ( current.front() == '[' ) {
    if ( current.back() != ']' ) {
      problem( std::format( "Section header '{}' has no closing ']'.", current ) );
      continue;
    }
    const std::string_view name = Trim( current.substr( 1, current.size() - 2 ) );
    if ( name.empty() || name.find_first_of( "[]" ) != std::string_view::npos ) {
      problem( std::format( "Section header '{}' has an invalid name.", current ) );
      continue;
    }
    section = name;
    if ( result.document.FindSection( section ) == nullptr ) result.document.ReplaceSection( IniDocument::Section{ .name = section, .entries = {} } );
    continue;
  }

  const size_t equals = current.find( '=' );
  if ( equals == std::string_view::npos ) {
    problem( std::format( "Line '{}' is neither a section header nor a key = value entry.", current ) );
    continue;
  }
  const std::string_view key   = Trim( current.substr( 0, equals ) );
  const std::string_view value = Trim( current.substr( equals + 1 ) );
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
      text += std::format( "{} = {}\n", entry.key, entry.value );
  };

  // The unnamed section has no header, so it must come first to be read back into itself.
  const IniDocument::Section * unnamed = document.FindSection( "" );
  if ( unnamed != nullptr ) writeEntries( *unnamed );

  for ( const IniDocument::Section & section : document.Sections() ) {
    if ( section.name.empty() ) continue;

    if ( !text.empty() ) text += '\n';
    text += std::format( "[{}]\n", section.name );
    writeEntries( section );
  }
  return text;
}

void ValidateIniSection( std::string_view name ) {
  if ( name.find_first_of( "[]\r\n" ) != std::string_view::npos || HasOuterWhitespace( name ) )
    util::Fail( "'{}' cannot be an INI section name.", name );
}

void ValidateIniKey( std::string_view key ) {
  if ( key.empty() || key.find( '=' ) != std::string_view::npos || HasLineBreak( key ) || HasOuterWhitespace( key ) || key.front() == '#' || key.front() == ';' || key.front() == '[' )
    util::Fail( "'{}' cannot be an INI key.", key );
}

void ValidateIniValue( std::string_view value ) {
  if ( HasLineBreak( value ) || HasOuterWhitespace( value ) )
    util::Fail( "'{}' cannot be an INI value.", value );
}
}
