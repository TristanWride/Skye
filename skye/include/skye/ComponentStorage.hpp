#pragma once

#include "skye/Component.hpp"
#include "skye/Entity.hpp"
#include "skye/EntityID.hpp"
#include "skye/Util.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <optional>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace skye {

/// Building block for systems: owns every T component and its ComponentID, and keeps the registry in step.
/// T can be any movable type. Components live in slots indexed by ComponentID index; a destroyed component's slot is
/// reused. Debug builds give the reused slot a new generation, which is how a stale ComponentID is caught; release
/// builds have no generations and cannot tell.
/// Registers T with the registry on construction, with a release callback that frees T's slot when an entity is
/// destroyed, and unregisters T on destruction (forgetting any remaining T components). So T can have only one
/// storage per registry at a time, and the registry must outlive the storage.
/// An optional release hook lets the owning system react when the registry releases a component (its entity was
/// destroyed), for example to unlink it from its own indices or to move resources out before the value is destroyed.
/// Neither copyable nor movable: the registry's callback points at this storage.
/// Not thread-safe.
template <class T>
class ComponentStorage {
public:
  using size_type = uint64_t;

  /// Called when the registry releases the entity's component, just before its value is destroyed. May modify or move
  /// from the value, but must not modify the registry or this storage.
  using ReleaseHook = std::function<void( EntityID, T & )>;

  static_assert( std::is_move_constructible_v<T>, "Components must be movable." );

private:
  struct Slot {
    EntityID         entity{ 0 };
    ComponentID      componentID{ 0 };
    std::optional<T> value;
  };

  using Slots = std::vector<Slot>;

public:
  /// Iterates over live components as `( EntityID, ComponentID, T & )` tuples, `const T &` for a const storage.
  template <bool IsConst>
  class BasicIterator {
  public:
    using Value            = std::conditional_t<IsConst, const T, T>;
    using value_type       = std::tuple<EntityID, ComponentID, Value &>;
    using reference        = value_type;
    using difference_type  = std::ptrdiff_t;
    using iterator_concept = std::forward_iterator_tag;

  private:
    using SlotsPointer = std::conditional_t<IsConst, const Slots *, Slots *>;

  private:
    SlotsPointer slots_{ nullptr };
    size_t       position_{ 0 };

  public:
    /// Iterator of no storage, as forward iterators require.
    explicit BasicIterator() = default;

    /// Starts at the first live slot at or after position.
    explicit BasicIterator( SlotsPointer slots, size_t position ) noexcept
      : slots_{ slots }
      , position_{ position } {
      SkipEmpty();
    }

    /// Returns `( EntityID, ComponentID, T & )` for the current component.
    [[nodiscard]] reference operator*() const noexcept {
      auto & slot = ( *slots_ )[position_];
      return reference{ slot.entity, slot.componentID, *slot.value };
    }

    /// Moves to the next live component.
    BasicIterator & operator++() noexcept {
      ++position_;
      SkipEmpty();
      return *this;
    }

    /// Moves to the next live component, returning the previous position.
    BasicIterator operator++( int ) noexcept {
      BasicIterator previous = *this;
      ++*this;
      return previous;
    }

    /// Returns whether two iterators of the same storage are at the same slot.
    [[nodiscard]] bool operator==( const BasicIterator & other ) const noexcept {
      return position_ == other.position_;
    }

  private:
    /// Advances to the next slot holding a component, or the end.
    void SkipEmpty() noexcept {
      if ( slots_ == nullptr ) return;

      while ( position_ < slots_->size() && !( *slots_ )[position_].value )
        ++position_;
    }
  };

  using iterator       = BasicIterator<false>;
  using const_iterator = BasicIterator<true>;

private:
  EntityRegistry &     registry_;
  ReleaseHook          onRelease_;
  ComponentIDAllocator componentIDs_;
  Slots                slots_;
  size_type            size_{ 0 };

public:
  /// Registers T with the registry. Fails if T is already registered there.
  explicit ComponentStorage( EntityRegistry & registry )
    : ComponentStorage{ registry, ReleaseHook{} } {}

  /// Registers T with the registry, calling onRelease (if not empty) whenever the registry releases a T component.
  /// Fails if T is already registered there.
  explicit ComponentStorage( EntityRegistry & registry, ReleaseHook onRelease )
    : registry_{ registry }
    , onRelease_{ std::move( onRelease ) } {
    registry_.RegisterComponentType<T>( [this]( EntityID entity, ComponentID componentID ) { ReleaseFromRegistry( entity, componentID ); } );
  }

  ComponentStorage( const ComponentStorage & )             = delete;
  ComponentStorage & operator=( const ComponentStorage & ) = delete;

  /// Unregisters T from the registry, which forgets any remaining T components without releasing them.
  ~ComponentStorage() {
    // Skipped if someone else already unregistered T, rather than failing in a destructor.
    if ( registry_.IsComponentTypeRegistered<T>() )
      registry_.UnregisterComponentType<T>();
  }

  /// Stores value as the entity's T component and returns its new ComponentID. Fails if the entity is not alive or
  /// already has a T, leaving the storage unchanged.
  ComponentID Create( EntityID entity, T value ) {
    const ComponentID componentID = componentIDs_.CreateID();
    util::ScopeGuard  rollback{ [this, componentID] { Release( componentID ); } };

    const size_t index = ComponentIDAllocator::IndexOf( componentID );
    if ( index >= slots_.size() )
      slots_.resize( index + 1 );

    Slot & slot      = slots_[index];
    slot.entity      = entity;
    slot.componentID = componentID;
    slot.value.emplace( std::move( value ) );
    ++size_;
    registry_.AddComponent<T>( entity, componentID );
    rollback.Dismiss();

    return componentID;
  }

  /// Destroys the entity's T component. Fails if the entity ID is stale or the entity has no T.
  void Destroy( EntityID entity ) {
    registry_.CheckID( entity );
    const std::optional<ComponentID> componentID = registry_.FindComponent<T>( entity );
    if ( !componentID )
      util::Fail( "Entity {:d} has no component to destroy.", entity );

    registry_.RemoveComponent<T>( entity );
    Release( *componentID );
  }

  /// Fails if the ComponentID is dead or stale. Does nothing in builds without generations (see ID_GENERATIONS). A
  /// debug check only: never branch on it or rely on it for behaviour.
  constexpr void CheckID( ComponentID componentID ) const {
    componentIDs_.CheckID( componentID );
  }

  /// Returns whether the ComponentID refers to a live component of this storage (false for stale IDs, in debug builds
  /// only: without generations a reused slot looks alive). Never decide behaviour with it.
  [[nodiscard]] bool IsAlive( ComponentID componentID ) const noexcept {
    return componentIDs_.IsAlive( componentID );
  }

  /// Returns the component with this ComponentID, as a const reference on a const storage. Fails if the ID is unknown
  /// or its component was destroyed; a stale ID whose slot was reused is detected in debug builds only.
  template <class Self>
  [[nodiscard]] auto & Get( this Self & self, ComponentID componentID ) {
    if ( !self.IsAlive( componentID ) )
      util::Fail( "Component ID {:d} is stale or unknown.", componentID );

    auto & slot = self.slots_[ComponentIDAllocator::IndexOf( componentID )];
    self.registry_.CheckID( slot.entity ); // Debug builds catch a component whose entity was destroyed without releasing it.
    return *slot.value;
  }

  /// Returns the entity's T component, as a const reference on a const storage. Fails if the entity has no T, or (in
  /// debug builds only) the entity ID is stale.
  template <class Self>
  [[nodiscard]] auto & GetForEntity( this Self & self, EntityID entity ) {
    self.registry_.CheckID( entity );
    const std::optional<ComponentID> componentID = self.registry_.template FindComponent<T>( entity );
    if ( !componentID )
      util::Fail( "Entity {:d} has no component of this type.", entity );

    return self.Get( *componentID );
  }

  /// Returns the number of live components.
  [[nodiscard]] size_type Size() const noexcept {
    return size_;
  }

  /// Iterates over live components as `( EntityID, ComponentID, T & )`, in slot order. Returns a const_iterator, giving
  /// `const T &`, on a const storage.
  template <class Self>
  [[nodiscard]] auto begin( this Self & self ) noexcept {
    return BasicIterator<std::is_const_v<Self>>{ &self.slots_, 0 };
  }

  /// End of the iteration started by begin(). Returns a const_iterator on a const storage.
  template <class Self>
  [[nodiscard]] auto end( this Self & self ) noexcept {
    return BasicIterator<std::is_const_v<Self>>{ &self.slots_, self.slots_.size() };
  }

private:
  /// Runs the release hook, then destroys the component. Fails if the ID is stale (in debug builds) or unknown.
  void ReleaseFromRegistry( EntityID entity, ComponentID componentID ) {
    // The registry holds this ID, so it must be live: a stale one is a bug, not something to skip.
    CheckID( componentID );
    if ( onRelease_ ) {
      Slot & slot = slots_[ComponentIDAllocator::IndexOf( componentID )];
      if ( slot.value ) onRelease_( entity, *slot.value );
    }

    Release( componentID );
  }

  /// Destroys the component's value, if any, and frees its ComponentID. Leaves the registry alone. Fails if the ID is
  /// stale or unknown.
  void Release( ComponentID componentID ) {
    if ( !IsAlive( componentID ) )
      util::Fail( "Component ID {:d} is stale or unknown and cannot be released.", componentID );

    const size_t index = ComponentIDAllocator::IndexOf( componentID );
    if ( index < slots_.size() && slots_[index].value ) {
      slots_[index].value.reset();
      --size_;
    }

    componentIDs_.DestroyID( componentID );
  }
};

}
