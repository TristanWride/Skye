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
  , layers_( 1 ) {
  builtIns_ = BuiltIns{
    .mouseMotion          = NewInput( Input{ .kind = InputKind::BuiltIn } ),
    .mouseWheel           = NewInput( Input{ .kind = InputKind::BuiltIn } ),
    .textInput            = NewInput( Input{ .kind = InputKind::BuiltIn } ),
    .quit                 = NewInput( Input{ .kind = InputKind::BuiltIn } ),
    .windowCloseRequested = NewInput( Input{ .kind = InputKind::BuiltIn } ),
    .windowResized        = NewInput( Input{ .kind = InputKind::BuiltIn } ),
    .windowFocus          = NewInput( Input{ .kind = InputKind::BuiltIn } ),
  };
}

InputSystem::~InputSystem() = default;

InputID InputSystem::NewAction() {
  return NewInput( Input{ .kind = InputKind::Action } );
}

InputID InputSystem::NewState( float defaultValue, float min, float max ) {
  if ( !( min <= max ) )
    util::Fail( "A state's minimum ({}) must not exceed its maximum ({}).", min, max );

  const InputID state = NewInput( Input{
    .kind         = InputKind::State,
    .defaultValue = defaultValue,
    .min          = min,
    .max          = max,
    .value        = std::clamp( defaultValue, min, max ),
  } );
  states_.push_back( state );
  return state;
}

InputID InputSystem::MouseMotion() const noexcept {
  return builtIns_.mouseMotion;
}

InputID InputSystem::MouseWheel() const noexcept {
  return builtIns_.mouseWheel;
}

InputID InputSystem::TextInput() const noexcept {
  return builtIns_.textInput;
}

InputID InputSystem::Quit() const noexcept {
  return builtIns_.quit;
}

InputID InputSystem::WindowCloseRequested() const noexcept {
  return builtIns_.windowCloseRequested;
}

InputID InputSystem::WindowResized() const noexcept {
  return builtIns_.windowResized;
}

InputID InputSystem::WindowFocus() const noexcept {
  return builtIns_.windowFocus;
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

PlatformEventHandler & InputSystem::EventHandler( PlatformKey ) noexcept {
  return handler_;
}

void InputSystem::PollStates( PlatformKey ) {
  CheckNotDispatching( "PollStates" );
  ApplyDeferred();

  // Each state's Changed goes out as soon as the state is polled. Handlers may call NewState(), which appends to
  // states_ at once, so the loop goes by index up to the count at the start: a state created during the loop is first
  // polled at the next PollStates(). Each state is polled once, so it sends at most one Changed.
  const uint64_t now        = service_.Now();
  const size_t   stateCount = states_.size();
  for ( size_t i = 0; i < stateCount; ++i ) {
    const InputID state  = states_[i];
    const float   before = inputs_[state].value;
    const float   after  = RecomputeState( state );
    if ( after != before )
      Dispatch( InputEvent{ .input = state, .trigger = Trigger::Changed, .value = after, .timestamp = now } );
  }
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

std::array<float, 2> InputSystem::MousePosition() const {
  return service_.MousePosition();
}

WindowID InputSystem::MouseFocusWindow() const {
  return service_.MouseFocusWindow();
}

void InputSystem::SetCursorMode( WindowID window, CursorMode mode ) {
  service_.SetCursorMode( window, mode );
}

CursorMode InputSystem::CurrentCursorMode( WindowID window ) const {
  return service_.CurrentCursorMode( window );
}

void InputSystem::StartTextInput( WindowID window ) {
  service_.StartTextInput( window );
}

void InputSystem::StopTextInput( WindowID window ) {
  service_.StopTextInput( window );
}

bool InputSystem::IsTextInputActive( WindowID window ) const {
  return service_.IsTextInputActive( window );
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

InputID InputSystem::NewInput( Input data ) {
  const InputID input = inputIDs_.CreateID();
  if ( input >= inputs_.size() )
    inputs_.resize( input + 1 );

  inputs_[input] = std::move( data );
  return input;
}

const InputSystem::Input & InputSystem::InputOf( InputID input, InputKind kind ) const {
  CheckInput( input );
  const Input & data = inputs_[input];
  if ( data.kind != kind ) {
    const std::string_view name = kind == InputKind::Action ? "an action" : kind == InputKind::State ? "a state"
                                                                                                     : "a built-in input";
    util::Fail( "Input {:d} is not {}.", input, name );
  }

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

void InputSystem::CheckNotDispatching( std::string_view caller ) const {
  if ( dispatching_ )
    util::Fail( "InputSystem::{}() cannot be called from inside OnInputEvent().", caller );
}

void InputSystem::BeginPlatformEvent() {
  // An event pushed from inside OnInputEvent() would be delivered in the middle of another event's dispatch.
  if ( dispatching_ )
    util::Fail( "A platform event cannot be handled from inside OnInputEvent()." );

  // Calls left over from a dispatch that a handler aborted by throwing.
  ApplyDeferred();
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
  if ( trigger != Trigger::Pressed && trigger != Trigger::Released )
    util::Fail( "Actions can only be mapped to Pressed or Released." );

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

void InputSystem::ProcessSource( size_t source, bool down, std::array<float, 2> position, WindowID window, uint64_t timestamp ) {
  // A press of a held key is a repeat, and a release of a key that is not held was pressed before we started.
  if ( heldByEvents_[source] == down ) return;
  heldByEvents_[source] = down;

  // Each matching binding's event goes out as soon as it is found. A MapAction() from a handler is applied after that
  // event, while this loop is still walking the bindings, and may grow the vector. So the loop goes by index up to the
  // count at the start (bindings are never removed): a binding added while this platform event is delivered fires from
  // the next one.
  const Trigger                      trigger  = down ? Trigger::Pressed : Trigger::Released;
  const std::vector<ActionBinding> & bindings = actionBindings_[source];
  const size_t                       count    = bindings.size();
  for ( size_t i = 0; i < count; ++i ) {
    const ActionBinding binding = bindings[i];
    if ( binding.trigger == trigger )
      Dispatch( InputEvent{ .input = binding.action, .trigger = trigger, .value = down ? 1.0f : 0.0f, .position = position, .window = window, .timestamp = timestamp } );
  }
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

InputSystem::PlatformHandler::PlatformHandler( InputSystem & system ) noexcept
  : system_{ system } {}

void InputSystem::PlatformHandler::OnKey( WindowID window, Key key, bool down, uint64_t timestamp ) {
  system_.BeginPlatformEvent();

  // Platform data is not trusted to be valid: unknown codes are ignored rather than failing.
  if ( key == Key::Unknown || static_cast<size_t>( key ) >= KEY_COUNT ) return;

  system_.ProcessSource( static_cast<size_t>( key ), down, std::array<float, 2>{}, window, timestamp );
}

void InputSystem::PlatformHandler::OnMouseButton( WindowID window, MouseButton button, bool down, std::array<float, 2> position, uint64_t timestamp ) {
  system_.BeginPlatformEvent();
  if ( static_cast<size_t>( button ) >= MOUSE_BUTTON_COUNT ) return;

  system_.ProcessSource( KEY_COUNT + static_cast<size_t>( button ), down, position, window, timestamp );
}

void InputSystem::PlatformHandler::OnMouseMotion( WindowID window, std::array<float, 2> position, std::array<float, 2> delta, uint64_t timestamp ) {
  system_.BeginPlatformEvent();
  system_.Dispatch( InputEvent{ .input = system_.builtIns_.mouseMotion, .trigger = Trigger::Occurred, .position = position, .vector = delta, .window = window, .timestamp = timestamp } );
}

void InputSystem::PlatformHandler::OnMouseWheel( WindowID window, std::array<float, 2> delta, uint64_t timestamp ) {
  system_.BeginPlatformEvent();
  system_.Dispatch( InputEvent{ .input = system_.builtIns_.mouseWheel, .trigger = Trigger::Occurred, .vector = delta, .window = window, .timestamp = timestamp } );
}

void InputSystem::PlatformHandler::OnText( WindowID window, std::string_view text, uint64_t timestamp ) {
  system_.BeginPlatformEvent();

  // The view goes out uncopied: it is valid for this whole call, and the dispatch happens inside it.
  system_.Dispatch( InputEvent{ .input = system_.builtIns_.textInput, .trigger = Trigger::Occurred, .text = text, .window = window, .timestamp = timestamp } );
}

void InputSystem::PlatformHandler::OnQuit( uint64_t timestamp ) {
  system_.BeginPlatformEvent();
  system_.Dispatch( InputEvent{ .input = system_.builtIns_.quit, .trigger = Trigger::Occurred, .timestamp = timestamp } );
}

void InputSystem::PlatformHandler::OnWindowCloseRequested( WindowID window, uint64_t timestamp ) {
  system_.BeginPlatformEvent();
  system_.Dispatch( InputEvent{ .input = system_.builtIns_.windowCloseRequested, .trigger = Trigger::Occurred, .window = window, .timestamp = timestamp } );
}

void InputSystem::PlatformHandler::OnWindowResized( WindowID window, std::array<float, 2> size, uint64_t timestamp ) {
  system_.BeginPlatformEvent();
  system_.Dispatch( InputEvent{ .input = system_.builtIns_.windowResized, .trigger = Trigger::Occurred, .vector = size, .window = window, .timestamp = timestamp } );
}

void InputSystem::PlatformHandler::OnWindowFocus( WindowID window, bool focused, uint64_t timestamp ) {
  system_.BeginPlatformEvent();
  system_.Dispatch( InputEvent{ .input = system_.builtIns_.windowFocus, .trigger = Trigger::Occurred, .value = focused ? 1.0f : 0.0f, .window = window, .timestamp = timestamp } );
}

}
