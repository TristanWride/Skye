#pragma once

#include <string>
#include <string_view>

namespace skye {

/// Separates the groups (menu subsections) in a key or a label.
inline constexpr char MENU_GROUP_SEPARATOR = '.';

/// The two names of something a player can configure, such as an option or an input action: the text menus show and
/// settings files save. It is cold data, used only to build menus, read and write settings files and debug; nothing
/// that runs every frame looks at it. Code refers to configurable things by small IDs instead, given out when they are
/// described, and keeps the names apart from the values.
///
/// - key: stable and never translated, so saved settings survive a new version or a new language. Lower-case words
///   joined by '_', optionally grouped with '.': "antialiasing", "character.fire_weapon". Lower-case letters, digits, '_',
///   '.' and '-' only, and no empty groups.
/// - label: what a menu shows, with '.' separating the menu subsections that lead to it, outermost first:
///   "Display.Antialiasing", "Display.Vertical Sync", "Character.Fire Weapon". A menu groups everything sharing a
///   prefix under one heading and shows the last part as the item's name. No group may be empty.
///
/// Choices among named values (MSAA 2x, 4x) use the same pair, a saved key ("msaa4") and display text ("MSAA 4x"),
/// whose label is shown as is: a choice's label is not split into subsections.
struct MenuText {
  std::string key;
  std::string label;

  /// Compares every field.
  friend bool operator==( const MenuText &, const MenuText & ) = default;
};

/// Fails unless the key follows MenuText's rules: not empty, only lower-case letters, digits, '_', '.' and '-', and no
/// empty group between dots.
void ValidateMenuKey( std::string_view key );

/// Fails unless the key does, and the label is not empty and, if dotted is true, has no empty subsection between dots.
/// Choices' labels are not dotted.
void ValidateMenuText( const MenuText & text, bool dotted = true );

}
