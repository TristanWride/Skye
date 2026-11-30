#include "skye/Text.hpp"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <ranges>

namespace skye::text {

// The <cctype> functions are undefined for a negative char, so these convert to unsigned char first.

bool IsSpace( char c ) noexcept {
  return std::isspace( static_cast<unsigned char>( c ) ) != 0;
}

bool IsAlnum( char c ) noexcept {
  return std::isalnum( static_cast<unsigned char>( c ) ) != 0;
}

bool IsLower( char c ) noexcept {
  return std::islower( static_cast<unsigned char>( c ) ) != 0;
}

bool IsDigit( char c ) noexcept {
  return std::isdigit( static_cast<unsigned char>( c ) ) != 0;
}

char ToLower( char c ) noexcept {
  return static_cast<char>( std::tolower( static_cast<unsigned char>( c ) ) );
}

bool HasOuterSpace( std::string_view text ) noexcept {
  return !text.empty() && ( IsSpace( text.front() ) || IsSpace( text.back() ) );
}

std::string_view Trim( std::string_view text ) noexcept {
  const auto first = std::ranges::find_if_not( text, IsSpace );
  if ( first == text.end() ) return {};

  const auto last = std::ranges::find_if_not( text | std::views::reverse, IsSpace ).base();
  return text.substr( static_cast<size_t>( first - text.begin() ), static_cast<size_t>( last - first ) );
}

}
