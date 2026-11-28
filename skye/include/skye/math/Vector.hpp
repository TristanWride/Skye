#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace skye {

// Fixed-size vector of N components of type T, stored contiguously in a std::array so data() can be handed to
// BLAS-style routines that walk the components as an array. Lives in namespace skye, like the rest of the engine, until
// the maths library needs a namespace of its own.
// An aggregate and trivially copyable (for trivially copyable T), so it can travel in event payloads. Brace elision
// gives positional construction: Vec2{ 1.0f, 2.0f }. Omitted components are value-initialised.
template <class T, size_t N>
struct Vector {
  using value_type = T;
  using size_type  = size_t;

  std::array<T, N> components{};

  // Returns the number of components.
  [[nodiscard]] static constexpr size_type size() noexcept { return N; }

  // Returns a pointer to the first of the size() contiguous components, const on a const vector.
  template <class Self>
  [[nodiscard]] constexpr auto * data( this Self & self ) noexcept {
    return self.components.data();
  }

  // Returns the component at index, which must be less than size(). Const on a const vector, an rvalue on an rvalue.
  template <class Self>
  [[nodiscard]] constexpr auto && operator[]( this Self && self, size_type index ) {
    return std::forward_like<Self>( self.components[index] );
  }

  // Returns the first component, const on a const vector, an rvalue on an rvalue.
  template <class Self>
    requires( N > 0 )
  [[nodiscard]] constexpr auto && x( this Self && self ) noexcept {
    return std::forward_like<Self>( self.components[0] );
  }

  // Returns the second component, const on a const vector, an rvalue on an rvalue.
  template <class Self>
    requires( N > 1 )
  [[nodiscard]] constexpr auto && y( this Self && self ) noexcept {
    return std::forward_like<Self>( self.components[1] );
  }

  // Returns the third component, const on a const vector, an rvalue on an rvalue.
  template <class Self>
    requires( N > 2 )
  [[nodiscard]] constexpr auto && z( this Self && self ) noexcept {
    return std::forward_like<Self>( self.components[2] );
  }

  // Returns the fourth component, const on a const vector, an rvalue on an rvalue.
  template <class Self>
    requires( N > 3 )
  [[nodiscard]] constexpr auto && w( this Self && self ) noexcept {
    return std::forward_like<Self>( self.components[3] );
  }

  // Compares every component exactly.
  [[nodiscard]] friend constexpr bool operator==( const Vector &, const Vector & ) noexcept = default;
};

using Vec2  = Vector<float, 2>;
using Vec3  = Vector<float, 3>;
using Vec4  = Vector<float, 4>;
using IVec2 = Vector<int32_t, 2>;

}
