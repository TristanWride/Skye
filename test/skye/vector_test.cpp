#include "skye/math/Vector.hpp"

#include <gtest/gtest.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace {

// True if v.z() compiles, so the accessor constraints can be checked.
template <class V>
constexpr bool HAS_Z = requires( V v ) { v.z(); };

}

static_assert( sizeof( skye::Vec2 ) == 2 * sizeof( float ) );
static_assert( sizeof( skye::IVec2 ) == 2 * sizeof( int32_t ) );
static_assert( sizeof( skye::Vec4 ) == 4 * sizeof( float ) );
static_assert( std::is_trivially_copyable_v<skye::Vec2> );
static_assert( std::is_trivially_copyable_v<skye::IVec2> );
static_assert( std::is_standard_layout_v<skye::Vec2> );
static_assert( std::is_standard_layout_v<skye::IVec2> );
static_assert( std::is_aggregate_v<skye::Vec2> );
static_assert( std::is_aggregate_v<skye::IVec2> );
static_assert( skye::Vec2::size() == 2 );
static_assert( skye::Vec3::size() == 3 );

// Accessors follow the vector's constness and value category.
static_assert( std::same_as<decltype( std::declval<skye::Vec2 &>().x() ), float &> );
static_assert( std::same_as<decltype( std::declval<const skye::Vec2 &>().x() ), const float &> );
static_assert( std::same_as<decltype( std::declval<skye::Vec2>().y() ), float &&> );
static_assert( std::same_as<decltype( std::declval<skye::Vec2 &>()[1] ), float &> );
static_assert( std::same_as<decltype( std::declval<const skye::Vec2 &>()[1] ), const float &> );
static_assert( std::same_as<decltype( std::declval<skye::Vec2 &>().data() ), float *> );
static_assert( std::same_as<decltype( std::declval<const skye::Vec2 &>().data() ), const float *> );

// Accessors past the last component do not exist.
static_assert( !HAS_Z<skye::Vec2> );
static_assert( HAS_Z<skye::Vec3> );

// Usable in constant expressions.
static_assert( skye::IVec2{ 3, 4 }.y() == 4 );
static_assert( skye::Vec2{ 1.0f, 2.0f } == skye::Vec2{ 1.0f, 2.0f } );

TEST( VectorTest, DefaultsToZero ) {
  const auto v = skye::Vec2{};
  EXPECT_EQ( v.x(), 0.0f );
  EXPECT_EQ( v.y(), 0.0f );

  const auto partial = skye::IVec2{ 7 };
  EXPECT_EQ( partial.x(), 7 );
  EXPECT_EQ( partial.y(), 0 );
}

TEST( VectorTest, ConstructsPositionally ) {
  const auto v = skye::Vec4{ 1.0f, 2.0f, 3.0f, 4.0f };
  EXPECT_EQ( v.x(), 1.0f );
  EXPECT_EQ( v.y(), 2.0f );
  EXPECT_EQ( v.z(), 3.0f );
  EXPECT_EQ( v.w(), 4.0f );
}

TEST( VectorTest, IndexingMatchesNamedAccessors ) {
  const auto v = skye::Vec3{ 1.0f, 2.0f, 3.0f };
  EXPECT_EQ( v[0], v.x() );
  EXPECT_EQ( v[1], v.y() );
  EXPECT_EQ( v[2], v.z() );
}

TEST( VectorTest, AccessorsWriteThrough ) {
  auto v = skye::IVec2{};
  v.x()  = 5;
  v[1]   = 6;
  EXPECT_EQ( v, ( skye::IVec2{ 5, 6 } ) );
}

TEST( VectorTest, DataIsContiguous ) {
  auto    v   = skye::Vec3{ 1.0f, 2.0f, 3.0f };
  float * raw = v.data();
  for ( size_t i = 0; i < v.size(); ++i )
    EXPECT_EQ( raw[i], v[i] );

  raw[2] = 9.0f;
  EXPECT_EQ( v.z(), 9.0f );
  EXPECT_EQ( &v.x(), raw );
  EXPECT_EQ( &v.y(), raw + 1 );
}

TEST( VectorTest, ComparesEveryComponent ) {
  EXPECT_EQ( ( skye::IVec2{ 1, 2 } ), ( skye::IVec2{ 1, 2 } ) );
  EXPECT_NE( ( skye::IVec2{ 1, 2 } ), ( skye::IVec2{ 1, 3 } ) );
  EXPECT_NE( ( skye::IVec2{ 1, 2 } ), ( skye::IVec2{ 0, 2 } ) );
}
