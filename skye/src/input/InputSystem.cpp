#include "skye/input/InputSystem.hpp"

#include "skye/Util.hpp"

#include <algorithm>
#include <optional>
#include <tuple>
#include <utility>

namespace skye::input {

InputSystem::InputSystem( EntityRegistry & registry, InputService & service )
  : registry_{ registry }
  , service_{ service }
  , entries_{ registry, [this]( EntityID entity, Entry & entry ) { OnEntryReleased( entity, entry ); } }
  , inputs_( 1 ) // Parentheses: size constructor. Index 0 is never a valid ID.
  , layers_( 1 ) {}

InputSystem::~InputSystem() = default;

InputID InputSystem::NewAction() {
  const InputID action = inputIDs_.CreateID();
  if ( action >= inputs_.size() )
    inputs_.resize( action + 1 );

  inputs_[action] = Input{ .kind = InputKind::Action };
  return action;
}

InputID InputSystem::NewState( float defaultValue, float min, float max ) {
  if ( !( min <= max ) )
    util::Fail( "A state's minimum ({}) must not exceed its maximum ({}).", min, max );

  const InputID state = inputIDs_.CreateID();
  if ( state >= inputs_.size() )
    inputs_.resize( state + 1 );

  inputs_[state] = Input{
    .kind         = InputKind::State,
    .defaultValue = defaultValue,
    .min          = min,
    .max          = max,
    .value        = std::clamp( defaultValue, min, max ),
  };
  states_.push_back( state );
  return state;
}

void InputSystem::MapAction( Key key, Trigger trigger, InputID action ) {
  MapActionTo( SourceOf( key ), trigger, action );
}

void InputSystem::MapAction( MouseButton button, Trigger trigger, InputID action ) {
  MapActionTo( SourceOf( button ), trigger, action );
}

void InputSystem::MapState( Key key, InputID state, float value ) {
  MapStateTo( SourceOf( key ), state, value );
}

void InputSystem::MapState( MouseButton button, InputID state, float value ) {
  MapStateTo( SourceOf( button ), state, value );
}

float InputSystem::State( InputID state ) const {
  return InputOf( state, InputKind::State ).value;
}

bool InputSystem::WasPressed( InputID action ) const {
  // Checked first, so a wrong ID fails even before the first Update().
  const uint64_t firedOn = InputOf( action, InputKind::Action ).pressedOnUpdate;
  return updates_ != 0 && firedOn == updates_;
}

bool InputSystem::WasReleased( InputID action ) const {
  // Checked first, so a wrong ID fails even before the first Update().
  const uint64_t firedOn = InputOf( action, InputKind::Action ).releasedOnUpdate;
  return updates_ != 0 && firedOn == updates_;
}

InputLayerID InputSystem::CreateLayer() {
  const InputLayerID layer = layerIDs_.CreateID();
  ++layerCount_;
  RunOrDefer( [this, layer] {
    if ( layer >= layers_.size() )
      layers_.resize( layer + 1 );
    layerOrder_.push_back( layer );
  } );
  return layer;
}

void InputSystem::SetLayerOrder( std::span<const InputLayerID> order ) {
  if ( order.size() != layerCount_ )
    util::Fail( "The layer order lists {} layers, but {} have been created.", order.size(), layerCount_ );

  auto listed = std::vector<bool>( layerCount_ + 1, false );
  for ( const InputLayerID layer : order ) {
    CheckLayer( layer );
    if ( listed[layer] )
      util::Fail( "Layer {:d} is listed more than once in the layer order.", layer );
    listed[layer] = true;
  }

  RunOrDefer( [this, newOrder = std::vector<InputLayerID>( order.begin(), order.end() )]() mutable {
    layerOrder_ = std::move( newOrder );
  } );
}

void InputSystem::SetLayerOrder( std::initializer_list<InputLayerID> order ) {
  SetLayerOrder( std::span<const InputLayerID>( order.begin(), order.size() ) );
}

std::span<const InputLayerID> InputSystem::LayerOrder() const noexcept {
  return layerOrder_;
}

void InputSystem::AddComponent( InputLayerID layer, EntityID entity, std::unique_ptr<InputComponent> component, std::span<const InputID> subscribed ) {
  CheckLayer( layer );
  if ( !component )
    util::Fail( "Entity {:d} cannot be given a null input component.", entity );

  if ( !registry_.IsAlive( entity ) )
    util::Fail( "Entity {:d} is not alive and cannot be given an input component.", entity );

  for ( const InputID input : subscribed )
    CheckInput( input );

  RunOrDefer( [this, layer, entity, component = std::move( component ), inputs = std::vector<InputID>( subscribed.begin(), subscribed.end() )]() mutable {
    ApplyAddComponent( layer, entity, std::move( component ), std::move( inputs ) );
  } );
}

void InputSystem::AddComponent( InputLayerID layer, EntityID entity, std::unique_ptr<InputComponent> component, std::initializer_list<InputID> subscribed ) {
  AddComponent( layer, entity, std::move( component ), std::span<const InputID>( subscribed.begin(), subscribed.size() ) );
}

void InputSystem::RemoveComponent( EntityID entity ) {
  if ( !HasComponent( entity ) )
    util::Fail( "Entity {:d} has no input component to remove.", entity );

  RunOrDefer( [this, entity] {
    // A deferred removal is dropped if the entity was destroyed first.
    if ( !HasComponent( entity ) ) return;

    Unlink( entity, entries_.GetForEntity( entity ) );
    entries_.Destroy( entity );
  } );
}

bool InputSystem::HasComponent( EntityID entity ) const {
  return registry_.HasComponent<Entry>( entity );
}

InputComponent * InputSystem::FindComponent( EntityID entity ) const {
  const std::optional<ComponentID> componentID = registry_.FindComponent<Entry>( entity );
  if ( !componentID ) return nullptr;

  return entries_.Get( *componentID ).component.get();
}

void InputSystem::Subscribe( EntityID entity, InputID input ) {
  CheckInput( input );
  if ( !registry_.IsAlive( entity ) )
    util::Fail( "Entity {:d} is not alive and cannot subscribe to input {:d}.", entity, input );

  if ( !dispatching_ && !HasComponent( entity ) )
    util::Fail( "Entity {:d} has no input component to subscribe to input {:d}.", entity, input );

  RunOrDefer( [this, entity, input] { ApplySubscribe( entity, input ); } );
}

void InputSystem::Unsubscribe( EntityID entity, InputID input ) {
  CheckInput( input );
  if ( !registry_.IsAlive( entity ) )
    util::Fail( "Entity {:d} is not alive and cannot unsubscribe from input {:d}.", entity, input );

  if ( !dispatching_ && !HasComponent( entity ) )
    util::Fail( "Entity {:d} has no input component to unsubscribe from input {:d}.", entity, input );

  RunOrDefer( [this, entity, input] { ApplyUnsubscribe( entity, input ); } );
}

bool InputSystem::IsSubscribed( EntityID entity, InputID input ) const {
  CheckInput( input );
  const std::optional<ComponentID> componentID = registry_.FindComponent<Entry>( entity );
  if ( !componentID ) return false;

  return std::ranges::contains( entries_.Get( *componentID ).subscribed, input );
}

void InputSystem::Update() {
  if ( dispatching_ )
    util::Fail( "InputSystem::Update() cannot be called from inside OnInputEvent()." );

  // Calls left over from a dispatch that a handler aborted by throwing.
  ApplyDeferred();

  // Numbering updates resets WasPressed() and WasReleased() without visiting every action.
  ++updates_;

  service_.TakeFrame( frame_ );

  // States are polled before any event goes out, so every handler this frame sees this frame's values. Their Changed
  // events wait until the actions, which carry the frame's finer-grained ordering, have been delivered.
  stateEvents_.clear();
  for ( const InputID state : states_ ) {
    const float before = inputs_[state].value;
    const float after  = RecomputeState( state );
    if ( after != before )
      stateEvents_.push_back( InputEvent{ .input = state, .trigger = Trigger::Changed, .value = after, .timestamp = frame_.timestamp } );
  }

  for ( const RawInputEvent & raw : frame_.events )
    ProcessRawEvent( raw );

  // Handlers cannot change stateEvents_: Update() is not re-entrant.
  for ( const InputEvent & event : stateEvents_ )
    Dispatch( event );
}

void InputSystem::TrackForPolling( Key key ) {
  TrackSource( SourceOf( key ) );
}

void InputSystem::TrackForPolling( MouseButton button ) {
  TrackSource( SourceOf( button ) );
}

bool InputSystem::IsTracked( Key key ) const {
  return tracked_[SourceOf( key )];
}

bool InputSystem::IsTracked( MouseButton button ) const {
  return tracked_[SourceOf( button )];
}

bool InputSystem::IsDown( Key key ) const {
  return PollSource( SourceOf( key ) );
}

bool InputSystem::IsDown( MouseButton button ) const {
  return PollSource( SourceOf( button ) );
}

Vec2 InputSystem::MousePosition() const {
  return service_.MousePosition();
}

Vec2 InputSystem::MouseDelta() const noexcept {
  return frame_.mouseDelta;
}

Vec2 InputSystem::WheelDelta() const noexcept {
  return frame_.wheelDelta;
}

std::string_view InputSystem::Text() const noexcept {
  return frame_.text;
}

void InputSystem::SetCursorMode( CursorMode mode ) {
  service_.SetCursorMode( mode );
}

CursorMode InputSystem::CurrentCursorMode() const {
  return service_.CurrentCursorMode();
}

void InputSystem::StartTextInput() {
  service_.StartTextInput();
}

void InputSystem::StopTextInput() {
  service_.StopTextInput();
}

bool InputSystem::IsTextInputActive() const {
  return service_.IsTextInputActive();
}

size_t InputSystem::SourceOf( Key key ) {
  const auto index = static_cast<size_t>( key );
  if ( key == Key::Unknown || index >= KEY_COUNT )
    util::Fail( "Key {} is not a valid key.", index );

  return index;
}

size_t InputSystem::SourceOf( MouseButton button ) {
  const auto index = static_cast<size_t>( button );
  if ( index >= MOUSE_BUTTON_COUNT )
    util::Fail( "Mouse button {} is not a valid button.", index );

  return KEY_COUNT + index;
}

const InputSystem::Input & InputSystem::InputOf( InputID input, InputKind kind ) const {
  CheckInput( input );
  const Input & data = inputs_[input];
  if ( data.kind != kind )
    util::Fail( "Input {:d} is not {}.", input, kind == InputKind::Action ? "an action" : "a state" );

  return data;
}

void InputSystem::CheckInput( InputID input ) const {
  if ( !inputIDs_.IsAlive( input ) )
    util::Fail( "Input {:d} is unknown.", input );
}

void InputSystem::CheckLayer( InputLayerID layer ) const {
  if ( !layerIDs_.IsAlive( layer ) )
    util::Fail( "Layer {:d} is unknown.", layer );
}

void InputSystem::RunOrDefer( DeferredCall call ) {
  if ( dispatching_ )
    deferred_.push_back( std::move( call ) );
  else
    call();
}

void InputSystem::ApplyDeferred() {
  if ( deferred_.empty() ) return;

  // Moved out first so a call that fails cannot leave the rest to run again later.
  auto calls = std::move( deferred_ );
  deferred_.clear();
  for ( DeferredCall & call : calls )
    call();
}

void InputSystem::MapActionTo( size_t source, Trigger trigger, InputID action ) {
  if ( trigger == Trigger::Changed )
    util::Fail( "Actions can only be mapped to Pressed or Released, not Changed." );

  std::ignore = InputOf( action, InputKind::Action );
  RunOrDefer( [this, source, trigger, action] { ApplyMapAction( source, trigger, action ); } );
}

void InputSystem::MapStateTo( size_t source, InputID state, float value ) {
  std::ignore = InputOf( state, InputKind::State );
  RunOrDefer( [this, source, state, value] { ApplyMapState( source, state, value ); } );
}

void InputSystem::ApplyMapAction( size_t source, Trigger trigger, InputID action ) {
  std::vector<ActionBinding> & actions = actionBindings_[source];
  const bool                   mapped  = std::ranges::any_of( actions, [&]( const ActionBinding & binding ) {
    return binding.action == action && binding.trigger == trigger;
  } );
  if ( !mapped )
    actions.push_back( ActionBinding{ .action = action, .trigger = trigger } );
}

void InputSystem::ApplyMapState( size_t source, InputID state, float value ) {
  std::vector<StateSource> & sources = inputs_[state].sources;
  const auto                 found   = std::ranges::find( sources, source, &StateSource::source );
  if ( found != sources.end() )
    found->value = value;
  else
    sources.push_back( StateSource{ .source = source, .value = value } );

  TrackSource( source );
}

void InputSystem::TrackSource( size_t source ) {
  if ( tracked_[source] ) return;

  if ( source < KEY_COUNT )
    service_.TrackForPolling( static_cast<Key>( source ) );
  else
    service_.TrackForPolling( static_cast<MouseButton>( source - KEY_COUNT ) );
  tracked_[source] = true;
}

bool InputSystem::PollSource( size_t source ) const {
  if ( !tracked_[source] ) {
    if ( source < KEY_COUNT )
      util::Fail( "Key {} is not registered for polling: map it to a state or call TrackForPolling() first.", source );
    else
      util::Fail( "Mouse button {} is not registered for polling: map it to a state or call TrackForPolling() first.", source - KEY_COUNT );
  }

  if ( source < KEY_COUNT )
    return service_.IsDown( static_cast<Key>( source ) );
  return service_.IsDown( static_cast<MouseButton>( source - KEY_COUNT ) );
}

float InputSystem::RecomputeState( InputID state ) {
  // Summed afresh from the held sources each time, so floating-point error cannot build up across frames.
  Input & data = inputs_[state];
  float   sum  = data.defaultValue;
  for ( const StateSource & source : data.sources )
    if ( PollSource( source.source ) )
      sum += source.value;

  data.value = std::clamp( sum, data.min, data.max );
  return data.value;
}

void InputSystem::ApplyAddComponent( InputLayerID layer, EntityID entity, std::unique_ptr<InputComponent> component, std::vector<InputID> subscribed ) {
  // A deferred addition is dropped if the entity was destroyed first.
  if ( !registry_.IsAlive( entity ) ) return;

  if ( HasComponent( entity ) )
    util::Fail( "Entity {:d} already has an input component.", entity );

  std::ranges::sort( subscribed );
  const auto duplicates = std::ranges::unique( subscribed );
  subscribed.erase( duplicates.begin(), duplicates.end() );

  const ComponentID componentID = entries_.Create( entity, Entry{ .component = std::move( component ), .layer = layer, .subscribed = std::move( subscribed ) } );
  for ( const InputID input : entries_.Get( componentID ).subscribed )
    SubscribersOf( layer, input ).push_back( entity );
}

void InputSystem::ApplySubscribe( EntityID entity, InputID input ) {
  // A deferred subscription is dropped if the entity was destroyed first.
  if ( !registry_.IsAlive( entity ) ) return;

  if ( !HasComponent( entity ) )
    util::Fail( "Entity {:d} has no input component to subscribe to input {:d}.", entity, input );

  Entry & entry = entries_.GetForEntity( entity );
  if ( std::ranges::contains( entry.subscribed, input ) ) return;

  entry.subscribed.push_back( input );
  SubscribersOf( entry.layer, input ).push_back( entity );
}

void InputSystem::ApplyUnsubscribe( EntityID entity, InputID input ) {
  // A deferred unsubscription is dropped if the entity was destroyed first.
  if ( !registry_.IsAlive( entity ) ) return;

  if ( !HasComponent( entity ) )
    util::Fail( "Entity {:d} has no input component to unsubscribe from input {:d}.", entity, input );

  Entry & entry = entries_.GetForEntity( entity );
  if ( std::erase( entry.subscribed, input ) == 0 ) return;

  std::erase( SubscribersOf( entry.layer, input ), entity );
}

void InputSystem::Unlink( EntityID entity, const Entry & entry ) {
  for ( const InputID input : entry.subscribed )
    std::erase( SubscribersOf( entry.layer, input ), entity );
}

void InputSystem::OnEntryReleased( EntityID entity, Entry & entry ) {
  Unlink( entity, entry );

  // The component may be the one whose OnInputEvent is running (it destroyed its own entity), so it must outlive
  // the dispatch.
  if ( dispatching_ )
    released_.push_back( std::move( entry.component ) );
}

std::vector<EntityID> & InputSystem::SubscribersOf( InputLayerID layer, InputID input ) {
  std::vector<std::vector<EntityID>> & subscribers = layers_[layer].subscribers;
  if ( input >= subscribers.size() )
    subscribers.resize( input + 1 );

  return subscribers[input];
}

void InputSystem::ProcessRawEvent( const RawInputEvent & raw ) {
  auto source = size_t{ 0 };
  auto down   = false;
  switch ( raw.type ) {
    case RawInputType::KeyDown:
    case RawInputType::KeyUp:
      // Device data is not trusted to be valid: unknown codes are ignored rather than failing.
      if ( raw.key == Key::Unknown || static_cast<size_t>( raw.key ) >= KEY_COUNT ) return;
      source = static_cast<size_t>( raw.key );
      down   = raw.type == RawInputType::KeyDown;
      break;

    case RawInputType::MouseButtonDown:
    case RawInputType::MouseButtonUp:
      if ( static_cast<size_t>( raw.button ) >= MOUSE_BUTTON_COUNT ) return;
      source = KEY_COUNT + static_cast<size_t>( raw.button );
      down   = raw.type == RawInputType::MouseButtonDown;
      break;

    default:
      return;
  }

  // A press of a held key is a repeat, and a release of a key that is not held was pressed before we started.
  if ( heldByEvents_[source] == down ) return;
  heldByEvents_[source] = down;

  events_.clear();
  const Trigger trigger = down ? Trigger::Pressed : Trigger::Released;
  for ( const ActionBinding & binding : actionBindings_[source] ) {
    if ( binding.trigger != trigger ) continue;

    Input & action                                              = inputs_[binding.action];
    ( down ? action.pressedOnUpdate : action.releasedOnUpdate ) = updates_;
    events_.push_back( InputEvent{ .input = binding.action, .trigger = trigger, .value = down ? 1.0f : 0.0f, .timestamp = raw.timestamp } );
  }

  // Handlers cannot change events_: Update() is not re-entrant and mapping changes are deferred.
  for ( const InputEvent & event : events_ )
    Dispatch( event );
}

void InputSystem::Dispatch( const InputEvent & event ) {
  {
    // Ends the dispatch even if a handler throws, deleting the components destroyed during it.
    struct DispatchScope {
      InputSystem & system;

      explicit DispatchScope( InputSystem & s )
        : system{ s } {
        system.dispatching_ = true;
      }

      DispatchScope( const DispatchScope & )             = delete;
      DispatchScope & operator=( const DispatchScope & ) = delete;

      ~DispatchScope() {
        system.dispatching_ = false;
        system.released_.clear();
      }
    };

    const auto scope = DispatchScope{ *this };

    // layerOrder_ and layers_ only change through deferred calls, so they are stable here. Each layer's subscribers
    // are copied before any handler runs, because destroying an entity unlinks it from them.
    for ( const InputLayerID layer : layerOrder_ ) {
      const std::vector<std::vector<EntityID>> & subscribers = layers_[layer].subscribers;
      if ( event.input >= subscribers.size() || subscribers[event.input].empty() ) continue;

      recipients_.assign( subscribers[event.input].begin(), subscribers[event.input].end() );
      auto consumed = false;
      for ( const EntityID entity : recipients_ ) {
        // Null if an earlier handler destroyed the entity during this dispatch.
        InputComponent * component = FindComponent( entity );
        if ( component == nullptr ) continue;

        if ( component->OnInputEvent( entity, event, *this ) == InputHandlerResult::Consume )
          consumed = true;
      }

      if ( consumed ) break;
    }
  }

  ApplyDeferred();
}

}
