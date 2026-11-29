#pragma once

#include <expected>
#include <optional>
#include <string>
#include <string_view>

namespace skye {

// A place to keep the user's files between runs, such as settings: the interface every platform's storage (SDL's user
// storage, and later a browser's) implements, and that tests replace with skye::testing::MockStorage. Paths are
// relative, with '/' between directories; each storage keeps its files apart from every other's.
// Not thread-safe.
class Storage {
public:
  virtual ~Storage() = default;

  // Returns the file's whole contents, or nothing if it does not exist or cannot be read.
  [[nodiscard]] virtual std::optional<std::string> ReadFile( std::string_view path ) = 0;

  // Writes the contents as the whole file, replacing it if it exists. Returns why if it could not.
  [[nodiscard]] virtual std::expected<void, std::string> WriteFile( std::string_view path, std::string_view contents ) = 0;

  // Removes the file. Succeeds if it does not exist. Returns why if it could not.
  [[nodiscard]] virtual std::expected<void, std::string> RemoveFile( std::string_view path ) = 0;
};

}
