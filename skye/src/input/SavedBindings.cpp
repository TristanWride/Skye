#include "skye/input/SavedBindings.hpp"

#include "skye/input/ControlNames.hpp"
#include "skye/input/InputEvent.hpp"

#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <format>
#include <optional>
#include <system_error>

namespace skye::input {

namespace {

// Returns the text without spaces and tabs at either end.
[[nodiscard]] std::string_view Trim( std::string_view text ) noexcept {
  const size_t first = text.find_first_not_of( " \t" );
  if ( first == std::string_view::npos ) return {};

  return text.substr( first, text.find_last_not_of( " \t" ) - first + 1 );
}

// Reads a whole finite float, or returns nothing.
[[nodiscard]] std::optional<float> ParseValue( std::string_view text ) noexcept {
  auto value              = 0.0f;
  const auto [end, error] = std::from_chars( text.data(), text.data() + text.size(), value );
  if ( error != std::errc{} || end != text.data() + text.size() || !std::isfinite( value ) ) return std::nullopt;

  return value;
}

// Writes a float in the shortest form that reads back exactly.
[[nodiscard]] std::string FormatValue( float value ) {
  auto       buffer = std::array<char, 32>{};
  const auto result = std::to_chars( buffer.data(), buffer.data() + buffer.size(), value );
  return std::string{ buffer.data(), result.ptr };
}

// Reads one binding, or returns why it is not one.
[[nodiscard]] std::expected<SavedBinding, std::string> ParseBinding( std::string_view token ) {
  const size_t           colon = token.find( ':' );
  const std::string_view name  = token.substr( 0, colon );
  if ( name.empty() ) return std::unexpected( "a binding is empty" );

  const std::optional<Control> control = FindControl( name );
  if ( !control ) return std::unexpected( std::format( "'{}' is not a key or mouse button", name ) );

  if ( colon == std::string_view::npos ) return SavedBinding{ .control = *control };

  const std::string_view suffix = token.substr( colon + 1 );
  if ( suffix == "pressed" ) return SavedBinding{ .control = *control, .kind = SavedBindingKind::Press };
  if ( suffix == "released" ) return SavedBinding{ .control = *control, .kind = SavedBindingKind::Release };
  if ( const std::optional<float> value = ParseValue( suffix ) ) return SavedBinding{ .control = *control, .kind = SavedBindingKind::Value, .value = *value };

  return std::unexpected( std::format( "'{}' is not a trigger or a value", suffix ) );
}

}

std::expected<std::vector<SavedBinding>, std::string> ParseSavedBindings( std::string_view text ) {
  auto bindings = std::vector<SavedBinding>{};
  if ( Trim( text ).empty() ) return bindings;

  while ( true ) {
    const size_t                                   comma   = text.find( ',' );
    const std::expected<SavedBinding, std::string> binding = ParseBinding( Trim( text.substr( 0, comma ) ) );
    if ( !binding ) return std::unexpected( binding.error() );
    bindings.push_back( *binding );

    if ( comma == std::string_view::npos ) return bindings;
    text.remove_prefix( comma + 1 );
  }
}

std::string FormatSavedBindings( std::span<const SavedBinding> bindings ) {
  auto text = std::string{};
  for ( const SavedBinding & binding : bindings ) {
    if ( !text.empty() ) text += ", ";
    text += ControlName( binding.control );
    if ( binding.kind == SavedBindingKind::Release )
      text += ":released";
    else if ( binding.kind == SavedBindingKind::Value )
      text += ":" + FormatValue( binding.value );
  }
  return text;
}

std::vector<SavedBinding> ToSavedBindings( std::span<const ActionBinding> bindings ) {
  auto saved = std::vector<SavedBinding>{};
  for ( const ActionBinding & binding : bindings )
    saved.push_back( SavedBinding{ .control = binding.control, .kind = binding.trigger == Trigger::Released ? SavedBindingKind::Release : SavedBindingKind::Press } );
  return saved;
}

std::vector<SavedBinding> ToSavedBindings( std::span<const StateBinding> bindings ) {
  auto saved = std::vector<SavedBinding>{};
  for ( const StateBinding & binding : bindings )
    saved.push_back( SavedBinding{ .control = binding.control, .kind = SavedBindingKind::Value, .value = binding.value } );
  return saved;
}

}
