#pragma once

#include "skye/Config.hpp"
#include "skye/Options.hpp"

#include <expected>
#include <string>
#include <vector>

namespace skye {

/// @file
/// Loading and saving a set of options through a system's config file, for systems whose config is their options (a
/// graphics backend's, say). Each pair of the file is an option's key and its value as FormatOptionValue() spells it:
///
/// ```ini
/// antialiasing = off
/// vsync = false
/// ```
///
/// Only options that differ from their defaults are saved, so the others follow the defaults next time, even changed
/// ones (such as a default that depends on the device).

/// Sets each option the config file holds a valid value for, leaving the others as they are. Never fails: keys no
/// option has and values an option does not take here (such as a choice this device does not support) are skipped. Returns a
/// message for each thing skipped, for the system to report: the handler's Problems(), then one per skipped pair.
[[nodiscard]] std::vector<std::string> LoadOptions( Options & options, const ConfigHandler & config );

/// Writes a pair for each option whose value differs from its default, in ID order, replacing the file. Returns why if
/// the storage could not write.
[[nodiscard]] std::expected<void, std::string> SaveOptions( const Options & options, ConfigHandler & config );

/// Resets every option to its default and removes the config file, so the defaults are used from then on, including
/// after a restart. Returns why if the storage could not remove it; the options are reset regardless.
[[nodiscard]] std::expected<void, std::string> RestoreDefaultOptions( Options & options, ConfigHandler & config );

}
