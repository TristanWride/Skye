#pragma once

#include "skye/Storage.hpp"

#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace skye {

class ConfigManager;

/// One key and value of a config file. Config files hold only flat strings: each system reads and writes the values'
/// meaning itself.
struct ConfigPair {
  std::string key;
  std::string value;

  /// Compares every field.
  friend bool operator==( const ConfigPair &, const ConfigPair & ) = default;
};

/// One system's config file, given out by ConfigManager::HandlerFor(): the file's key/value pairs, read once when the
/// handler is created, and the means to replace or remove the file. Systems never see the file's path.
///
/// The file is the INI format IniDocument reads and writes, with no sections: "key = value" lines. Reading never fails:
/// a missing or unreadable file has no pairs, and lines that do not parse, repeated keys and anything under a section
/// header are skipped and listed in Problems(), for the system to report. Nothing is written until Write() or Remove().
/// The data is cold: systems read the pairs while loading and write them when saving, and never in between.
///
/// Movable, not copyable. It refers to its manager, which must outlive it, and its name stays taken until it is
/// destroyed.
class ConfigHandler {
private:
  ConfigManager *          manager_{ nullptr }; ///< Borrowed; null once moved from.
  std::string              name_;
  std::vector<ConfigPair>  pairs_;
  std::vector<std::string> problems_;

public:
  /// Takes over the other handler's file and name, leaving it with neither.
  ConfigHandler( ConfigHandler && other ) noexcept;

  /// Gives up this handler's name, then takes over the other's file and name.
  ConfigHandler & operator=( ConfigHandler && other ) noexcept;

  ConfigHandler( const ConfigHandler & )             = delete;
  ConfigHandler & operator=( const ConfigHandler & ) = delete;

  /// Gives the name back to the manager.
  ~ConfigHandler();

  /// Returns the name the handler was given out for.
  [[nodiscard]] const std::string & Name() const noexcept;

  /// Returns the file's pairs in file order: as read when the handler was created, then as last written, or none once
  /// removed.
  [[nodiscard]] std::span<const ConfigPair> Pairs() const noexcept;

  /// Returns what reading the file skipped, one message per problem, naming the file and line.
  [[nodiscard]] std::span<const std::string> Problems() const noexcept;

  /// Replaces the file's contents with the pairs, in order, creating the directories it needs first. Fails, writing
  /// nothing, if a key or value cannot be written and read back (see ValidateIniKey() and ValidateIniValue()) or a key
  /// repeats. Returns why if the storage could not write. Fails if the handler was moved from.
  [[nodiscard]] std::expected<void, std::string> Write( std::span<const ConfigPair> pairs );

  /// Removes the file, leaving no pairs; its directories stay. Succeeds if there is no file. Returns why if the storage
  /// could not remove it. Fails if the handler was moved from.
  [[nodiscard]] std::expected<void, std::string> Remove();

private:
  friend class ConfigManager;

  /// Reads the file for the name, which the manager has checked and registered.
  explicit ConfigHandler( ConfigManager & manager, std::string name );

  /// Fails if the handler was moved from.
  void CheckLive() const;
};

/// Keeps every system's config files in one directory tree of the user's storage, one file per system: each system
/// gets a ConfigHandler for its file at construction, by name, and knows nothing of paths or directories.
///
/// A name is a MenuText key ("controls", "graphics.sdl_gpu"): lower-case letters, digits, '_', '-' and '.', with no empty group
/// between dots. Each '.' starts a subdirectory, so under the default root "controls" is config/controls.ini and
/// "graphics.sdl_gpu" config/graphics/sdl_gpu.ini. Directories are created when a file is first written, never when
/// reading, so nothing appears in storage until something is saved.
///
/// Created by the app runner. The storage must outlive the manager, and the manager every handler.
/// Not thread-safe.
class ConfigManager {
public:
  /// The directory config files are kept under unless another is given.
  static constexpr std::string_view DEFAULT_ROOT = "config";

private:
  Storage &                    storage_;
  std::string                  root_;
  std::vector<ConfigHandler *> handlers_; ///< Every live handler, to check names and to forget pairs.

public:
  /// Keeps config files under the root directory of the storage, reading and creating nothing yet. Fails unless the
  /// root is one or more '/'-separated names, each following the rules for a handler name.
  explicit ConfigManager( Storage & storage, std::string root = std::string{ DEFAULT_ROOT } );

  /// Neither copyable nor movable: handlers point at their manager.
  ConfigManager( const ConfigManager & )             = delete;
  ConfigManager & operator=( const ConfigManager & ) = delete;
  ConfigManager( ConfigManager && )                  = delete;
  ConfigManager & operator=( ConfigManager && )      = delete;

  ~ConfigManager() = default;

  /// Returns a handler for the name's file, reading it. Fails if the name is invalid (keys are lower-case, so names
  /// never differ only by case, which some file systems ignore) or a live handler has it.
  [[nodiscard]] ConfigHandler HandlerFor( std::string_view name );

  /// Returns whether a live handler has the name.
  [[nodiscard]] bool IsTaken( std::string_view name ) const;

  /// Returns the root directory.
  [[nodiscard]] const std::string & Root() const noexcept;

  /// Returns where the name's file is kept in the storage, such as "config/graphics/sdl_gpu.ini". For tests and
  /// debugging: handlers find their own files. Fails if the name is invalid.
  [[nodiscard]] std::string PathFor( std::string_view name ) const;

  /// Removes every file under the root directory, and nothing outside it, for a "restore all defaults" option; the
  /// directories stay. Every live handler is left with no pairs, but the systems holding them keep their current
  /// values: each resets itself. Tries every file, and returns why the first that could not be removed was not.
  [[nodiscard]] std::expected<void, std::string> RemoveAll();

private:
  friend class ConfigHandler;

  /// Creates every directory the path's file needs, outermost first. Returns why if one could not be.
  [[nodiscard]] std::expected<void, std::string> MakeDirectoriesFor( std::string_view path );

  /// Replaces the registered handler with another, for moves.
  void Replace( const ConfigHandler & from, ConfigHandler & to ) noexcept;

  /// Forgets the handler, freeing its name.
  void Release( const ConfigHandler & handler ) noexcept;
};

}
