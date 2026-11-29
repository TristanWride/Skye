#include "skye/input/InputSystem.hpp"

#include "skye/Util.hpp"

#include <algorithm>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <variant>

namespace skye::input {

InputSystem::InputSystem( EntityRegistry & registry, InputService & service, ConfigManager & config )
  : registry_{ registry }
  , service_{ service }
  , entries_{ registry, [this]( EntityID entity, Entry & entry ) { OnEntryReleased( entity, entry ); } }
  , pending_{ registry, [this]( EntityID entity, PendingMark & ) { CancelCalls( entity ); } }
  , inputs_( 1 ) // Parentheses: size constructor. Index 0 is never a valid ID.
  , texts_( 1 )
  , layers_( 1 )
  , config_{ config.HandlerFor( CONFIG_NAME ) } {
  const auto builtIn = [this]( std::string_view name, std::string_view description ) {
    return NewInput( Input{ .kind = InputKind::BuiltIn }, MenuText{ .key = std::string{ name }, .label = std::string{ description } } );
  };
  builtIns_ = BuiltIns{
    .mouseMotion          = builtIn( MOUSE_MOTION_KEY, MOUSE_MOTION_LABEL ),
    .mouseWheel           = builtIn( MOUSE_WHEEL_KEY, MOUSE_WHEEL_LABEL ),
    .textInput            = builtIn( TEXT_INPUT_KEY, TEXT_INPUT_LABEL ),
    .quit                 = builtIn( QUIT_KEY, QUIT_LABEL ),
    .windowCloseRequested = builtIn( WINDOW_CLOSE_REQUESTED_KEY, WINDOW_CLOSE_REQUESTED_LABEL ),
    .windowResized        = builtIn( WINDOW_RESIZED_KEY, WINDOW_RESIZED_LABEL ),
    .windowFocus          = builtIn( WINDOW_FOCUS_KEY, WINDOW_FOCUS_LABEL ),
  };

  // After the built-in inputs, so entries naming them can be recognised and skipped.
  LoadConfig();
}

InputSystem::~InputSystem() = default;

InputID InputSystem::NewAction( std::string_view name, std::string_view description ) {
  const InputID action = NewInput( Input{ .kind = InputKind::Action }, MenuText{ .key = std::string{ name }, .label = std::string{ description } } );
  rebindable_.push_back( action );
  ClaimSavedBindings( action );
  return action;
}

InputID InputSystem::NewState( std::string_view name, std::string_view description, float defaultValue, float min, float max ) {
  if ( !( min <= max ) )
    util::Fail( "State '{}': its minimum ({}) must not exceed its maximum ({}).", name, min, max );

  const auto data = Input{
    .kind         = InputKind::State,
    .defaultValue = defaultValue,
    .min          = min,
    .max          = max,
    .value        = std::clamp( defaultValue, min, max ),
  };
  const InputID state = NewInput( data, MenuText{ .key = std::string{ name }, .label = std::string{ description } } );
  states_.push_back( state );
  rebindable_.push_back( state );
  ClaimSavedBindings( state );
  return state;
}

const MenuText & InputSystem::Text( InputID input ) const {
  CheckInput( input );
  return texts_[input];
}

std::optional<InputID> InputSystem::FindInput( std::string_view name ) const {
  for ( InputID input = 1; input < texts_.size(); ++input )
    if ( inputIDs_.IsAlive( input ) && texts_[input].key == name ) return input;

  return std::nullopt;
}

bool InputSystem::IsAction( InputID input ) const {
  CheckInput( input );
  return inputs_[input].kind == InputKind::Action;
}

bool InputSystem::IsState( InputID input ) const {
  CheckInput( input );
  return inputs_[input].kind == InputKind::State;
}

std::span<const InputID> InputSystem::RebindableInputs() const noexcept {
  return rebindable_;
}

std::expected<void, std::string> InputSystem::SaveConfig() {
  auto pairs = std::vector<ConfigPair>{};
  for ( const InputID input : rebindable_ ) {
    if ( HasDefaultBindings( input ) ) continue;

    const BindingList & bindings = current_[input];
    const auto          saved    = inputs_[input].kind == InputKind::State ? ToSavedBindings( bindings.states ) : ToSavedBindings( bindings.actions );
    pairs.push_back( ConfigPair{ .key = texts_[input].key, .value = FormatSavedBindings( saved ) } );
  }

  for ( const SavedEntry & entry : unclaimed_ )
    pairs.push_back( ConfigPair{ .key = entry.name, .value = FormatSavedBindings( entry.bindings ) } );
  return config_.Write( pairs );
}

std::expected<void, std::string> InputSystem::RestoreDefaults() {
  ResetAllBindings();
  unclaimed_.clear();
  return config_.Remove();
}

std::vector<std::string> InputSystem::TakeConfigMessages() {
  return std::exchange( configMessages_, {} );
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
  MapActionTo( action, ActionBinding{ .control = key, .trigger = trigger } );
}

void InputSystem::MapAction( MouseButton button, Trigger trigger, InputID action ) {
  MapActionTo( action, ActionBinding{ .control = button, .trigger = trigger } );
}

void InputSystem::MapState( Key key, InputID state, float value ) {
  MapStateTo( state, StateBinding{ .control = key, .value = value } );
}

void InputSystem::MapState( MouseButton button, InputID state, float value ) {
  MapStateTo( state, StateBinding{ .control = button, .value = value } );
}

void InputSystem::Bind( InputID action, ActionBinding binding ) {
  CheckBinding( action, binding );
  RunOrDefer( [this, action, binding] {
    followsDefaults_[action] = false;
    ApplyBind( action, binding );
  } );
}

void InputSystem::Bind( InputID state, StateBinding binding ) {
  CheckBinding( state, binding );
  RunOrDefer( [this, state, binding] {
    followsDefaults_[state] = false;
    ApplyBind( state, binding );
  } );
}

void InputSystem::Unbind( InputID input, Control control ) {
  CheckRebindable( input );
  CheckControl( control );
  RunOrDefer( [this, input, control] {
    followsDefaults_[input] = false;
    ApplyUnbind( input, control );
  } );
}

void InputSystem::ClearBindings( InputID input ) {
  CheckRebindable( input );
  RunOrDefer( [this, input] {
    followsDefaults_[input] = false;
    ApplyClear( input );
  } );
}

void InputSystem::ResetBindings( InputID input ) {
  CheckRebindable( input );
  RunOrDefer( [this, input] { ApplyReset( input ); } );
}

void InputSystem::ResetAllBindings() {
  RunOrDefer( [this] {
    for ( const InputID input : rebindable_ )
      ApplyReset( input );
  } );
}

std::span<const ActionBinding> InputSystem::ActionBindings( InputID action ) const {
  CheckInputKind( action, InputKind::Action );
  return current_[action].actions;
}

std::span<const StateBinding> InputSystem::StateBindings( InputID state ) const {
  CheckInputKind( state, InputKind::State );
  return current_[state].states;
}

std::span<const ActionBinding> InputSystem::DefaultActionBindings( InputID action ) const {
  CheckInputKind( action, InputKind::Action );
  return defaults_[action].actions;
}

std::span<const StateBinding> InputSystem::DefaultStateBindings( InputID state ) const {
  CheckInputKind( state, InputKind::State );
  return defaults_[state].states;
}

bool InputSystem::FollowsDefaults( InputID input ) const {
  CheckRebindable( input );
  return followsDefaults_[input];
}

bool InputSystem::HasDefaultBindings( InputID input ) const {
  CheckRebindable( input );

  // Neither list repeats a binding (an action's control and trigger, a state's control), so a permutation is the same
  // set.
  const BindingList & current  = current_[input];
  const BindingList & defaults = defaults_[input];
  return std::ranges::is_permutation( current.actions, defaults.actions ) && std::ranges::is_permutation( current.states, defaults.states );
}

std::vector<InputID> InputSystem::InputsBoundTo( Control control ) const {
  CheckControl( control );

  auto inputs = std::vector<InputID>{};
  for ( const InputID input : rebindable_ ) {
    const BindingList & bindings = current_[input];
    if ( std::ranges::contains( bindings.actions, control, &ActionBinding::control ) || std::ranges::contains( bindings.states, control, &StateBinding::control ) )
      inputs.push_back( input );
  }
  return inputs;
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
  },
              entity );
}

void InputSystem::AddComponent( InputLayerID layer, EntityID entity, std::unique_ptr<InputComponent> component, std::initializer_list<InputID> subscribed ) {
  AddComponent( layer, entity, std::move( component ), std::span<const InputID>( subscribed.begin(), subscribed.size() ) );
}

void InputSystem::RemoveComponent( EntityID entity ) {
  if ( !HasComponent( entity ) )
    util::Fail( "Entity {:d} has no input component to remove.", entity );

  RunOrDefer( [this, entity] {
    // Already gone if an earlier call removed it. An entity destroyed first has its calls cancelled instead.
    if ( !HasComponent( entity ) ) return;

    Unlink( entity, entries_.GetForEntity( entity ) );
    entries_.Destroy( entity );
  },
              entity );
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

  RunOrDefer( [this, entity, input] { ApplySubscribe( entity, input ); }, entity );
}

void InputSystem::Unsubscribe( EntityID entity, InputID input ) {
  CheckInput( input );
  if ( !registry_.IsAlive( entity ) )
    util::Fail( "Entity {:d} is not alive and cannot unsubscribe from input {:d}.", entity, input );

  if ( !dispatching_ && !HasComponent( entity ) )
    util::Fail( "Entity {:d} has no input component to unsubscribe from input {:d}.", entity, input );

  RunOrDefer( [this, entity, input] { ApplyUnsubscribe( entity, input ); }, entity );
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

void InputSystem::PollStates( PlatformKey, std::chrono::nanoseconds now ) {
  CheckNotDispatching( "PollStates" );
  ApplyDeferred();

  // Each state's Changed goes out as soon as the state is polled. Handlers may call NewState(), which appends to
  // states_ at once, so the loop goes by index up to the count at the start: a state created during the loop is first
  // polled at the next PollStates(). Each state is polled once, so it sends at most one Changed.
  const size_t stateCount = states_.size();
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

void InputSystem::CheckControl( Key key ) {
  const auto index = static_cast<size_t>( key );
  if ( key == Key::Unknown || index >= KEY_COUNT )
    util::Fail( "Key {} is not a valid key.", index );
}

void InputSystem::CheckControl( MouseButton button ) {
  const auto index = static_cast<size_t>( button );
  if ( index >= MOUSE_BUTTON_COUNT )
    util::Fail( "Mouse button {} is not a valid button.", index );
}

void InputSystem::CheckControl( Control control ) {
  std::visit( []( auto code ) { CheckControl( code ); }, control );
}

size_t InputSystem::SourceOf( Key key ) {
  CheckControl( key );
  return static_cast<size_t>( key );
}

size_t InputSystem::SourceOf( MouseButton button ) {
  CheckControl( button );
  return KEY_COUNT + static_cast<size_t>( button );
}

size_t InputSystem::SourceOf( Control control ) {
  return std::visit( []( auto code ) { return SourceOf( code ); }, control );
}

InputID InputSystem::NewInput( Input data, MenuText text ) {
  // Checked before an ID is given out, so a failed creation leaves nothing behind.
  ValidateMenuText( text );
  if ( FindInput( text.key ) )
    util::Fail( "An input named '{}' already exists.", text.key );

  const InputID input = inputIDs_.CreateID();
  if ( input >= inputs_.size() ) {
    inputs_.resize( input + 1 );
    texts_.resize( input + 1 );
    defaults_.resize( input + 1 );
    current_.resize( input + 1 );
    followsDefaults_.resize( input + 1, true );
  }

  inputs_[input] = std::move( data );
  texts_[input]  = std::move( text );
  return input;
}

const InputSystem::Input & InputSystem::InputOf( InputID input, InputKind kind ) const {
  CheckInputKind( input, kind );
  return inputs_[input];
}

void InputSystem::CheckInputKind( InputID input, InputKind kind ) const {
  CheckInput( input );
  if ( inputs_[input].kind != kind ) {
    const std::string_view name = kind == InputKind::Action ? "an action" : kind == InputKind::State ? "a state"
                                                                                                     : "a built-in input";
    util::Fail( "Input {:d} is not {}.", input, name );
  }
}

void InputSystem::CheckInput( InputID input ) const {
  if ( !inputIDs_.IsAlive( input ) )
    util::Fail( "Input {:d} is unknown.", input );
}

void InputSystem::CheckRebindable( InputID input ) const {
  CheckInput( input );
  if ( inputs_[input].kind == InputKind::BuiltIn )
    util::Fail( "Input {:d} ('{}') is built in and has no bindings.", input, texts_[input].key );
}

void InputSystem::CheckLayer( InputLayerID layer ) const {
  if ( !layerIDs_.IsAlive( layer ) )
    util::Fail( "Layer {:d} is unknown.", layer );
}

void InputSystem::LoadConfig() {
  configMessages_.assign( config_.Problems().begin(), config_.Problems().end() );
  for ( const ConfigPair & pair : config_.Pairs() ) {
    // Only built-in inputs exist yet, and they have no bindings to save.
    if ( FindInput( pair.key ) ) {
      configMessages_.push_back( std::format( "Saved controls: ignoring '{}', a built-in input, which has no bindings.", pair.key ) );
      continue;
    }

    std::expected<std::vector<SavedBinding>, std::string> bindings = ParseSavedBindings( pair.value );
    if ( !bindings ) {
      configMessages_.push_back( std::format( "Saved controls: ignoring the bindings of '{}': {}; keeping its defaults.", pair.key, bindings.error() ) );
      continue;
    }
    unclaimed_.push_back( SavedEntry{ .name = pair.key, .bindings = std::move( *bindings ) } );
  }
}

void InputSystem::ClaimSavedBindings( InputID input ) {
  const std::string & name  = texts_[input].key;
  const auto          found = std::ranges::find( unclaimed_, name, &SavedEntry::name );
  if ( found == unclaimed_.end() ) return;

  // Taken out either way: from now on the input's own bindings are what SaveConfig() writes.
  const SavedEntry entry = std::move( *found );
  unclaimed_.erase( found );

  const bool isState = inputs_[input].kind == InputKind::State;
  const bool fits    = std::ranges::all_of( entry.bindings, [&]( const SavedBinding & binding ) { return ( binding.kind == SavedBindingKind::Value ) == isState; } );
  if ( !fits ) {
    configMessages_.push_back( std::format( "Saved controls: ignoring the bindings of '{}', which are not {}'s; keeping its defaults.", name, isState ? "a state" : "an action" ) );
    return;
  }

  // Through the public calls, so a creation during dispatch defers them, still ahead of the game's mappings.
  ClearBindings( input );
  for ( const SavedBinding & binding : entry.bindings )
    if ( isState )
      Bind( input, StateBinding{ .control = binding.control, .value = binding.value } );
    else
      Bind( input, ActionBinding{ .control = binding.control, .trigger = binding.kind == SavedBindingKind::Release ? Trigger::Released : Trigger::Pressed } );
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

void InputSystem::RunOrDefer( std::move_only_function<void()> call, std::optional<EntityID> entity ) {
  if ( !dispatching_ ) {
    call();
    return;
  }

  // The entity is validated by the caller, so it is alive now. Its mark is released with it, cancelling the call.
  if ( entity && !registry_.HasComponent<PendingMark>( *entity ) )
    pending_.Create( *entity, PendingMark{} );

  deferred_.push_back( DeferredCall{ .entity = entity, .run = std::move( call ) } );
}

void InputSystem::ApplyDeferred() {
  if ( deferred_.empty() ) return;

  // Moved out first so a call that fails cannot leave the rest to run again later.
  auto calls = std::move( deferred_ );
  deferred_.clear();

  // Whatever happens, the entities' marks go once their calls are done, and the calls are no longer applying.
  struct Finish {
    InputSystem &               system;
    std::vector<DeferredCall> & calls;

    ~Finish() {
      system.applying_ = nullptr;
      for ( const DeferredCall & call : calls ) {
        if ( call.entity && system.registry_.HasComponent<PendingMark>( *call.entity ) )
          system.pending_.Destroy( *call.entity );
      }
    }
  };
  applying_         = &calls;
  const auto finish = Finish{ *this, calls };

  for ( DeferredCall & call : calls )
    if ( call.run ) call.run();
}

void InputSystem::CancelCalls( EntityID entity ) {
  // Cancelled rather than erased, as a call may be running in the list being applied.
  const auto cancel = [&]( std::vector<DeferredCall> & calls ) {
    for ( DeferredCall & call : calls )
      if ( call.entity == entity ) {
        call.entity.reset();
        call.run = nullptr;
      }
  };
  cancel( deferred_ );
  if ( applying_ != nullptr ) cancel( *applying_ );
}

void InputSystem::CheckBinding( InputID action, const ActionBinding & binding ) const {
  CheckControl( binding.control );
  if ( binding.trigger != Trigger::Pressed && binding.trigger != Trigger::Released )
    util::Fail( "Actions can only be bound to Pressed or Released." );

  CheckInputKind( action, InputKind::Action );
}

void InputSystem::CheckBinding( InputID state, const StateBinding & binding ) const {
  CheckControl( binding.control );
  CheckInputKind( state, InputKind::State );
}

void InputSystem::MapActionTo( InputID action, ActionBinding binding ) {
  CheckBinding( action, binding );
  RunOrDefer( [this, action, binding] {
    std::vector<ActionBinding> & defaults = defaults_[action].actions;
    if ( !std::ranges::contains( defaults, binding ) )
      defaults.push_back( binding );
    if ( followsDefaults_[action] )
      ApplyBind( action, binding );
  } );
}

void InputSystem::MapStateTo( InputID state, StateBinding binding ) {
  CheckBinding( state, binding );
  RunOrDefer( [this, state, binding] {
    std::vector<StateBinding> & defaults = defaults_[state].states;
    const auto                  found    = std::ranges::find( defaults, binding.control, &StateBinding::control );
    if ( found != defaults.end() )
      found->value = binding.value;
    else
      defaults.push_back( binding );

    // Registered even when not bound now, so IsDown() works on a state's default controls either way.
    TrackSource( SourceOf( binding.control ) );
    if ( followsDefaults_[state] )
      ApplyBind( state, binding );
  } );
}

void InputSystem::ApplyBind( InputID action, const ActionBinding & binding ) {
  std::vector<ActionBinding> & bindings = current_[action].actions;
  if ( std::ranges::contains( bindings, binding ) ) return;

  bindings.push_back( binding );
  actionTargets_[SourceOf( binding.control )].push_back( ActionTarget{ .action = action, .trigger = binding.trigger } );
}

void InputSystem::ApplyBind( InputID state, const StateBinding & binding ) {
  std::vector<StateBinding> & bindings = current_[state].states;
  const auto                  found    = std::ranges::find( bindings, binding.control, &StateBinding::control );
  if ( found != bindings.end() )
    found->value = binding.value;
  else
    bindings.push_back( binding );

  const size_t               source  = SourceOf( binding.control );
  std::vector<StateSource> & sources = inputs_[state].sources;
  const auto                 hot     = std::ranges::find( sources, source, &StateSource::source );
  if ( hot != sources.end() )
    hot->value = binding.value;
  else
    sources.push_back( StateSource{ .source = source, .value = binding.value } );

  TrackSource( source );
}

void InputSystem::ApplyUnbind( InputID input, Control control ) {
  const size_t  source   = SourceOf( control );
  BindingList & bindings = current_[input];
  std::erase_if( bindings.actions, [&]( const ActionBinding & binding ) { return binding.control == control; } );
  std::erase_if( bindings.states, [&]( const StateBinding & binding ) { return binding.control == control; } );
  std::erase_if( actionTargets_[source], [&]( const ActionTarget & target ) { return target.action == input; } );
  std::erase_if( inputs_[input].sources, [&]( const StateSource & state ) { return state.source == source; } );
}

void InputSystem::ApplyClear( InputID input ) {
  BindingList & bindings = current_[input];
  for ( const ActionBinding & binding : bindings.actions )
    std::erase_if( actionTargets_[SourceOf( binding.control )], [&]( const ActionTarget & target ) { return target.action == input; } );

  bindings.actions.clear();
  bindings.states.clear();
  inputs_[input].sources.clear();
}

void InputSystem::ApplyReset( InputID input ) {
  ApplyClear( input );
  followsDefaults_[input] = true;

  // Copied: binding never touches the defaults, but the loop should not depend on that.
  const BindingList defaults = defaults_[input];
  for ( const ActionBinding & binding : defaults.actions )
    ApplyBind( input, binding );
  for ( const StateBinding & binding : defaults.states )
    ApplyBind( input, binding );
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
  if ( !HasComponent( entity ) )
    util::Fail( "Entity {:d} has no input component to subscribe to input {:d}.", entity, input );

  Entry & entry = entries_.GetForEntity( entity );
  if ( std::ranges::contains( entry.subscribed, input ) ) return;

  entry.subscribed.push_back( input );
  SubscribersOf( entry.layer, input ).push_back( entity );
}

void InputSystem::ApplyUnsubscribe( EntityID entity, InputID input ) {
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

  // The current event's recipients are a snapshot, so the entity must be taken out of it: asking whether the entity is
  // alive could not tell it from a new one in the same slot.
  std::ranges::replace( recipients_, std::optional<EntityID>{ entity }, std::optional<EntityID>{} );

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

void InputSystem::ProcessSource( size_t source, bool down, std::array<float, 2> position, WindowID window, std::chrono::nanoseconds timestamp ) {
  // A press of a held key is a repeat, and a release of a key that is not held was pressed before we started.
  if ( heldByEvents_[source] == down ) return;
  heldByEvents_[source] = down;

  // A handler's binding changes are applied after its event, while the source's actions are still going out, and may
  // add or remove some. So the actions to fire are copied first: a binding added or removed while this platform event
  // is delivered counts from the next one. No platform event can be handled during dispatch, so the copy is never
  // in use twice.
  const Trigger trigger = down ? Trigger::Pressed : Trigger::Released;
  firing_.clear();
  for ( const ActionTarget & target : actionTargets_[source] )
    if ( target.trigger == trigger )
      firing_.push_back( target );

  for ( const ActionTarget & target : firing_ )
    Dispatch( InputEvent{ .input = target.action, .trigger = trigger, .value = down ? 1.0f : 0.0f, .position = position, .window = window, .timestamp = timestamp } );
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
      for ( const std::optional<EntityID> & recipient : recipients_ ) {
        // Emptied by OnEntryReleased() if an earlier handler destroyed the entity during this dispatch.
        if ( !recipient ) continue;

        const EntityID   entity    = *recipient;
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

void InputSystem::PlatformHandler::OnKey( WindowID window, Key key, bool down, std::chrono::nanoseconds timestamp ) {
  system_.BeginPlatformEvent();

  // Platform data is not trusted to be valid: unknown codes are ignored rather than failing.
  if ( key == Key::Unknown || static_cast<size_t>( key ) >= KEY_COUNT ) return;

  system_.ProcessSource( static_cast<size_t>( key ), down, std::array<float, 2>{}, window, timestamp );
}

void InputSystem::PlatformHandler::OnMouseButton( WindowID window, MouseButton button, bool down, std::array<float, 2> position, std::chrono::nanoseconds timestamp ) {
  system_.BeginPlatformEvent();
  if ( static_cast<size_t>( button ) >= MOUSE_BUTTON_COUNT ) return;

  system_.ProcessSource( KEY_COUNT + static_cast<size_t>( button ), down, position, window, timestamp );
}

void InputSystem::PlatformHandler::OnMouseMotion( WindowID window, std::array<float, 2> position, std::array<float, 2> delta, std::chrono::nanoseconds timestamp ) {
  system_.BeginPlatformEvent();
  system_.Dispatch( InputEvent{ .input = system_.builtIns_.mouseMotion, .trigger = Trigger::Occurred, .position = position, .vector = delta, .window = window, .timestamp = timestamp } );
}

void InputSystem::PlatformHandler::OnMouseWheel( WindowID window, std::array<float, 2> delta, std::chrono::nanoseconds timestamp ) {
  system_.BeginPlatformEvent();
  system_.Dispatch( InputEvent{ .input = system_.builtIns_.mouseWheel, .trigger = Trigger::Occurred, .vector = delta, .window = window, .timestamp = timestamp } );
}

void InputSystem::PlatformHandler::OnText( WindowID window, std::string_view text, std::chrono::nanoseconds timestamp ) {
  system_.BeginPlatformEvent();

  // The view goes out uncopied: it is valid for this whole call, and the dispatch happens inside it.
  system_.Dispatch( InputEvent{ .input = system_.builtIns_.textInput, .trigger = Trigger::Occurred, .text = text, .window = window, .timestamp = timestamp } );
}

void InputSystem::PlatformHandler::OnQuit( std::chrono::nanoseconds timestamp ) {
  system_.BeginPlatformEvent();
  system_.Dispatch( InputEvent{ .input = system_.builtIns_.quit, .trigger = Trigger::Occurred, .timestamp = timestamp } );
}

void InputSystem::PlatformHandler::OnWindowCloseRequested( WindowID window, std::chrono::nanoseconds timestamp ) {
  system_.BeginPlatformEvent();
  system_.Dispatch( InputEvent{ .input = system_.builtIns_.windowCloseRequested, .trigger = Trigger::Occurred, .window = window, .timestamp = timestamp } );
}

void InputSystem::PlatformHandler::OnWindowResized( WindowID window, std::array<float, 2> size, std::chrono::nanoseconds timestamp ) {
  system_.BeginPlatformEvent();
  system_.Dispatch( InputEvent{ .input = system_.builtIns_.windowResized, .trigger = Trigger::Occurred, .vector = size, .window = window, .timestamp = timestamp } );
}

void InputSystem::PlatformHandler::OnWindowFocus( WindowID window, bool focused, std::chrono::nanoseconds timestamp ) {
  system_.BeginPlatformEvent();
  system_.Dispatch( InputEvent{ .input = system_.builtIns_.windowFocus, .trigger = Trigger::Occurred, .value = focused ? 1.0f : 0.0f, .window = window, .timestamp = timestamp } );
}

}
