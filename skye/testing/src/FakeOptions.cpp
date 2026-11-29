#include "skye/testing/FakeOptions.hpp"

namespace skye::testing {

FakeOptions::FakeOptions( std::span<const OptionDescriptor> descriptors )
  : set_{ std::vector<OptionDescriptor>( descriptors.begin(), descriptors.end() ) } {}

std::span<const OptionDescriptor> FakeOptions::Descriptors() const {
  return set_.Descriptors();
}

OptionValue FakeOptions::Get( OptionID option ) const {
  return set_.Get( option );
}

void FakeOptions::Set( OptionID option, const OptionValue & value ) {
  set_.Set( option, value );
  ++setCount_;
}

size_t FakeOptions::SetCount() const noexcept {
  return setCount_;
}

}
