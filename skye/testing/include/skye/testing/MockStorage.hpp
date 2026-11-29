#pragma once

#include "skye/Storage.hpp"

#include <cstddef>
#include <expected>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace skye::testing {

// Storage held in memory, for tests of code that saves files (such as OptionsStore). Files can be put in place and
// inspected directly, and writes or removals made to fail, to test how callers cope.
class MockStorage final : public Storage {
private:
  std::map<std::string, std::string, std::less<>> files_;
  bool                                            failWrites_{ false };
  bool                                            failRemoves_{ false };
  size_t                                          writeCount_{ 0 };

public:
  // Starts with no files.
  explicit MockStorage() = default;

  MockStorage( const MockStorage & )             = delete;
  MockStorage & operator=( const MockStorage & ) = delete;

  // Returns the file's contents, or nothing if there is no such file.
  [[nodiscard]] std::optional<std::string> ReadFile( std::string_view path ) override;

  // Stores the contents as the file, unless writes are made to fail.
  [[nodiscard]] std::expected<void, std::string> WriteFile( std::string_view path, std::string_view contents ) override;

  // Forgets the file, unless removals are made to fail.
  [[nodiscard]] std::expected<void, std::string> RemoveFile( std::string_view path ) override;

  // Puts a file in place directly, as if written earlier.
  void PutFile( std::string_view path, std::string_view contents );

  // Returns whether the file exists.
  [[nodiscard]] bool HasFile( std::string_view path ) const;

  // Returns the file's contents. Fails if there is no such file.
  [[nodiscard]] const std::string & FileContents( std::string_view path ) const;

  // Returns how many files there are.
  [[nodiscard]] size_t FileCount() const noexcept;

  // Returns how many writes have succeeded.
  [[nodiscard]] size_t WriteCount() const noexcept;

  // Makes every later WriteFile() fail, or succeed again.
  void FailWrites( bool fail ) noexcept;

  // Makes every later RemoveFile() fail, or succeed again.
  void FailRemoves( bool fail ) noexcept;
};

}
