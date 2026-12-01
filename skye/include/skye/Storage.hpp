#pragma once

#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace skye {

/// Separates the directories in a storage path.
inline constexpr char STORAGE_PATH_SEPARATOR = '/';

/// A place to keep the user's files between runs, such as settings: the interface every platform's storage (SDL's user
/// storage, and later a browser's) implements, and that tests replace with skye::testing::MockStorage. Paths are
/// relative, with '/' between directories; each storage keeps its files apart from every other's. A file can only be
/// written in a directory that exists: storages need not create missing directories, so callers create them first
/// with MakeDirectory().
/// Not thread-safe.
class Storage {
public:
  virtual ~Storage() = default;

  /// Returns the file's whole contents, or nothing if it does not exist or cannot be read.
  [[nodiscard]] virtual std::optional<std::string> ReadFile( std::string_view path ) = 0;

  /// Writes the contents as the whole file, replacing it if it exists. Returns why if it could not.
  [[nodiscard]] virtual std::expected<void, std::string> WriteFile( std::string_view path, std::string_view contents ) = 0;

  /// Removes the file. Succeeds if it does not exist. Returns why if it could not.
  [[nodiscard]] virtual std::expected<void, std::string> RemoveFile( std::string_view path ) = 0;

  /// Creates the directory, whose parent directory must exist (the storage's root always does). Succeeds if it already
  /// exists. Returns why if it could not.
  [[nodiscard]] virtual std::expected<void, std::string> MakeDirectory( std::string_view path ) = 0;

  /// Returns the path of every file in the directory and the directories under it, at any depth, each from the
  /// storage's root, in no particular order. Returns nothing if the directory does not exist or cannot be read.
  [[nodiscard]] virtual std::vector<std::string> ListFiles( std::string_view directory ) = 0;
};

}
