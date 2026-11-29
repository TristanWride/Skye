#pragma once

#include <algorithm>
#include <cctype>
#include <ranges>
#include <string_view>

namespace skye::text {

// The <cctype> functions are undefined for a negative char, so these convert to unsigned char first.

// Returns whether the character is white space: a space, tab, line break, vertical tab or form feed.
[[nodiscard]] inline bool IsSpace( char c ) noexcept {
  return std::isspace( static_cast<unsigned char>( c ) ) != 0;
}

// Returns whether the character is an ASCII letter or digit.
[[nodiscard]] inline bool IsAlnum( char c ) noexcept {
  return std::isalnum( static_cast<unsigned char>( c ) ) != 0;
}

// Returns whether the character is a lower-case ASCII letter.
[[nodiscard]] inline bool IsLower( char c ) noexcept {
  return std::islower( static_cast<unsigned char>( c ) ) != 0;
}

// Returns whether the character is an ASCII digit.
[[nodiscard]] inline bool IsDigit( char c ) noexcept {
  return std::isdigit( static_cast<unsigned char>( c ) ) != 0;
}

// Returns the character as an ASCII lower-case letter if it is an upper-case one, and otherwise unchanged.
[[nodiscard]] inline char ToLower( char c ) noexcept {
  return static_cast<char>( std::tolower( static_cast<unsigned char>( c ) ) );
}

// Returns whether the text has white space at either end.
[[nodiscard]] inline bool HasOuterSpace( std::string_view text ) noexcept {
  return !text.empty() && ( IsSpace( text.front() ) || IsSpace( text.back() ) );
}

// Returns the text without white space at either end.
[[nodiscard]] inline std::string_view Trim( std::string_view text ) noexcept {
  const auto first = std::ranges::find_if_not( text, IsSpace );
  if ( first == text.end() ) return {};

  const auto last = std::ranges::find_if_not( text | std::views::reverse, IsSpace ).base();
  return text.substr( static_cast<size_t>( first - text.begin() ), static_cast<size_t>( last - first ) );
}

}
