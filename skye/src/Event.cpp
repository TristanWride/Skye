#include "skye/Event.hpp"

#include "skye/Util.hpp"

#include <cstddef>
#include <cstring>
#include <vector>

namespace skye {

void EventSystem::ProcessEvents() {
  if ( processing_ ) util::Fail( "EventSystem::ProcessEvents() called from inside OnEvent." );

  // Ends the pass however the loop exits, so a failure or a throwing listener leaves the system usable.
  struct PassGuard {
    EventSystem & events;

    explicit PassGuard( EventSystem & events )
      : events{ events } {
      events.processing_ = true;
    }

    ~PassGuard() { events.EndPass(); }

    PassGuard( const PassGuard & )             = delete;
    PassGuard & operator=( const PassGuard & ) = delete;
  };

  const auto guard     = PassGuard{ *this };
  size_type  delivered = 0;

  // Walk by offset, checking the size every step: OnEvent may append records, and may reallocate the buffer.
  for ( size_t offset = 0; offset < buffer_.size(); ) {
    if ( ++delivered > maxEventsPerPass_ ) {
      util::Fail( "EventSystem::ProcessEvents() delivered more than {} events in one call; listeners are probably queueing each other forever.",
                  maxEventsPerPass_ );
    }

    auto header = RecordHeader{};
    std::memcpy( &header, buffer_.data() + offset, sizeof( header ) );
    header.deliver( *this, buffer_.data() + offset + HEADER_SIZE );
    offset += header.recordSize;
  }
}

void EventSystem::SetMaxEventsPerPass( size_type maxEventsPerPass ) noexcept {
  maxEventsPerPass_ = maxEventsPerPass;
}

EventSystem::size_type EventSystem::MaxEventsPerPass() const noexcept {
  return maxEventsPerPass_;
}

size_t EventSystem::QueueCapacity() const noexcept {
  return buffer_.capacity();
}

EventSystem::EventTypeID EventSystem::NextTypeID() noexcept {
  static constinit EventTypeID nextTypeID = 0;
  return nextTypeID++;
}

void EventSystem::EndPass() noexcept {
  processing_ = false;
  buffer_.clear();

  if ( !needsCompaction_ ) return;
  for ( std::vector<void *> & listeners : listeners_ )
    std::erase( listeners, nullptr );
  needsCompaction_ = false;
}

}
