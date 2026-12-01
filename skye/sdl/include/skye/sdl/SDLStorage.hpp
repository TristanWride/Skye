#pragma once

#include "skye/Storage.hpp"

#include <chrono>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace skye::sdl {

/// Storage in SDL 3's user storage (SDL_OpenUserStorage()) for an organisation and application, which SDL keeps
/// wherever the platform keeps user data: on desktops, the same folder as SDL_GetPrefPath( organisation, application ).
///
/// SDL asks that user storage be opened only while it is used and closed straight after, which is when some platforms
/// commit what was written, so each call opens the storage, waits for it to be ready, does its work and closes it.
/// Storage is ready at once on desktops; elsewhere a call waits up to READY_TIMEOUT for it, then gives up as if the
/// storage could not be opened (ReadFile() returning nothing). Nothing is opened until the first call, so constructing
/// one never fails.
/// SDL's storage functions need no subsystem initialised.
class SDLStorage final : public Storage {
public:
  /// How long each call waits for the storage to become ready.
  static constexpr auto READY_TIMEOUT = std::chrono::milliseconds{ 1000 };

private:
  std::string organisation_;
  std::string application_;

public:
  /// Refers to the user storage of the organisation and application, which name it as SDL_GetPrefPath() does.
  explicit SDLStorage( std::string organisation, std::string application );

  SDLStorage( const SDLStorage & )             = delete;
  SDLStorage & operator=( const SDLStorage & ) = delete;

  /// Returns the file's contents, or nothing if it does not exist or the storage or file cannot be read.
  [[nodiscard]] std::optional<std::string> ReadFile( std::string_view path ) override;

  /// Writes the file, creating the storage's folder if needed, but not missing directories inside it. Returns SDL's
  /// error if it could not.
  [[nodiscard]] std::expected<void, std::string> WriteFile( std::string_view path, std::string_view contents ) override;

  /// Removes the file, succeeding if it does not exist. Returns SDL's error if it could not.
  [[nodiscard]] std::expected<void, std::string> RemoveFile( std::string_view path ) override;

  /// Creates the directory, succeeding if it exists. Returns SDL's error if it could not.
  [[nodiscard]] std::expected<void, std::string> MakeDirectory( std::string_view path ) override;

  /// Returns every file under the directory, at any depth, or nothing if it does not exist or cannot be read.
  [[nodiscard]] std::vector<std::string> ListFiles( std::string_view directory ) override;
};

}
