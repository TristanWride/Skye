#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace skye {

/// The name of the section before the first header, which has no header of its own.
inline constexpr std::string_view INI_UNNAMED_SECTION = "";

/// An INI-style text document: sections of key = value entries, in file order. Skye's config files use it; it has
/// no knowledge of what the values mean.
///
/// The format, as ParseIni() reads it and WriteIni() writes it:
/// - Lines end in `"\n"` or `"\r\n"`. A UTF-8 byte order mark at the start is skipped. Other bytes pass through untouched,
///   so UTF-8 keys and values work.
/// - White space around every line, section name, key and value is trimmed.
/// - Blank lines, and lines whose first character is `'#'` or `';'`, are ignored. Comments take whole lines only: a
///   `'#'` or ';' after a value is part of the value.
/// - "[name]" starts a section. Entries before the first header belong to the unnamed section "".
/// - "key = value" is an entry, split at the first '=': the key is everything before it and the value everything after,
///   which may be empty or contain further '=' signs. There is no quoting or escaping.
/// - Keys are case-sensitive and unique within a section: a repeated key replaces the earlier value. A repeated section
///   header continues the earlier section.
class IniDocument {
public:
  struct Entry {
    std::string key;
    std::string value;

    /// Compares every field.
    friend bool operator==( const Entry &, const Entry & ) = default;
  };

  struct Section {
    std::string        name;
    std::vector<Entry> entries;

    /// Compares every field.
    friend bool operator==( const Section &, const Section & ) = default;
  };

private:
  std::vector<Section> sections_;

public:
  /// Starts with no sections.
  explicit IniDocument() = default;

  /// Returns the sections in order, each with its entries in order.
  [[nodiscard]] std::span<const Section> Sections() const noexcept;

  /// Returns the section with the name, or null if there is none.
  [[nodiscard]] const Section * FindSection( std::string_view name ) const noexcept;

  /// Returns the value of the key in the section, or nothing if either is missing. The view lasts until the document
  /// changes.
  [[nodiscard]] std::optional<std::string_view> Find( std::string_view section, std::string_view key ) const noexcept;

  /// Sets the key in the section to the value, replacing an existing value in place or appending the entry, and the
  /// section if new. Fails if the section, key or value cannot be written (see ValidateIniSection() and so on).
  void Set( std::string_view section, std::string_view key, std::string_view value );

  /// Replaces the section's entries, or appends the section if new. Fails as Set() does for any name, key or value, or
  /// if a key repeats.
  void ReplaceSection( const Section & section );

  /// Removes the section. Returns whether there was one.
  bool RemoveSection( std::string_view name );

  /// Compares the sections and entries.
  friend bool operator==( const IniDocument &, const IniDocument & ) = default;
};

/// Something ParseIni() skipped: a line it could not read, or a key that repeated.
struct IniProblem {
  size_t      line{ 0 }; ///< 1-based.
  std::string message;

  /// Compares every field.
  friend bool operator==( const IniProblem &, const IniProblem & ) = default;
};

/// ParseIni()'s result: everything readable, and what was skipped.
struct IniParseResult {
  IniDocument             document{};
  std::vector<IniProblem> problems;
};

/// Reads the text, never failing: malformed lines (a header without its closing ']' or with an empty name, an entry
/// with an empty key, a line with no '=') are skipped and reported, as are repeated keys (the later value is kept).
[[nodiscard]] IniParseResult ParseIni( std::string_view text );

/// Writes the document as ParseIni() reads it: the unnamed section's entries first, without a header, then each named
/// section's "[name]" header and "key = value" lines, with a blank line between sections. Empty named sections keep
/// their header. Ends with a newline unless empty.
[[nodiscard]] std::string WriteIni( const IniDocument & document );

/// Fails unless the name can be written as a section header: no '[', ']', newline or carriage return, and no leading or
/// trailing white space. The empty name is the unnamed section, which is written without a header.
void ValidateIniSection( std::string_view name );

/// Fails unless the key can be written and read back: not empty, no '=', newline or carriage return, not starting with
/// `'#'`, `';'` or `'['`, and no leading or trailing white space.
void ValidateIniKey( std::string_view key );

/// Fails unless the value can be written and read back: no newline or carriage return, and no leading or trailing white
/// space. Empty is fine.
void ValidateIniValue( std::string_view value );

}
