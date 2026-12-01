#pragma once

#include <string_view>

namespace skye::text {

/// @file
/// These classify and convert characters as `<cctype>` does in the "C" locale, which is the only locale Skye uses, so
/// only ASCII letters, digits and white space are recognised: a byte of a UTF-8 sequence is never any of them.

/// Returns whether the character is white space: a space, tab, line break, vertical tab or form feed.
[[nodiscard]] bool IsSpace( char c ) noexcept;

/// Returns whether the character is an ASCII letter or digit.
[[nodiscard]] bool IsAlnum( char c ) noexcept;

/// Returns whether the character is a lower-case ASCII letter.
[[nodiscard]] bool IsLower( char c ) noexcept;

/// Returns whether the character is an ASCII digit.
[[nodiscard]] bool IsDigit( char c ) noexcept;

/// Returns the character as an ASCII lower-case letter if it is an upper-case one, and otherwise unchanged.
[[nodiscard]] char ToLower( char c ) noexcept;

/// Returns whether the text has white space at either end.
[[nodiscard]] bool HasOuterSpace( std::string_view text ) noexcept;

/// Returns the text without white space at either end.
[[nodiscard]] std::string_view Trim( std::string_view text ) noexcept;

}
