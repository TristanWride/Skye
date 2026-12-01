#pragma once

#include "skye/MenuText.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace skye {

/// An option's index in its Options' descriptors, given out when the option is described. Code that changes or reads
/// options at runtime uses IDs; string keys are only for settings files and debugging.
using OptionID = uint32_t;

/// A choice option's value: the index of the chosen entry in its ChoiceDomain's choices.
struct OptionChoice {
  uint32_t index{ 0 };

  /// Compares every field.
  friend bool operator==( const OptionChoice &, const OptionChoice & ) = default;
};

/// An option's value, of one of the four option types. Small and plain, so it is kept apart from the names.
using OptionValue = std::variant<bool, int64_t, double, OptionChoice>;

/// The values a bool option takes: true and false.
struct BoolDomain {
  /// Compares every field.
  friend bool operator==( const BoolDomain &, const BoolDomain & ) = default;
};

/// The values an integer option takes: min to max, both included.
struct IntDomain {
  int64_t min{ 0 };
  int64_t max{ 0 };

  /// Compares every field.
  friend bool operator==( const IntDomain &, const IntDomain & ) = default;
};

/// The values a floating-point option takes: min to max, both included, both finite.
struct FloatDomain {
  double min{ 0 };
  double max{ 0 };

  /// Compares every field.
  friend bool operator==( const FloatDomain &, const FloatDomain & ) = default;
};

/// The values a choice option takes: one of the named choices, each saved by its key and shown by its label (not split
/// into subsections). Only choices that work here are listed, so a menu never offers one that does not.
struct ChoiceDomain {
  std::vector<MenuText> choices;

  /// Compares every field.
  friend bool operator==( const ChoiceDomain &, const ChoiceDomain & ) = default;
};

/// Which values an option takes; its alternative is the option's type, in OptionValue's order.
using OptionDomain = std::variant<BoolDomain, IntDomain, FloatDomain, ChoiceDomain>;

/// The option types, in OptionValue's and OptionDomain's order.
enum class OptionType : uint8_t {
  Bool,
  Int,
  Float,
  Choice,
};

/// Everything a menu needs to show an option and a settings file to save it: its names (see MenuText for the key and
/// dotted label conventions), the values it takes and its default. Cold data, apart from the values.
struct OptionDescriptor {
  MenuText     text;
  OptionDomain domain;
  OptionValue  defaultValue;

  /// Compares every field.
  friend bool operator==( const OptionDescriptor &, const OptionDescriptor & ) = default;
};

/// Returns the type of the values the domain takes.
[[nodiscard]] OptionType TypeOf( const OptionDomain & domain ) noexcept;

/// Returns the value's type.
[[nodiscard]] OptionType TypeOf( const OptionValue & value ) noexcept;

/// Returns whether the option can take the value: of its type and in its domain.
[[nodiscard]] bool IsValidValue( const OptionDescriptor & descriptor, const OptionValue & value ) noexcept;

/// Fails unless the descriptor is usable: valid names (see ValidateMenuText()), a domain with min no more than max and
/// finite float bounds, at least one choice and no repeated choice keys, and a valid default.
void ValidateDescriptor( const OptionDescriptor & descriptor );

/// Returns the value as settings files save it: "true" or "false"; integers in decimal; floats in the shortest form
/// that reads back exactly, such as "1.5" or "1e-07"; choices by their key. Never depends on the locale. Fails if the
/// value is invalid for the option.
[[nodiscard]] std::string FormatOptionValue( const OptionDescriptor & descriptor, const OptionValue & value );

/// Reads a value as FormatOptionValue() writes it, or returns nothing unless the whole text spells a valid value of the
/// option. Bools are exactly "true" or "false" and choices exactly a key; floats also read in other decimal forms
/// ("2", "2.50"). Never depends on the locale.
[[nodiscard]] std::optional<OptionValue> ParseOptionValue( const OptionDescriptor & descriptor, std::string_view text );

/// A set of options described as data, so one generic menu or settings file can handle every implementation: the
/// interface each graphics backend implements for the options it supports on this device (and later other systems).
///
/// The descriptors are fixed for the options' lifetime; each option's ID is its index in them. Values are read and
/// changed by ID. When a change takes effect is up to the implementation (a render system may wait for the end of a frame),
/// but Get() returns the new value at once.
class Options {
public:
  virtual ~Options() = default;

  /// Returns every option's descriptor, by ID.
  [[nodiscard]] virtual std::span<const OptionDescriptor> Descriptors() const = 0;

  /// Returns the option's value. Fails if no option has the ID.
  [[nodiscard]] virtual OptionValue Get( OptionID option ) const = 0;

  /// Sets the option's value. Fails if no option has the ID or the value is invalid for it (see IsValidValue()).
  virtual void Set( OptionID option, const OptionValue & value ) = 0;
};

/// Returns the ID of the option with the key, or nothing if there is none. Searches every descriptor, so it is meant
/// for loading and saving settings and for debugging, not for code that runs every frame.
[[nodiscard]] std::optional<OptionID> FindOption( const Options & options, std::string_view key );

/// Sets every option to its default.
void ResetOptions( Options & options );

/// The descriptors and values of a set of options, for Options implementations to build on: descriptors and their
/// names in one array, used only by menus and settings files, and values in another, by ID.
class OptionSet {
private:
  std::vector<OptionDescriptor> descriptors_;
  std::vector<OptionValue>      values_;

public:
  /// Starts with no options.
  explicit OptionSet() = default;

  /// Holds the options, each set to its default, with IDs in the order given. Fails if a descriptor is invalid (see
  /// ValidateDescriptor()) or a key repeats.
  explicit OptionSet( std::vector<OptionDescriptor> descriptors );

  /// Returns every option's descriptor, by ID.
  [[nodiscard]] std::span<const OptionDescriptor> Descriptors() const noexcept;

  /// Returns the option's descriptor. Fails if no option has the ID.
  [[nodiscard]] const OptionDescriptor & Descriptor( OptionID option ) const;

  /// Returns the option's value. Fails if no option has the ID.
  [[nodiscard]] const OptionValue & Get( OptionID option ) const;

  /// Sets the option's value and returns whether it changed. Fails if no option has the ID or the value is invalid.
  bool Set( OptionID option, const OptionValue & value );

private:
  /// Fails if no option has the ID.
  void RequireOption( OptionID option ) const;
};

}
