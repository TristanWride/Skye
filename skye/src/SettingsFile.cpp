#include "skye/SettingsFile.hpp"

#include <optional>
#include <utility>

namespace skye {

SettingsFile::SettingsFile( Storage & storage, std::string path )
  : storage_{ storage }
  , path_{ std::move( path ) } {}

const std::string & SettingsFile::Path() const noexcept {
  return path_;
}

IniParseResult SettingsFile::Read() const {
  const std::optional<std::string> text = storage_.ReadFile( path_ );
  if ( !text ) return IniParseResult{};

  return ParseIni( *text );
}

std::expected<void, std::string> SettingsFile::WriteSection( const IniDocument::Section & section ) {
  IniDocument document = Read().document;
  document.ReplaceSection( section );
  return storage_.WriteFile( path_, WriteIni( document ) );
}

std::expected<void, std::string> SettingsFile::Remove() {
  return storage_.RemoveFile( path_ );
}

}
