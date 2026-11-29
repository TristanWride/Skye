#pragma once

#include "skye/Ini.hpp"
#include "skye/Storage.hpp"

#include <expected>
#include <string>
#include <string_view>

namespace skye {

// One area's settings file (such as graphics.ini) in a Storage, read and written as an IniDocument. Several users may
// share a file, each owning its own sections: WriteSection() keeps every other section as it was, so one backend's or
// one system's settings never disturb another's.
// The storage must outlive the file.
class SettingsFile {
private:
  Storage &   storage_;
  std::string path_;

public:
  // Refers to the file at the path in the storage; nothing is read or written yet.
  explicit SettingsFile( Storage & storage, std::string path );

  // Returns the file's path in the storage.
  [[nodiscard]] const std::string & Path() const noexcept;

  // Reads and parses the file, never failing: a missing or unreadable file is an empty document, and lines that do not
  // parse are skipped and reported.
  [[nodiscard]] IniParseResult Read() const;

  // Replaces one section of the file, or adds it, keeping every other readable section, and writes the file. Fails as
  // IniDocument::ReplaceSection() does for an invalid section; returns why if the storage could not write.
  [[nodiscard]] std::expected<void, std::string> WriteSection( const IniDocument::Section & section );

  // Removes the file, and with it every section. Returns why if the storage could not.
  [[nodiscard]] std::expected<void, std::string> Remove();
};

}
