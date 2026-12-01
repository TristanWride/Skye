#pragma once

#include "skye/Options.hpp"

#include <cstddef>
#include <span>
#include <vector>

namespace skye::testing {

/// Options that only hold their values, described by whatever descriptors a test gives, for tests of code that uses
/// options (such as LoadOptions() and options menus). Counts Set() calls, so tests can see what was applied.
class FakeOptions final : public Options {
private:
  OptionSet set_;
  size_t    setCount_{ 0 };

public:
  /// Adds the options in order, so their IDs are their indices. Fails if a descriptor is invalid or a key repeats.
  explicit FakeOptions( std::span<const OptionDescriptor> descriptors );

  /// Returns every option's descriptor, by ID.
  [[nodiscard]] std::span<const OptionDescriptor> Descriptors() const override;

  /// Returns the option's value. Fails if no option has the ID.
  [[nodiscard]] OptionValue Get( OptionID option ) const override;

  /// Sets the option's value and counts the call. Fails if no option has the ID or the value is invalid.
  void Set( OptionID option, const OptionValue & value ) override;

  /// Returns how many Set() calls have succeeded.
  [[nodiscard]] size_t SetCount() const noexcept;
};

}
