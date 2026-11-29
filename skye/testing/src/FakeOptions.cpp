#include "skye/testing/FakeOptions.hpp"

#include <tuple>

namespace skye::testing {

FakeOptions::FakeOptions( std::span<const OptionDescriptor> descriptors ) {
  for ( const OptionDescriptor & descriptor : descriptors )
    std::ignore = set_.Add( descriptor );
}

std::span<const OptionDescriptor> FakeOptions::Descriptors() const {
  return set_.Descriptors();
}

OptionValue FakeOptions::Get( OptionID option ) const {
  return set_.Get( option );
}

void FakeOptions::Set( OptionID option, const OptionValue & value ) {
  std::ignore = set_.Set( option, value );
  ++setCount_;
}

size_t FakeOptions::SetCount() const noexcept {
  return setCount_;
}

}
