#include "skye/Config.hpp"

#include "skye/Ini.hpp"
#include "skye/MenuText.hpp"
#include "skye/Text.hpp"
#include "skye/Util.hpp"

#include <algorithm>
#include <cstddef>
#include <format>
#include <optional>
#include <ranges>
#include <utility>

namespace skye {

namespace {

constexpr std::string_view FILE_EXTENSION = ".ini";

// Returns whether two names are the same, ignoring ASCII case. Names are ASCII by MenuText's key rules.
[[nodiscard]] bool SameName( std::string_view a, std::string_view b ) noexcept {
  const auto lower = []( char c ) { return c >= 'A' && c <= 'Z' ? static_cast<char>( c - 'A' + 'a' ) : c; };
  return std::ranges::equal( a, b, {}, lower, lower );
}

// Fails unless the root is one or more '/'-separated names, each a valid key: so it is relative, never climbs out of
// the storage's root with "..", and has no empty part.
void ValidateRoot( std::string_view root ) {
  if ( root.empty() ) util::Fail( "The config root directory must not be empty." );

  for ( const auto part : std::views::split( root, STORAGE_PATH_SEPARATOR ) )
    ValidateMenuKey( std::string_view{ part.begin(), part.end() } );
}

}

ConfigHandler::ConfigHandler( ConfigManager & manager, std::string name )
  : manager_{ &manager }
  , name_{ std::move( name ) } {
  const std::string                path = manager.PathFor( name_ );
  const std::optional<std::string> text = manager.storage_.ReadFile( path );
  if ( !text ) return;

  IniParseResult result = ParseIni( *text );
  for ( const IniProblem & problem : result.problems )
    problems_.push_back( std::format( "{}:{}: {}", path, problem.line, problem.message ) );

  for ( const IniDocument::Section & section : result.document.Sections() ) {
    if ( !section.name.empty() ) {
      problems_.push_back( std::format( "{}: ignoring section [{}] and its {} entries: config files have no sections.", path, section.name, section.entries.size() ) );
      continue;
    }

    for ( const IniDocument::Entry & entry : section.entries )
      pairs_.push_back( ConfigPair{ .key = entry.key, .value = entry.value } );
  }
}

ConfigHandler::ConfigHandler( ConfigHandler && other ) noexcept
  : manager_{ std::exchange( other.manager_, nullptr ) }
  , name_{ std::move( other.name_ ) }
  , pairs_{ std::move( other.pairs_ ) }
  , problems_{ std::move( other.problems_ ) } {
  if ( manager_ != nullptr ) manager_->Replace( other, *this );
}

ConfigHandler & ConfigHandler::operator=( ConfigHandler && other ) noexcept {
  if ( this == &other ) return *this;

  if ( manager_ != nullptr ) manager_->Release( *this );
  manager_  = std::exchange( other.manager_, nullptr );
  name_     = std::move( other.name_ );
  pairs_    = std::move( other.pairs_ );
  problems_ = std::move( other.problems_ );
  if ( manager_ != nullptr ) manager_->Replace( other, *this );
  return *this;
}

ConfigHandler::~ConfigHandler() {
  if ( manager_ != nullptr ) manager_->Release( *this );
}

const std::string & ConfigHandler::Name() const noexcept {
  return name_;
}

std::span<const ConfigPair> ConfigHandler::Pairs() const noexcept {
  return pairs_;
}

std::span<const std::string> ConfigHandler::Problems() const noexcept {
  return problems_;
}

std::expected<void, std::string> ConfigHandler::Write( std::span<const ConfigPair> pairs ) {
  CheckLive();

  // Built and checked in full before anything is written, so a bad pair leaves the file as it was.
  auto section = IniDocument::Section{ .name = std::string{ INI_UNNAMED_SECTION }, .entries = {} };
  for ( const ConfigPair & pair : pairs )
    section.entries.push_back( IniDocument::Entry{ .key = pair.key, .value = pair.value } );
  auto document = IniDocument{};
  document.ReplaceSection( section );

  const std::string path = manager_->PathFor( name_ );
  if ( auto made = manager_->MakeDirectoriesFor( path ); !made ) return made;

  if ( auto written = manager_->storage_.WriteFile( path, WriteIni( document ) ); !written ) return written;

  pairs_.assign( pairs.begin(), pairs.end() );
  return {};
}

std::expected<void, std::string> ConfigHandler::Remove() {
  CheckLive();
  if ( auto removed = manager_->storage_.RemoveFile( manager_->PathFor( name_ ) ); !removed ) return removed;

  pairs_.clear();
  return {};
}

void ConfigHandler::CheckLive() const {
  if ( manager_ == nullptr ) util::Fail( "This config handler was moved from and has no file." );
}

ConfigManager::ConfigManager( Storage & storage, std::string root )
  : storage_{ storage }
  , root_{ std::move( root ) } {
  ValidateRoot( root_ );
}

ConfigHandler ConfigManager::HandlerFor( std::string_view name ) {
  ValidateMenuKey( name );
  if ( IsTaken( name ) ) util::Fail( "The config name '{}' is already taken.", name );

  auto handler = ConfigHandler{ *this, std::string{ name } };
  handlers_.push_back( &handler );
  // Elided or moved, the registration follows the handler out.
  return handler;
}

bool ConfigManager::IsTaken( std::string_view name ) const {
  return std::ranges::any_of( handlers_, [&]( const ConfigHandler * handler ) { return SameName( handler->name_, name ); } );
}

const std::string & ConfigManager::Root() const noexcept {
  return root_;
}

std::string ConfigManager::PathFor( std::string_view name ) const {
  ValidateMenuKey( name );

  auto path = root_ + STORAGE_PATH_SEPARATOR;
  for ( const char c : name )
    path += c == MENU_GROUP_SEPARATOR ? STORAGE_PATH_SEPARATOR : c;
  return path + std::string{ FILE_EXTENSION };
}

std::expected<void, std::string> ConfigManager::RemoveAll() {
  auto       result = std::expected<void, std::string>{};
  const auto prefix = root_ + STORAGE_PATH_SEPARATOR;
  for ( const std::string & file : storage_.ListFiles( root_ ) ) {
    // Checked again here, so a storage that lists more than it should can never make this touch other files.
    if ( !file.starts_with( prefix ) ) continue;

    auto removed = storage_.RemoveFile( file );
    if ( !removed && result ) result = std::move( removed );
  }

  for ( ConfigHandler * handler : handlers_ )
    handler->pairs_.clear();
  return result;
}

std::expected<void, std::string> ConfigManager::MakeDirectoriesFor( std::string_view path ) {
  for ( size_t slash = path.find( STORAGE_PATH_SEPARATOR ); slash != std::string_view::npos; slash = path.find( STORAGE_PATH_SEPARATOR, slash + 1 ) )
    if ( auto made = storage_.MakeDirectory( path.substr( 0, slash ) ); !made ) return made;

  return {};
}

void ConfigManager::Replace( const ConfigHandler & from, ConfigHandler & to ) noexcept {
  for ( ConfigHandler *& handler : handlers_ )
    if ( handler == &from ) handler = &to;
}

void ConfigManager::Release( const ConfigHandler & handler ) noexcept {
  std::erase( handlers_, &handler );
}

}
