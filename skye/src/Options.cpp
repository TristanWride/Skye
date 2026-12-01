#include "skye/Options.hpp"

#include "skye/Util.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <string>
#include <system_error>
#include <utility>

namespace skye {

namespace {

static_assert( std::variant_size_v<OptionValue> == std::variant_size_v<OptionDomain>, "Each option type has a value and a domain." );

constexpr std::string_view TRUE_TEXT  = "true";
constexpr std::string_view FALSE_TEXT = "false";

/// Room for the longest text a double takes in the shortest round-trip form.
constexpr size_t NUMBER_TEXT_CAPACITY = 32;

/// Reads the whole text as a number, or returns nothing.
template <class T>
[[nodiscard]] std::optional<T> ParseNumber( std::string_view text ) noexcept {
  auto         value  = T{};
  const char * last   = text.data() + text.size();
  const auto   result = std::from_chars( text.data(), last, value );
  if ( result.ec != std::errc{} || result.ptr != last ) return std::nullopt;

  return value;
}

/// Returns the number in the shortest text that reads back as it.
template <class T>
[[nodiscard]] std::string FormatNumber( T value ) {
  auto       buffer = std::array<char, NUMBER_TEXT_CAPACITY>{};
  const auto result = std::to_chars( buffer.data(), buffer.data() + buffer.size(), value );
  return std::string{ buffer.data(), result.ptr };
}

}

OptionType TypeOf( const OptionDomain & domain ) noexcept {
  return static_cast<OptionType>( domain.index() );
}

OptionType TypeOf( const OptionValue & value ) noexcept {
  return static_cast<OptionType>( value.index() );
}

bool IsValidValue( const OptionDescriptor & descriptor, const OptionValue & value ) noexcept {
  if ( TypeOf( descriptor.domain ) != TypeOf( value ) ) return false;

  switch ( TypeOf( value ) ) {
    case OptionType::Bool:
      return true;
    case OptionType::Int: {
      const auto & domain = std::get<IntDomain>( descriptor.domain );
      const auto   number = std::get<int64_t>( value );
      return number >= domain.min && number <= domain.max;
    }
    case OptionType::Float: {
      // Written so that NaN, which compares false, is invalid.
      const auto & domain = std::get<FloatDomain>( descriptor.domain );
      const auto   number = std::get<double>( value );
      return number >= domain.min && number <= domain.max;
    }
    case OptionType::Choice:
      return std::get<OptionChoice>( value ).index < std::get<ChoiceDomain>( descriptor.domain ).choices.size();
  }
  return false;
}

void ValidateDescriptor( const OptionDescriptor & descriptor ) {
  ValidateMenuText( descriptor.text );
  const std::string & key = descriptor.text.key;

  switch ( TypeOf( descriptor.domain ) ) {
    case OptionType::Bool:
      break;
    case OptionType::Int: {
      const auto & domain = std::get<IntDomain>( descriptor.domain );
      if ( domain.min > domain.max ) util::Fail( "Option '{}' has min {} above max {}.", key, domain.min, domain.max );
      break;
    }
    case OptionType::Float: {
      const auto & domain = std::get<FloatDomain>( descriptor.domain );
      if ( !std::isfinite( domain.min ) || !std::isfinite( domain.max ) || domain.min > domain.max )
        util::Fail( "Option '{}' needs finite bounds with min no more than max, not {} to {}.", key, domain.min, domain.max );
      break;
    }
    case OptionType::Choice: {
      const std::vector<MenuText> & choices = std::get<ChoiceDomain>( descriptor.domain ).choices;
      if ( choices.empty() ) util::Fail( "Option '{}' has no choices.", key );
      for ( auto choice = choices.begin(); choice != choices.end(); ++choice ) {
        ValidateMenuText( *choice, false );
        if ( std::ranges::find( choices.begin(), choice, choice->key, &MenuText::key ) != choice )
          util::Fail( "Option '{}' has the choice '{}' twice.", key, choice->key );
      }
      break;
    }
  }

  if ( !IsValidValue( descriptor, descriptor.defaultValue ) ) util::Fail( "Option '{}' has an invalid default.", key );
}

std::string FormatOptionValue( const OptionDescriptor & descriptor, const OptionValue & value ) {
  if ( !IsValidValue( descriptor, value ) ) util::Fail( "The value is invalid for option '{}'.", descriptor.text.key );

  switch ( TypeOf( value ) ) {
    case OptionType::Bool:
      return std::string{ std::get<bool>( value ) ? TRUE_TEXT : FALSE_TEXT };
    case OptionType::Int:
      return FormatNumber( std::get<int64_t>( value ) );
    case OptionType::Float:
      return FormatNumber( std::get<double>( value ) );
    case OptionType::Choice:
      return std::get<ChoiceDomain>( descriptor.domain ).choices[std::get<OptionChoice>( value ).index].key;
  }
  return {};
}

std::optional<OptionValue> ParseOptionValue( const OptionDescriptor & descriptor, std::string_view text ) {
  auto value = std::optional<OptionValue>{};
  switch ( TypeOf( descriptor.domain ) ) {
    case OptionType::Bool:
      if ( text == TRUE_TEXT ) value = true;
      if ( text == FALSE_TEXT ) value = false;
      break;
    case OptionType::Int:
      if ( const auto number = ParseNumber<int64_t>( text ) ) value = *number;
      break;
    case OptionType::Float:
      if ( const auto number = ParseNumber<double>( text ) ) value = *number;
      break;
    case OptionType::Choice: {
      const std::vector<MenuText> & choices = std::get<ChoiceDomain>( descriptor.domain ).choices;
      const auto                    found   = std::ranges::find( choices, text, &MenuText::key );
      if ( found != choices.end() ) value = OptionChoice{ static_cast<uint32_t>( found - choices.begin() ) };
      break;
    }
  }

  if ( !value || !IsValidValue( descriptor, *value ) ) return std::nullopt;
  return value;
}

std::optional<OptionID> FindOption( const Options & options, std::string_view key ) {
  const std::span<const OptionDescriptor> descriptors = options.Descriptors();
  const auto                              found       = std::ranges::find( descriptors, key, []( const OptionDescriptor & descriptor ) -> const std::string & { return descriptor.text.key; } );
  if ( found == descriptors.end() ) return std::nullopt;

  return static_cast<OptionID>( found - descriptors.begin() );
}

void ResetOptions( Options & options ) {
  const std::span<const OptionDescriptor> descriptors = options.Descriptors();
  for ( size_t option = 0; option < descriptors.size(); ++option )
    options.Set( static_cast<OptionID>( option ), descriptors[option].defaultValue );
}

OptionSet::OptionSet( std::vector<OptionDescriptor> descriptors )
  : descriptors_{ std::move( descriptors ) } {
  for ( auto descriptor = descriptors_.begin(); descriptor != descriptors_.end(); ++descriptor ) {
    ValidateDescriptor( *descriptor );
    if ( std::ranges::find( descriptors_.begin(), descriptor, descriptor->text.key, []( const OptionDescriptor & existing ) { return existing.text.key; } ) != descriptor )
      util::Fail( "An option with the key '{}' already exists.", descriptor->text.key );

    values_.push_back( descriptor->defaultValue );
  }
}

std::span<const OptionDescriptor> OptionSet::Descriptors() const noexcept {
  return descriptors_;
}

void OptionSet::RequireOption( OptionID option ) const {
  if ( option >= descriptors_.size() ) util::Fail( "There is no option {}: there are {}.", option, descriptors_.size() );
}

const OptionDescriptor & OptionSet::Descriptor( OptionID option ) const {
  RequireOption( option );
  return descriptors_[option];
}

const OptionValue & OptionSet::Get( OptionID option ) const {
  RequireOption( option );
  return values_[option];
}

bool OptionSet::Set( OptionID option, const OptionValue & value ) {
  const OptionDescriptor & descriptor = Descriptor( option );
  if ( !IsValidValue( descriptor, value ) ) util::Fail( "The value is invalid for option '{}'.", descriptor.text.key );

  if ( values_[option] == value ) return false;
  values_[option] = value;
  return true;
}

}
