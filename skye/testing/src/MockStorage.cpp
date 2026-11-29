#include "skye/testing/MockStorage.hpp"

#include "skye/Util.hpp"

#include <format>

namespace skye::testing {

std::optional<std::string> MockStorage::ReadFile( std::string_view path ) {
  const auto found = files_.find( path );
  if ( found == files_.end() ) return std::nullopt;

  return found->second;
}

std::expected<void, std::string> MockStorage::WriteFile( std::string_view path, std::string_view contents ) {
  if ( failWrites_ ) return std::unexpected{ std::format( "Writing {} was made to fail.", path ) };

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

void MockStorage::PutFile( std::string_view path, std::string_view contents ) {
  files_.insert_or_assign( std::string{ path }, std::string{ contents } );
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
