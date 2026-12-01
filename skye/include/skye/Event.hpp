#pragma once

#include "skye/Util.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>
#include <type_traits>
#include <vector>

namespace skye {

/// Receives events of type T, queued with EventSystem::Queue(). A class may implement several `EventListener<T>` for
/// different T.
template <class T>
class EventListener {
public:
  virtual ~EventListener() = default;

  /// Called by EventSystem::ProcessEvents() for each event of type T. The reference is valid only during the call.
  virtual void OnEvent( const T & event ) = 0;
};

/// A typed event queue. Events are small plain structs, queued with Queue() and delivered by ProcessEvents() to every
/// `EventListener<T>` subscribed to that exact type.
///
/// - Events must be trivially copyable: they are copied byte-wise into one buffer. Refer to entities by EntityID,
///   never by pointer. A listener that must know an entity was destroyed hears it through a release callback or an
///   event, not by testing the ID.
/// - ProcessEvents() delivers events in the order they were queued, across all types. Events queued from inside
///   OnEvent are delivered in the same call, after everything queued before them.
/// - Listeners of one type are called in subscription order. Correct code should not rely on it.
/// - EventSystem never owns its listeners. A listener must unsubscribe before it is destroyed, and the EventSystem must
///   outlive every subscribed listener: create it first and destroy it last (as class members, declare it before the
///   systems that listen to it).
/// - Single-threaded by design, with no locks: use it from one thread. Every function except ProcessEvents() may be
///   called from inside OnEvent.
///
/// The intended pattern: a system takes the EventSystem by reference, subscribes in its constructor and unsubscribes
/// in its destructor.
///
/// ```cpp
/// struct DamageEvent {
///   EntityID target;
///   int      amount;
/// };
///
/// class HealthSystem : public EventListener<DamageEvent> {
/// private:
///   EventSystem & events_;
///
/// public:
///   explicit HealthSystem( EventSystem & events )
///     : events_{ events } {
///     events_.Subscribe<DamageEvent>( *this );
///   }
///
///   ~HealthSystem() override { events_.Unsubscribe<DamageEvent>( *this ); }
///
///   void OnEvent( const DamageEvent & event ) override { ... }
/// };
/// ```
class EventSystem {
public:
  using size_type   = uint64_t;
  using EventTypeID = uint32_t;

  /// Strictest event alignment: what the buffer's heap storage guarantees.
  static constexpr size_t MAX_EVENT_ALIGNMENT = __STDCPP_DEFAULT_NEW_ALIGNMENT__;
  /// Default limit on events delivered by one ProcessEvents() call.
  static constexpr size_type DEFAULT_MAX_EVENTS_PER_PASS = 1'000'000;

private:
  /// Delivers one record's payload to every listener of its type. One instantiation per event type.
  using DeliverFunction = void ( * )( EventSystem & events, const std::byte * payload );

  /// Precedes every event in the buffer.
  struct RecordHeader {
    DeliverFunction deliver;
    uint32_t        recordSize; ///< Bytes from this header to the next one.
  };

  /// Headers and payloads all start on MAX_EVENT_ALIGNMENT boundaries, so a payload always starts this far past its header.
  static constexpr size_t HEADER_SIZE = ( sizeof( RecordHeader ) + MAX_EVENT_ALIGNMENT - 1 ) / MAX_EVENT_ALIGNMENT * MAX_EVENT_ALIGNMENT;

private:
  std::vector<std::byte>           buffer_{};
  std::vector<std::vector<void *>> listeners_{}; ///< Indexed by EventTypeID. Each points to an `EventListener<T>`; null once unsubscribed during a pass.
  size_type                        maxEventsPerPass_{ DEFAULT_MAX_EVENTS_PER_PASS };
  bool                             processing_{ false };
  bool                             needsCompaction_{ false };

public:
  explicit EventSystem() = default;

  /// Not copyable or movable: listeners unsubscribe from the EventSystem they subscribed to, so a copy would keep
  /// pointers to listeners that may already be gone.
  EventSystem( const EventSystem & )             = delete;
  EventSystem & operator=( const EventSystem & ) = delete;

  /// Subscribes a listener to events of type T. Fails if it is already subscribed to T.
  template <class T>
  void Subscribe( EventListener<T> & listener );

  /// Unsubscribes a listener from events of type T. It is never called again for T, even for the event currently being
  /// delivered. Does nothing if it is not subscribed.
  template <class T>
  void Unsubscribe( EventListener<T> & listener );

  /// Queues an event for every listener of T, delivered by the next ProcessEvents() call (or the current one).
  template <class T>
  void Queue( const T & event );

  /// Delivers every queued event, including those queued meanwhile, in queue order. A listener subscribed from inside
  /// OnEvent receives events from the next one onwards. Fails if called from inside OnEvent, or once more than
  /// MaxEventsPerPass() events are delivered; then (or if a listener throws) the remaining events are dropped.
  void ProcessEvents();

  /// Sets how many events one ProcessEvents() call may deliver before failing, to catch listeners queueing each other
  /// forever.
  void SetMaxEventsPerPass( size_type maxEventsPerPass ) noexcept;

  /// Returns how many events one ProcessEvents() call may deliver before failing.
  [[nodiscard]] size_type MaxEventsPerPass() const noexcept;

  /// Returns the queue buffer's capacity in bytes. It only grows, so a steady event load stops allocating.
  [[nodiscard]] size_t QueueCapacity() const noexcept;

private:
  /// Returns the next unused event type ID. Defined in Event.cpp, so every T gets one ID however many EventSystems exist.
  [[nodiscard]] static EventTypeID NextTypeID() noexcept;

  /// Returns T's event type ID, assigned on first use. Stable within one run only.
  template <class T>
  [[nodiscard]] static EventTypeID TypeID() noexcept;

  /// Calls OnEvent on every `EventListener<T>` that was subscribed when delivery of this event started.
  template <class T>
  static void Deliver( EventSystem & events, const std::byte * payload );

  /// Removes listeners unsubscribed during the pass, and empties the buffer without freeing it.
  void EndPass() noexcept;
};

template <class T>
void EventSystem::Subscribe( EventListener<T> & listener ) {
  const EventTypeID typeID = TypeID<T>();
  if ( typeID >= listeners_.size() ) listeners_.resize( typeID + 1 );

  std::vector<void *> & listeners = listeners_[typeID];
  for ( const void * subscribed : listeners )
    if ( subscribed == &listener ) util::Fail( "Listener is already subscribed to event type {}.", typeID );

  listeners.push_back( &listener );
}

template <class T>
void EventSystem::Unsubscribe( EventListener<T> & listener ) {
  const EventTypeID typeID = TypeID<T>();
  if ( typeID >= listeners_.size() ) return;

  std::vector<void *> & listeners = listeners_[typeID];
  for ( size_t i = 0; i < listeners.size(); ++i ) {
    if ( listeners[i] != &listener ) continue;

    // During a pass the delivery loop relies on indices staying put: null the entry and compact once the pass ends.
    if ( processing_ ) {
      listeners[i]     = nullptr;
      needsCompaction_ = true;
    } else {
      listeners.erase( listeners.begin() + static_cast<ptrdiff_t>( i ) );
    }
    return;
  }
}

template <class T>
void EventSystem::Queue( const T & event ) {
  static_assert( std::is_trivially_copyable_v<T>, "Events must be trivially copyable." );
  static_assert( alignof( T ) <= MAX_EVENT_ALIGNMENT, "Event alignment exceeds EventSystem::MAX_EVENT_ALIGNMENT." );

  // Rounding the payload up keeps the next header aligned.
  constexpr size_t PAYLOAD_SPAN = ( sizeof( T ) + MAX_EVENT_ALIGNMENT - 1 ) / MAX_EVENT_ALIGNMENT * MAX_EVENT_ALIGNMENT;
  static_assert( HEADER_SIZE + PAYLOAD_SPAN <= UINT32_MAX, "Event is too large." );
  const auto header = RecordHeader{ &Deliver<T>, static_cast<uint32_t>( HEADER_SIZE + PAYLOAD_SPAN ) };

  const size_t offset = buffer_.size();
  buffer_.resize( offset + header.recordSize );
  std::memcpy( buffer_.data() + offset, &header, sizeof( header ) );
  std::memcpy( buffer_.data() + offset + HEADER_SIZE, &event, sizeof( T ) );
}

template <class T>
EventSystem::EventTypeID EventSystem::TypeID() noexcept {
  static const EventTypeID typeID = NextTypeID();
  return typeID;
}

template <class T>
void EventSystem::Deliver( EventSystem & events, const std::byte * payload ) {
  // Copy before calling anyone: a listener that queues may reallocate the buffer under payload. memcpy implicitly
  // creates the T in storage.
  alignas( T ) std::byte storage[sizeof( T )];
  std::memcpy( storage, payload, sizeof( T ) );
  const T & event = *std::launder( reinterpret_cast<const T *>( storage ) );

  const EventTypeID typeID = TypeID<T>();
  if ( typeID >= events.listeners_.size() ) return;

  // Index afresh every step, as OnEvent may subscribe and reallocate listeners_. Stopping at the current count leaves
  // listeners subscribed meanwhile for the next event.
  const size_t count = events.listeners_[typeID].size();
  for ( size_t i = 0; i < count; ++i ) {
    void * const listener = events.listeners_[typeID][i];
    if ( listener ) static_cast<EventListener<T> *>( listener )->OnEvent( event );
  }
}

}
