#include "skye/MenuText.hpp"

#include "skye/Text.hpp"
#include "skye/Util.hpp"

#include <algorithm>

namespace skye {

namespace {

constexpr char KEY_WORD_JOINER = '_';
constexpr char KEY_DASH        = '-';

/// Returns whether the text has an empty part between dots, or at either end.
[[nodiscard]] bool HasEmptyGroup( std::string_view text ) noexcept {
  const auto twoSeparators = []( char first, char second ) { return first == MENU_GROUP_SEPARATOR && second == MENU_GROUP_SEPARATOR; };
  return text.empty() || text.front() == MENU_GROUP_SEPARATOR || text.back() == MENU_GROUP_SEPARATOR || std::ranges::adjacent_find( text, twoSeparators ) != text.end();
}

/// Returns whether the character may be part of a key.
[[nodiscard]] bool IsKeyCharacter( char c ) noexcept {
  return text::IsLower( c ) || text::IsDigit( c ) || c == KEY_WORD_JOINER || c == MENU_GROUP_SEPARATOR || c == KEY_DASH;
}

}

void ValidateMenuKey( std::string_view key ) {
  if ( HasEmptyGroup( key ) || !std::ranges::all_of( key, IsKeyCharacter ) )
    util::Fail( "'{}' is not a valid key: use lower-case letters, digits, '{}', '{}' and '{}', with no empty group between dots.", key, KEY_WORD_JOINER, MENU_GROUP_SEPARATOR, KEY_DASH );
}

void ValidateMenuText( const MenuText & text, bool dotted ) {
  ValidateMenuKey( text.key );
  if ( text.label.empty() ) util::Fail( "'{}' has an empty label.", text.key );
  if ( dotted && HasEmptyGroup( text.label ) )
    util::Fail( "'{}' has the label '{}', which has an empty subsection between dots.", text.key, text.label );
}

}
