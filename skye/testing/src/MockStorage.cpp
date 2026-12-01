#include "skye/testing/MockStorage.hpp"

#include "skye/Util.hpp"

#include <format>

namespace {

/// Returns the directory holding the path, or "" for the storage's root.
[[nodiscard]] std::string_view ParentOf( std::string_view path ) noexcept {
  const size_t slash = path.rfind( skye::STORAGE_PATH_SEPARATOR );
  return slash == std::string_view::npos ? std::string_view{} : path.substr( 0, slash );
}

}

namespace skye::testing {

std::optional<std::string> MockStorage::ReadFile( std::string_view path ) {
  const auto found = files_.find( path );
  if ( found == files_.end() ) return std::nullopt;

  return found->second;
}

std::expected<void, std::string> MockStorage::WriteFile( std::string_view path, std::string_view contents ) {
  if ( failWrites_ ) return std::unexpected{ std::format( "Writing {} was made to fail.", path ) };
  if ( !HasDirectory( ParentOf( path ) ) ) return std::unexpected{ std::format( "Cannot write {}: its directory does not exist.", path ) };

  PutFile( path, contents );
  ++writeCount_;
  return {};
}

std::expected<void, std::string> MockStorage::RemoveFile( std::string_view path ) {
  if ( failRemoves_ ) return std::unexpected{ std::format( "Removing {} was made to fail.", path ) };

  const auto found = files_.find( path );
  if ( found != files_.end() ) files_.erase( found );
  return {};
}

std::expected<void, std::string> MockStorage::MakeDirectory( std::string_view path ) {
  if ( failWrites_ ) return std::unexpected{ std::format( "Creating the directory {} was made to fail.", path ) };
  if ( path.empty() || files_.contains( path ) ) return std::unexpected{ std::format( "Cannot create the directory '{}'.", path ) };
  if ( !HasDirectory( ParentOf( path ) ) ) return std::unexpected{ std::format( "Cannot create the directory {}: its parent does not exist.", path ) };

  directories_.emplace( path );
  return {};
}

std::vector<std::string> MockStorage::ListFiles( std::string_view directory ) {
  auto files = std::vector<std::string>{};
  if ( !HasDirectory( directory ) ) return files;

  const auto prefix = std::string{ directory } + STORAGE_PATH_SEPARATOR;
  for ( const auto & [path, contents] : files_ )
    if ( directory.empty() || path.starts_with( prefix ) )
      files.push_back( path );
  return files;
}

void MockStorage::PutFile( std::string_view path, std::string_view contents ) {
  for ( std::string_view parent = ParentOf( path ); !parent.empty(); parent = ParentOf( parent ) )
    directories_.emplace( parent );
  files_.insert_or_assign( std::string{ path }, std::string{ contents } );
}

bool MockStorage::HasDirectory( std::string_view path ) const {
  return path.empty() || directories_.contains( path );
}

size_t MockStorage::DirectoryCount() const noexcept {
  return directories_.size();
}

bool MockStorage::HasFile( std::string_view path ) const {
  return files_.contains( path );
}

const std::string & MockStorage::FileContents( std::string_view path ) const {
  const auto found = files_.find( path );
  if ( found == files_.end() ) util::Fail( "There is no file {}.", path );

  return found->second;
}

size_t MockStorage::FileCount() const noexcept {
  return files_.size();
}

size_t MockStorage::WriteCount() const noexcept {
  return writeCount_;
}

void MockStorage::FailWrites( bool fail ) noexcept {
  failWrites_ = fail;
}

void MockStorage::FailRemoves( bool fail ) noexcept {
  failRemoves_ = fail;
}

}
