#pragma once

#include "skye/Options.hpp"
#include "skye/SettingsFile.hpp"
#include "skye/Storage.hpp"

#include <expected>
#include <string>
#include <vector>

namespace skye {

// Saves a set of options to one section of a settings file, and loads them back: what an options menu's Save and
// Restore Defaults buttons call. Each entry of the section is an option's key and its value as FormatOptionValue()
// spells it:
//
//   [graphics.sdl_gpu]
//   antialiasing = msaa4
//   vsync = true
//
// Other sections of the file (another backend's options, say) are kept as they are. Saving is explicit: changing an
// option changes nothing on disk until Save().
// The storage and options must outlive the store.
class OptionsStore {
private:
  SettingsFile file_;
  std::string  section_;
  Options &    options_;

public:
  // Binds the options to a section of the file at the path in the storage. Reads nothing yet. Fails if the section
  // name cannot be written to an INI file (see ValidateIniSection()).
  explicit OptionsStore( Storage & storage, std::string path, std::string section, Options & options );

  // Returns the options the store loads and saves.
  [[nodiscard]] Options & GetOptions() noexcept;

  // Returns the settings file's path in the storage.
  [[nodiscard]] const std::string & Path() const noexcept;

  // Returns the name of the options' section.
  [[nodiscard]] const std::string & Section() const noexcept;

  // Resets every option to its default, then sets each one the section holds a valid value for. Never fails: a missing
  // or unreadable file, lines that do not parse, keys no option has and values an option does not take here (such as
  // a choice this device does not support) leave the defaults in place. Returns a message for each thing it skipped,
  // for the caller to log; other sections are not looked at.
  std::vector<std::string> Load();

  // Writes every option's current value to the section, replacing what it held, and keeps the rest of the file.
  // Returns why if the storage could not write.
  [[nodiscard]] std::expected<void, std::string> Save();

  // Resets every option to its default and removes the settings file, so the defaults are used from then on, including
  // after a restart. The file goes whole, other sections included: it holds one area's settings. Returns why if the
  // storage could not remove it; the options are reset regardless.
  [[nodiscard]] std::expected<void, std::string> RestoreDefaults();
};

}
