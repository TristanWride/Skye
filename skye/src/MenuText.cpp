#include "skye/MenuText.hpp"

#include "skye/Text.hpp"
#include "skye/Util.hpp"

#include <algorithm>

namespace skye {

namespace {

constexpr char             KEY_WORD_JOINER = '_';
constexpr char             KEY_DASH        = '-';
constexpr std::string_view EMPTY_GROUP     = "..";

// Returns whether the text has an empty part between dots, or at either end.
[[nodiscard]] bool HasEmptyGroup( std::string_view text ) noexcept {
  return text.empty() || text.front() == MENU_GROUP_SEPARATOR || text.back() == MENU_GROUP_SEPARATOR || text.find( EMPTY_GROUP ) != std::string_view::npos;
}

// Returns whether the character may be part of a key.
[[nodiscard]] bool IsKeyCharacter( char c ) noexcept {
  return text::IsAlnum( c ) || c == KEY_WORD_JOINER || c == MENU_GROUP_SEPARATOR || c == KEY_DASH;
}

}

void ValidateMenuKey( std::string_view key ) {
  if ( HasEmptyGroup( key ) || !std::ranges::all_of( key, IsKeyCharacter ) )
    util::Fail( "'{}' is not a valid key: use letters, digits, '_', '.' and '-', with no empty group between dots.", key );
}

void ValidateMenuText( const MenuText & text, bool dotted ) {
  ValidateMenuKey( text.key );
  if ( text.label.empty() ) util::Fail( "'{}' has an empty label.", text.key );
  if ( dotted && HasEmptyGroup( text.label ) )
    util::Fail( "'{}' has the label '{}', which has an empty subsection between dots.", text.key, text.label );
}

}
