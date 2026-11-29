#include "skye/Entity.hpp"
#include "skye/IDConfig.hpp"
#include "skye/Util.hpp"
#include "skye/testing/ExpectFailure.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <vector>

TEST( EntityRegistryTest, CanCreateEntity ) {
  auto registry = skye::EntityRegistry{};
  EXPECT_EQ( registry.CreateEntity(), 0 );
  EXPECT_EQ( registry.CreateEntity(), 1 );
}

TEST( EntityRegistryTest, DestroyedIDIsReusedFirst ) {
  auto                 registry = skye::EntityRegistry{};
  const skye::EntityID first    = registry.CreateEntity();
  const skye::EntityID second   = registry.CreateEntity();
  const skye::EntityID third    = registry.CreateEntity();
  EXPECT_EQ( first, 0 );
  EXPECT_EQ( third, 2 );

  registry.DestroyEntity( second );
  const skye::EntityID recycled = registry.CreateEntity();
  EXPECT_EQ( skye::EntityRegistry::IndexOf( recycled ), skye::EntityRegistry::IndexOf( second ) );
  if constexpr ( skye::ID_GENERATIONS ) {
    EXPECT_NE( recycled, second );
    EXPECT_EQ( skye::EntityRegistry::GenerationOf( recycled ), skye::EntityRegistry::GenerationOf( second ) + 1 );
  } else {
    EXPECT_EQ( recycled, second );
  }
  EXPECT_EQ( registry.CreateEntity(), 3 );
}

TEST( EntityRegistryTest, DestroyingInactiveEntityFails ) {
  auto registry = skye::EntityRegistry{};
  EXPECT_THROW( registry.DestroyEntity( 0 ), skye::util::Failure );

  const skye::EntityID id = registry.CreateEntity();
  registry.DestroyEntity( id );
  EXPECT_THROW( registry.DestroyEntity( id ), skye::util::Failure );
}

TEST( EntityRegistryTest, DestroyingOutOfRangeIDFails ) {
  auto registry = skye::EntityRegistry{};
  EXPECT_THROW( registry.DestroyEntity( skye::EntityRegistry::MAX_ENTITIES - 1 ), skye::util::Failure );
}

TEST( EntityRegistryTest, CreatingPastLimitFails ) {
  auto registry = skye::EntityRegistry{};
  auto created  = std::vector<skye::EntityID>( skye::EntityRegistry::MAX_ENTITIES );
  std::ranges::generate( created, [&] { return registry.CreateEntity(); } );
  EXPECT_EQ( created.size(), skye::EntityRegistry::MAX_ENTITIES );

  EXPECT_FAILURE( registry.CreateEntity() );
}

TEST( EntityRegistryTest, IsAliveTracksLifetime ) {
  auto registry = skye::EntityRegistry{};
  EXPECT_FALSE( registry.IsAlive( 0 ) );

  const skye::EntityID id = registry.CreateEntity();
  EXPECT_TRUE( registry.IsAlive( id ) );

  registry.DestroyEntity( id );
  EXPECT_FALSE( registry.IsAlive( id ) );
}

TEST( EntityRegistryTest, StaleIDIsNotAliveAfterIndexReuse ) {
  if constexpr ( !skye::ID_GENERATIONS )
    GTEST_SKIP() << "Stale IDs are only detected when ID generations are enabled.";

  auto                 registry = skye::EntityRegistry{};
  const skye::EntityID stale    = registry.CreateEntity();
  registry.DestroyEntity( stale );
  const skye::EntityID fresh = registry.CreateEntity();

  EXPECT_EQ( skye::EntityRegistry::IndexOf( fresh ), skye::EntityRegistry::IndexOf( stale ) );
  EXPECT_TRUE( registry.IsAlive( fresh ) );
  EXPECT_FALSE( registry.IsAlive( stale ) );
}

TEST( EntityRegistryTest, DestroyingStaleIDFails ) {
  if constexpr ( !skye::ID_GENERATIONS )
    GTEST_SKIP() << "Stale IDs are only detected when ID generations are enabled.";

  auto                 registry = skye::EntityRegistry{};
  const skye::EntityID stale    = registry.CreateEntity();
  registry.DestroyEntity( stale );
  const skye::EntityID fresh = registry.CreateEntity();

  EXPECT_THROW( registry.DestroyEntity( stale ), skye::util::Failure );
  EXPECT_TRUE( registry.IsAlive( fresh ) );
}

TEST( EntityRegistryTest, CheckIDFailsForDeadAndStaleEntities ) {
  if constexpr ( !skye::ID_GENERATIONS )
    GTEST_SKIP() << "Stale IDs are only detected when ID generations are enabled.";

  auto                 registry = skye::EntityRegistry{};
  const skye::EntityID stale    = registry.CreateEntity();
  EXPECT_NO_THROW( registry.CheckID( stale ) );
  EXPECT_THROW( registry.CheckID( 5 ), skye::util::Failure ); // Never created.

  registry.DestroyEntity( stale );
  EXPECT_THROW( registry.CheckID( stale ), skye::util::Failure );

  const skye::EntityID fresh = registry.CreateEntity();
  ASSERT_EQ( skye::EntityRegistry::IndexOf( fresh ), skye::EntityRegistry::IndexOf( stale ) );
  EXPECT_NO_THROW( registry.CheckID( fresh ) );
  EXPECT_THROW( registry.CheckID( stale ), skye::util::Failure );
}
