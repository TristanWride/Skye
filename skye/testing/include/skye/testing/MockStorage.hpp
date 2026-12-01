#pragma once

#include "skye/Storage.hpp"

#include <cstddef>
#include <expected>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace skye::testing {

/// Storage held in memory, for tests of code that saves files (such as ConfigManager). Files can be put in place and
/// inspected directly, and writes or removals made to fail, to test how callers cope. Like SDL's storage, it writes a
/// file only in a directory that exists, so tests catch callers that forget to create one.
class MockStorage final : public Storage {
private:
  std::map<std::string, std::string, std::less<>> files_;
  std::set<std::string, std::less<>>              directories_;
  bool                                            failWrites_{ false };
  bool                                            failRemoves_{ false };
  size_t                                          writeCount_{ 0 };

public:
  /// Starts with no files.
  explicit MockStorage() = default;

  MockStorage( const MockStorage & )             = delete;
  MockStorage & operator=( const MockStorage & ) = delete;

  /// Returns the file's contents, or nothing if there is no such file.
  [[nodiscard]] std::optional<std::string> ReadFile( std::string_view path ) override;

  /// Stores the contents as the file, unless writes are made to fail or its directory does not exist.
  [[nodiscard]] std::expected<void, std::string> WriteFile( std::string_view path, std::string_view contents ) override;

  /// Forgets the file, unless removals are made to fail.
  [[nodiscard]] std::expected<void, std::string> RemoveFile( std::string_view path ) override;

  /// Creates the directory, unless its parent does not exist.
  [[nodiscard]] std::expected<void, std::string> MakeDirectory( std::string_view path ) override;

  /// Returns every file under the directory, at any depth.
  [[nodiscard]] std::vector<std::string> ListFiles( std::string_view directory ) override;

  /// Puts a file in place directly, as if written earlier, creating its directories.
  void PutFile( std::string_view path, std::string_view contents );

  /// Returns whether the directory exists.
  [[nodiscard]] bool HasDirectory( std::string_view path ) const;

  /// Returns how many directories there are.
  [[nodiscard]] size_t DirectoryCount() const noexcept;

  /// Returns whether the file exists.
  [[nodiscard]] bool HasFile( std::string_view path ) const;

  /// Returns the file's contents. Fails if there is no such file.
  [[nodiscard]] const std::string & FileContents( std::string_view path ) const;

  /// Returns how many files there are.
  [[nodiscard]] size_t FileCount() const noexcept;

  /// Returns how many writes have succeeded.
  [[nodiscard]] size_t WriteCount() const noexcept;

  /// Makes every later WriteFile() and MakeDirectory() fail, or succeed again.
  void FailWrites( bool fail ) noexcept;

  /// Makes every later RemoveFile() fail, or succeed again.
  void FailRemoves( bool fail ) noexcept;
};

}
