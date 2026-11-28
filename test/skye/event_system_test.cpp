#include "skye/Event.hpp"
#include "skye/Util.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace {

using skye::EventListener;
using skye::EventSystem;

struct Ping {
  int value;
};

struct Pong {
  int value;
};

struct alignas( 16 ) Aligned {
  double   x;
  double   y;
  uint32_t tag;
  uint32_t padding[3]; // Explicit, so the alignas adds no padding (MSVC warns about that).
};

struct Large {
  uint8_t bytes[200];
};

// Records every event of one type; optionally runs a callback from inside OnEvent.
template <class T>
class Recorder : public EventListener<T> {
public:
  std::vector<T>                   received;
  std::function<void( const T & )> onEvent;

public:
  void OnEvent( const T & event ) override {
    received.push_back( event );
    if ( onEvent ) onEvent( event );
  }
};

// Listens to two types, logging both into one sequence.
class PingPongListener : public EventListener<Ping>, public EventListener<Pong> {
public:
  std::vector<std::string> log;

public:
  void OnEvent( const Ping & event ) override { log.push_back( "ping " + std::to_string( event.value ) ); }

  void OnEvent( const Pong & event ) override { log.push_back( "pong " + std::to_string( event.value ) ); }
};

// The intended pattern: subscribes in its constructor, unsubscribes in its destructor.
class ScopedPingSystem : public EventListener<Ping> {
private:
  EventSystem & events_;

public:
  std::vector<int> received;

public:
  explicit ScopedPingSystem( EventSystem & events )
    : events_{ events } {
    events_.Subscribe<Ping>( *this );
  }

  ~ScopedPingSystem() override { events_.Unsubscribe<Ping>( *this ); }

  ScopedPingSystem( const ScopedPingSystem & )             = delete;
  ScopedPingSystem & operator=( const ScopedPingSystem & ) = delete;

  void OnEvent( const Ping & event ) override { received.push_back( event.value ); }
};

std::vector<int> Values( const std::vector<Ping> & events ) {
  auto values = std::vector<int>{};
  for ( const Ping & event : events )
    values.push_back( event.value );
  return values;
}

}

TEST( EventSystemTest, DeliversInCreationOrderAcrossTypes ) {
  auto events   = EventSystem{};
  auto listener = PingPongListener{};
  events.Subscribe<Ping>( listener );
  events.Subscribe<Pong>( listener );

  events.Queue( Ping{ 1 } );
  events.Queue( Pong{ 2 } );
  events.Queue( Ping{ 3 } );
  events.Queue( Pong{ 4 } );
  events.ProcessEvents();

  EXPECT_EQ( listener.log, ( std::vector<std::string>{ "ping 1", "pong 2", "ping 3", "pong 4" } ) );
}

TEST( EventSystemTest, PayloadsArriveIntact ) {
  auto events  = EventSystem{};
  auto aligned = Recorder<Aligned>{};
  auto large   = Recorder<Large>{};
  auto ping    = Recorder<Ping>{};
  events.Subscribe( aligned );
  events.Subscribe( large );
  events.Subscribe( ping );

  auto big = Large{};
  for ( int i = 0; i < 200; ++i )
    big.bytes[i] = static_cast<uint8_t>( i );

  events.Queue( Ping{ 7 } );
  events.Queue( Aligned{ 1.5, -2.25, 0xDEADBEEF } );
  events.Queue( big );
  events.Queue( Aligned{ 3.0, 4.0, 42 } );
  events.ProcessEvents();

  EXPECT_EQ( Values( ping.received ), std::vector<int>{ 7 } );
  ASSERT_EQ( aligned.received.size(), 2u );
  EXPECT_EQ( aligned.received[0].x, 1.5 );
  EXPECT_EQ( aligned.received[0].y, -2.25 );
  EXPECT_EQ( aligned.received[0].tag, 0xDEADBEEF );
  EXPECT_EQ( aligned.received[1].tag, 42u );
  ASSERT_EQ( large.received.size(), 1u );
  for ( int i = 0; i < 200; ++i )
    EXPECT_EQ( large.received[0].bytes[i], static_cast<uint8_t>( i ) );
}

TEST( EventSystemTest, AlignedEventIsDeliveredAligned ) {
  auto events     = EventSystem{};
  auto aligned    = Recorder<Aligned>{};
  auto address    = std::uintptr_t{ 1 };
  aligned.onEvent = [&]( const Aligned & event ) { address = reinterpret_cast<std::uintptr_t>( &event ); };
  events.Subscribe( aligned );

  events.Queue( Ping{ 1 } );
  events.Queue( Aligned{ 1.0, 2.0, 3 } );
  events.ProcessEvents();

  EXPECT_EQ( address % alignof( Aligned ), 0u );
}

TEST( EventSystemTest, OnlyListenersOfTheTypeReceiveIt ) {
  auto events = EventSystem{};
  auto ping   = Recorder<Ping>{};
  auto pong   = Recorder<Pong>{};
  events.Subscribe( ping );
  events.Subscribe( pong );

  events.Queue( Ping{ 1 } );
  events.ProcessEvents();

  EXPECT_EQ( Values( ping.received ), std::vector<int>{ 1 } );
  EXPECT_TRUE( pong.received.empty() );
}

TEST( EventSystemTest, EventWithoutListenersIsDropped ) {
  auto events = EventSystem{};
  events.Queue( Pong{ 1 } );
  events.ProcessEvents();

  auto pong = Recorder<Pong>{};
  events.Subscribe( pong );
  events.ProcessEvents();

  EXPECT_TRUE( pong.received.empty() );
}

TEST( EventSystemTest, ListenersAreCalledInSubscriptionOrder ) {
  auto events    = EventSystem{};
  auto order     = std::vector<int>{};
  auto first     = Recorder<Ping>{};
  auto second    = Recorder<Ping>{};
  auto third     = Recorder<Ping>{};
  first.onEvent  = [&]( const Ping & ) { order.push_back( 1 ); };
  second.onEvent = [&]( const Ping & ) { order.push_back( 2 ); };
  third.onEvent  = [&]( const Ping & ) { order.push_back( 3 ); };
  events.Subscribe( second );
  events.Subscribe( first );
  events.Subscribe( third );

  events.Queue( Ping{ 0 } );
  events.ProcessEvents();

  EXPECT_EQ( order, ( std::vector<int>{ 2, 1, 3 } ) );
}

TEST( EventSystemTest, DuplicateSubscribeFails ) {
  auto events   = EventSystem{};
  auto listener = Recorder<Ping>{};
  events.Subscribe( listener );

  EXPECT_THROW( events.Subscribe( listener ), skye::util::Failure );

  events.Queue( Ping{ 1 } );
  events.ProcessEvents();
  EXPECT_EQ( Values( listener.received ), std::vector<int>{ 1 } );
}

TEST( EventSystemTest, SameListenerMaySubscribeToEachOfItsTypes ) {
  auto events   = EventSystem{};
  auto listener = PingPongListener{};
  events.Subscribe<Ping>( listener );
  events.Subscribe<Pong>( listener );

  EXPECT_THROW( events.Subscribe<Pong>( listener ), skye::util::Failure );
}

TEST( EventSystemTest, UnsubscribedListenerReceivesNothing ) {
  auto events = EventSystem{};
  auto kept   = Recorder<Ping>{};
  auto gone   = Recorder<Ping>{};
  events.Subscribe( kept );
  events.Subscribe( gone );

  events.Queue( Ping{ 1 } );
  events.Unsubscribe( gone );
  events.ProcessEvents();

  EXPECT_EQ( Values( kept.received ), std::vector<int>{ 1 } );
  EXPECT_TRUE( gone.received.empty() );
}

TEST( EventSystemTest, UnsubscribingOneTypeKeepsTheOther ) {
  auto events   = EventSystem{};
  auto listener = PingPongListener{};
  events.Subscribe<Ping>( listener );
  events.Subscribe<Pong>( listener );
  events.Unsubscribe<Ping>( listener );

  events.Queue( Ping{ 1 } );
  events.Queue( Pong{ 2 } );
  events.ProcessEvents();

  EXPECT_EQ( listener.log, std::vector<std::string>{ "pong 2" } );
}

TEST( EventSystemTest, UnsubscribingWhenNotSubscribedDoesNothing ) {
  auto events   = EventSystem{};
  auto listener = Recorder<Ping>{};
  auto other    = Recorder<Ping>{};
  events.Unsubscribe( listener );
  events.Subscribe( other );
  events.Unsubscribe( listener );

  events.Queue( Ping{ 1 } );
  events.ProcessEvents();

  EXPECT_EQ( Values( other.received ), std::vector<int>{ 1 } );
}

TEST( EventSystemTest, ListenerCanResubscribeAfterUnsubscribing ) {
  auto events   = EventSystem{};
  auto listener = Recorder<Ping>{};
  events.Subscribe( listener );
  events.Unsubscribe( listener );
  events.Subscribe( listener );

  events.Queue( Ping{ 1 } );
  events.ProcessEvents();

  EXPECT_EQ( Values( listener.received ), std::vector<int>{ 1 } );
}

TEST( EventSystemTest, ListenerCanUnsubscribeItselfDuringOnEvent ) {
  auto events      = EventSystem{};
  auto listener    = Recorder<Ping>{};
  auto after       = Recorder<Ping>{};
  listener.onEvent = [&]( const Ping & ) { events.Unsubscribe( listener ); };
  events.Subscribe( listener );
  events.Subscribe( after );

  events.Queue( Ping{ 1 } );
  events.Queue( Ping{ 2 } );
  events.ProcessEvents();
  events.Queue( Ping{ 3 } );
  events.ProcessEvents();

  EXPECT_EQ( Values( listener.received ), std::vector<int>{ 1 } );
  EXPECT_EQ( Values( after.received ), ( std::vector<int>{ 1, 2, 3 } ) );
}

TEST( EventSystemTest, ListenerUnsubscribedDuringOnEventMissesTheCurrentEvent ) {
  auto events   = EventSystem{};
  auto first    = Recorder<Ping>{};
  auto second   = Recorder<Ping>{};
  auto third    = Recorder<Ping>{};
  first.onEvent = [&]( const Ping & ) { events.Unsubscribe( second ); };
  events.Subscribe( first );
  events.Subscribe( second );
  events.Subscribe( third );

  events.Queue( Ping{ 1 } );
  events.Queue( Ping{ 2 } );
  events.ProcessEvents();

  EXPECT_TRUE( second.received.empty() );
  EXPECT_EQ( Values( first.received ), ( std::vector<int>{ 1, 2 } ) );
  EXPECT_EQ( Values( third.received ), ( std::vector<int>{ 1, 2 } ) );
}

TEST( EventSystemTest, ListenerSubscribedDuringOnEventStartsWithTheNextEvent ) {
  auto events   = EventSystem{};
  auto first    = Recorder<Ping>{};
  auto late     = Recorder<Ping>{};
  auto pong     = Recorder<Pong>{};
  first.onEvent = [&]( const Ping & event ) {
    if ( event.value != 1 ) return;

    events.Subscribe( late );
    events.Subscribe( pong ); // A new type, so the per-type table may grow mid-delivery.
  };
  events.Subscribe( first );

  events.Queue( Ping{ 1 } );
  events.Queue( Ping{ 2 } );
  events.ProcessEvents();

  EXPECT_EQ( Values( first.received ), ( std::vector<int>{ 1, 2 } ) );
  EXPECT_EQ( Values( late.received ), std::vector<int>{ 2 } );
}

TEST( EventSystemTest, EventsQueuedDuringProcessingFollowEarlierOnesInTheSameCall ) {
  auto events     = EventSystem{};
  auto listener   = PingPongListener{};
  auto trigger    = Recorder<Ping>{};
  trigger.onEvent = [&]( const Ping & event ) {
    if ( event.value == 1 ) events.Queue( Pong{ 10 } );
  };
  events.Subscribe<Ping>( listener );
  events.Subscribe<Pong>( listener );
  events.Subscribe( trigger );

  events.Queue( Ping{ 1 } );
  events.Queue( Ping{ 2 } );
  events.ProcessEvents();

  EXPECT_EQ( listener.log, ( std::vector<std::string>{ "ping 1", "ping 2", "pong 10" } ) );
}

TEST( EventSystemTest, ChainOfQueuedEventsCompletesInOneCall ) {
  auto events  = EventSystem{};
  auto ping    = Recorder<Ping>{};
  auto pong    = Recorder<Pong>{};
  auto order   = std::vector<int>{};
  ping.onEvent = [&]( const Ping & event ) {
    order.push_back( event.value );
    if ( event.value < 5 ) events.Queue( Pong{ event.value + 1 } );
  };
  pong.onEvent = [&]( const Pong & event ) {
    order.push_back( event.value );
    events.Queue( Ping{ event.value + 1 } );
  };
  events.Subscribe( ping );
  events.Subscribe( pong );

  events.Queue( Ping{ 0 } );
  events.Queue( Ping{ 100 } );
  events.ProcessEvents();

  EXPECT_EQ( order, ( std::vector<int>{ 0, 100, 1, 2, 3, 4, 5, 6 } ) );

  events.ProcessEvents();
  EXPECT_EQ( order.size(), 8u );
}

TEST( EventSystemTest, PayloadSurvivesBufferReallocationDuringOnEvent ) {
  auto events   = EventSystem{};
  auto large    = Recorder<Large>{};
  auto pings    = Recorder<Ping>{};
  auto checked  = false;
  large.onEvent = [&]( const Large & event ) {
    if ( event.bytes[0] != 1 ) return;

    for ( int i = 0; i < 1000; ++i )
      events.Queue( Ping{ i } );
    for ( int i = 0; i < 200; ++i )
      EXPECT_EQ( event.bytes[i], 1 );
    checked = true;
  };
  events.Subscribe( large );
  events.Subscribe( pings );

  auto ones = Large{};
  for ( uint8_t & byte : ones.bytes )
    byte = 1;
  events.Queue( ones );
  events.ProcessEvents();

  EXPECT_TRUE( checked );
  EXPECT_EQ( pings.received.size(), 1000u );
}

TEST( EventSystemTest, SecondListenerSeesIntactPayloadAfterFirstReallocates ) {
  auto events   = EventSystem{};
  auto first    = Recorder<Aligned>{};
  auto second   = Recorder<Aligned>{};
  first.onEvent = [&]( const Aligned & event ) {
    if ( event.tag != 7 ) return;
    for ( int i = 0; i < 1000; ++i )
      events.Queue( Ping{ i } );
  };
  events.Subscribe( first );
  events.Subscribe( second );

  events.Queue( Aligned{ 1.25, 2.5, 7 } );
  events.ProcessEvents();

  ASSERT_EQ( second.received.size(), 1u );
  EXPECT_EQ( second.received[0].x, 1.25 );
  EXPECT_EQ( second.received[0].y, 2.5 );
  EXPECT_EQ( second.received[0].tag, 7u );
}

TEST( EventSystemTest, RepeatedSameSizePassesKeepTheBufferAllocation ) {
  auto events   = EventSystem{};
  auto listener = Recorder<Ping>{};
  events.Subscribe( listener );

  auto capacity = size_t{ 0 };
  for ( int pass = 0; pass < 100; ++pass ) {
    listener.received.clear();
    for ( int i = 0; i < 64; ++i )
      events.Queue( Ping{ i } );
    if ( pass == 0 ) capacity = events.QueueCapacity();

    events.ProcessEvents();
    ASSERT_EQ( listener.received.size(), 64u );
    ASSERT_EQ( events.QueueCapacity(), capacity );
  }
  EXPECT_GT( capacity, 0u );
}

TEST( EventSystemTest, SystemUnsubscribesInItsDestructor ) {
  auto events = EventSystem{};
  auto other  = Recorder<Ping>{};
  events.Subscribe( other );

  {
    auto system = ScopedPingSystem{ events };
    events.Queue( Ping{ 1 } );
    events.ProcessEvents();
    EXPECT_EQ( system.received, std::vector<int>{ 1 } );
  }

  // Reaching the destroyed system would be a use-after-free, which ASan reports.
  events.Queue( Ping{ 2 } );
  events.ProcessEvents();
  EXPECT_EQ( Values( other.received ), ( std::vector<int>{ 1, 2 } ) );
}

TEST( EventSystemTest, RunawayQueueingFailsAtTheLimit ) {
  auto events  = EventSystem{};
  auto ping    = Recorder<Ping>{};
  auto pong    = Recorder<Pong>{};
  ping.onEvent = [&]( const Ping & event ) { events.Queue( Pong{ event.value + 1 } ); };
  pong.onEvent = [&]( const Pong & event ) { events.Queue( Ping{ event.value + 1 } ); };
  events.Subscribe( ping );
  events.Subscribe( pong );
  events.SetMaxEventsPerPass( 50 );
  EXPECT_EQ( events.MaxEventsPerPass(), 50u );

  events.Queue( Ping{ 0 } );
  EXPECT_THROW( events.ProcessEvents(), skye::util::Failure );
  EXPECT_EQ( ping.received.size() + pong.received.size(), 50u );

  // The failed pass dropped the rest, and the system is usable again.
  ping.onEvent = {};
  pong.onEvent = {};
  ping.received.clear();
  events.Queue( Ping{ 1 } );
  events.ProcessEvents();
  EXPECT_EQ( Values( ping.received ), std::vector<int>{ 1 } );
}

TEST( EventSystemTest, DefaultLimitIsOneMillion ) {
  EXPECT_EQ( EventSystem{}.MaxEventsPerPass(), 1'000'000u );
}

TEST( EventSystemTest, NestedProcessEventsFails ) {
  auto events      = EventSystem{};
  auto listener    = Recorder<Ping>{};
  auto threw       = false;
  listener.onEvent = [&]( const Ping & ) {
    try {
      events.ProcessEvents();
    } catch ( const skye::util::Failure & ) {
      threw = true;
    }
  };
  events.Subscribe( listener );

  events.Queue( Ping{ 1 } );
  events.Queue( Ping{ 2 } );
  events.ProcessEvents();

  EXPECT_TRUE( threw );
  EXPECT_EQ( Values( listener.received ), ( std::vector<int>{ 1, 2 } ) );
}
