#pragma once

#include "skye/ComponentStorage.hpp"
#include "skye/Entity.hpp"
#include "skye/EntityID.hpp"
#include "skye/IDAllocator.hpp"
#include "skye/Vec2.hpp"
#include "skye/input/InputCodes.hpp"
#include "skye/input/InputEvent.hpp"
#include "skye/input/InputService.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

namespace skye::input {

class InputSystem;

// What an input component did with an event.
enum class InputHandlerResult : uint8_t {
  Continue, // Let the event go on to lower layers.
  Consume,  // Stop the event at this layer (the rest of this layer still gets it).
};

// Base class for an entity's input handling. Game code subclasses it and hands it to InputSystem::AddComponent().
class InputComponent {
public:
  virtual ~InputComponent() = default;

  // Handles one event for an input this component is subscribed to. See InputSystem for what it may do.
  virtual InputHandlerResult OnInputEvent( EntityID self, const InputEvent & event, InputSystem & input ) = 0;
};

// Turns raw device input from an InputService into actions and states, and delivers them to input components.
//
// Actions come from the service's ordered raw events: they fire on a mapped key or button being pressed or released
// (value 1 or 0). Key repeats are never new presses. Besides being delivered as events, actions can be polled:
// WasPressed() and WasReleased() report whether an action fired that way during the latest Update(), whether or not
// any component received the event.
//
// States come from polling: MapState() registers its key or button with the service for polling, and once per
// Update() each state's value becomes clamp( defaultValue + the values of all its mapped keys and buttons that the
// service reports held, min, max ). A state sends at most one Changed per Update(), after the frame's action events,
// and only if its value differs from the previous Update()'s. So a key pressed and released between two updates fires
// its actions but leaves states unchanged.
// IsDown() polls the service too, for keys and buttons registered through MapState() or TrackForPolling().
//
// Layers: every input component belongs to one layer. Events visit layers in priority order, highest first: creation
// order until SetLayerOrder() is called, and layers created later go last. Within a layer, every component subscribed
// to the event's input receives it, in unspecified order. If any of them returns Consume, the rest of that layer still
// receives the event but lower layers do not.
//
// Dispatch: Update() takes the service's frame and polls every state, so State() already returns this frame's values
// while the actions are delivered. It then delivers the actions of each raw event in order, then the states' Changed
// events in the order the states were created. Each input event is delivered to every layer before the next. Inside
// OnInputEvent, handlers may change their own data, queue EventSystem events, call the queries below and destroy
// entities through the registry:
// - A destroyed entity's component receives no further events. Its object is deleted only once the current event's
//   dispatch ends, so a handler may destroy its own entity and keep running until it returns.
// - AddComponent, RemoveComponent, Subscribe, Unsubscribe, CreateLayer, SetLayerOrder, MapAction and MapState are
//   deferred: they are checked when called, then applied in call order once the current input event has been
//   delivered, before the next one. Until then the current event carries on as if they had not been called (a
//   component removed by RemoveComponent can still receive it), and IsSubscribed() and HasComponent() report the
//   old state. CreateLayer() returns the new ID at once, usable in other deferred calls. Deferred calls about an
//   entity that is destroyed before they are applied are dropped.
//   A MapState() made during dispatch shows in state values from the next Update(), since states are polled before
//   any event goes out.
// - NewAction(), NewState() and TrackForPolling() take effect at once. Update() may not be called.
//
// Input components are stored in a ComponentStorage registered with the registry, so EntityRegistry::DestroyEntity()
// deletes them. One input component per entity. The registry and service must outlive the system.
// Not thread-safe.
class InputSystem {
private:
  enum class InputKind : uint8_t {
    Action,
    State
  };

  // A key or button mapped to a state, and the value it adds while held.
  struct StateSource {
    size_t source = 0;
    float  value  = 0.0f;
  };

  struct Input {
    InputKind                kind         = InputKind::Action;
    float                    defaultValue = 0.0f;
    float                    min          = 0.0f;
    float                    max          = 0.0f;
    float                    value        = 0.0f;  // Current clamped value, for states.
    std::vector<StateSource> sources;              // For states.
    uint64_t                 pressedOnUpdate  = 0; // For actions: the latest Update() that fired Pressed (0 for none).
    uint64_t                 releasedOnUpdate = 0; // For actions: the latest Update() that fired Released (0 for none).
  };

  struct ActionBinding {
    InputID action  = 0;
    Trigger trigger = Trigger::Pressed;
  };

  struct Layer {
    // Subscribed entities, indexed by InputID. Grown on demand.
    std::vector<std::vector<EntityID>> subscribers;
  };

  // The stored input component: the handler, its layer and the inputs it is subscribed to.
  struct Entry {
    std::unique_ptr<InputComponent> component;
    InputLayerID                    layer = 0;
    std::vector<InputID>            subscribed;
  };

  using DeferredCall = std::move_only_function<void()>;

  // Keys first, then mouse buttons.
  static constexpr size_t SOURCE_COUNT = KEY_COUNT + MOUSE_BUTTON_COUNT;

private:
  EntityRegistry &                                     registry_;
  InputService &                                       service_;
  ComponentStorage<Entry>                              entries_;
  IDAllocator<InputID>                                 inputIDs_{ 1 };
  IDAllocator<InputLayerID>                            layerIDs_{ 1 };
  std::vector<Input>                                   inputs_;          // Indexed by InputID; [0] unused.
  std::vector<Layer>                                   layers_;          // Indexed by InputLayerID; [0] unused.
  std::vector<InputLayerID>                            layerOrder_;      // Highest priority first.
  size_t                                               layerCount_{ 0 }; // Including layers whose creation is deferred.
  std::vector<InputID>                                 states_;          // Every state, in creation order.
  std::array<std::vector<ActionBinding>, SOURCE_COUNT> actionBindings_;
  std::array<bool, SOURCE_COUNT>                       tracked_{};      // Registered with the service for polling.
  std::array<bool, SOURCE_COUNT>                       heldByEvents_{}; // From raw events: only filters repeats and stray releases out of actions.
  InputFrame                                           frame_;
  std::vector<InputEvent>                              events_;      // Input events produced by the current raw event.
  std::vector<InputEvent>                              stateEvents_; // Changed events produced by polling this frame.
  std::vector<EntityID>                                recipients_;  // Copy of one layer's subscribers for the current event.
  std::vector<std::unique_ptr<InputComponent>>         released_;    // Components destroyed during dispatch, deleted after it.
  std::vector<DeferredCall>                            deferred_;
  uint64_t                                             updates_{ 0 }; // Update() calls so far, numbering them from 1.
  bool                                                 dispatching_{ false };

public:
  // Registers the input component type with the registry. Fails if another InputSystem uses the same registry.
  explicit InputSystem( EntityRegistry & registry, InputService & service );

  // Neither copyable nor movable: the registry's release callback points at this system.
  InputSystem( const InputSystem & )             = delete;
  InputSystem & operator=( const InputSystem & ) = delete;
  InputSystem( InputSystem && )                  = delete;
  InputSystem & operator=( InputSystem && )      = delete;

  // Unregisters the input component type, deleting every remaining input component.
  ~InputSystem();

  // Creates an action: an input that fires Pressed or Released events.
  [[nodiscard]] InputID NewAction();

  // Creates a state: an input with a value, which fires Changed events. Fails if min > max.
  [[nodiscard]] InputID NewState( float defaultValue = 0.0f, float min = -1.0f, float max = 1.0f );

  // Fires the action when the key is pressed or released. Mapping the same thing twice does nothing. Fails if the key
  // is Unknown or out of range, the trigger is Changed, or the ID is not an action.
  void MapAction( Key key, Trigger trigger, InputID action );

  // Fires the action when the button is pressed or released. Fails as MapAction( Key, ... ) does.
  void MapAction( MouseButton button, Trigger trigger, InputID action );

  // Adds value to the state while the key is held, replacing any value this key already had for it, and registers the
  // key for polling. The state's value reflects the mapping from the next Update() on (with a Changed event if that
  // changes it). Fails if the key is Unknown or out of range, or the ID is not a state.
  void MapState( Key key, InputID state, float value );

  // Adds value to the state while the button is held. Behaves and fails as MapState( Key, ... ) does.
  void MapState( MouseButton button, InputID state, float value );

  // Returns the state's value as of the latest Update() (its clamped default before the first). Fails if the ID is not
  // a state.
  [[nodiscard]] float State( InputID state ) const;

  // Returns whether the action fired Pressed at least once during the latest Update() (so far, when called during
  // dispatch). Fails if the ID is not an action.
  [[nodiscard]] bool WasPressed( InputID action ) const;

  // Returns whether the action fired Released at least once during the latest Update() (so far, when called during
  // dispatch). Fails if the ID is not an action.
  [[nodiscard]] bool WasReleased( InputID action ) const;

  // Creates a layer with the lowest priority so far.
  [[nodiscard]] InputLayerID CreateLayer();

  // Sets the layers' priority, highest first. Fails unless order lists every created layer exactly once.
  void SetLayerOrder( std::span<const InputLayerID> order );

  // Sets the layers' priority, highest first. Fails unless order lists every created layer exactly once.
  void SetLayerOrder( std::initializer_list<InputLayerID> order );

  // Returns the layers in priority order, highest first.
  [[nodiscard]] std::span<const InputLayerID> LayerOrder() const noexcept;

  // Gives the entity an input component in the layer, subscribed to the inputs. Fails if the layer or an input is
  // unknown, the component is null, the entity is not alive, or (when applied) it already has an input component.
  void AddComponent( InputLayerID layer, EntityID entity, std::unique_ptr<InputComponent> component, std::span<const InputID> subscribed );

  // Gives the entity an input component in the layer, subscribed to the inputs. Fails as the span overload does.
  void AddComponent( InputLayerID layer, EntityID entity, std::unique_ptr<InputComponent> component, std::initializer_list<InputID> subscribed );

  // Deletes the entity's input component. Fails if the entity has none.
  void RemoveComponent( EntityID entity );

  // Returns whether the entity has an input component.
  [[nodiscard]] bool HasComponent( EntityID entity ) const;

  // Returns the entity's input component, or null if it has none.
  [[nodiscard]] InputComponent * FindComponent( EntityID entity ) const;

  // Subscribes the entity's component to an input. Does nothing if already subscribed. Fails if the input is
  // unknown or (when applied) the entity has no input component.
  void Subscribe( EntityID entity, InputID input );

  // Unsubscribes the entity's component from an input. Does nothing if not subscribed. Fails as Subscribe() does.
  void Unsubscribe( EntityID entity, InputID input );

  // Returns whether the entity's component is subscribed to the input (false if it has no input component).
  [[nodiscard]] bool IsSubscribed( EntityID entity, InputID input ) const;

  // Takes the service's frame, polls the states and delivers the frame's events. Call once per frame. Fails if called
  // during dispatch.
  void Update();

  // Registers the key with the service for polling, so IsDown() can be asked about it. Registering twice does nothing.
  // Fails if the key is Unknown or out of range.
  void TrackForPolling( Key key );

  // Registers the button with the service for polling. Registering twice does nothing. Fails if it is out of range.
  void TrackForPolling( MouseButton button );

  // Returns whether the key is registered for polling, by TrackForPolling() or MapState().
  [[nodiscard]] bool IsTracked( Key key ) const;

  // Returns whether the button is registered for polling, by TrackForPolling() or MapState().
  [[nodiscard]] bool IsTracked( MouseButton button ) const;

  // Returns whether the service reports the key held now (not as of a particular raw event). Fails if the key is not
  // registered for polling.
  [[nodiscard]] bool IsDown( Key key ) const;

  // Returns whether the service reports the button held now. Fails if the button is not registered for polling.
  [[nodiscard]] bool IsDown( MouseButton button ) const;

  // Returns the service's current mouse position.
  [[nodiscard]] Vec2 MousePosition() const;

  // Returns the mouse motion in the current frame.
  [[nodiscard]] Vec2 MouseDelta() const noexcept;

  // Returns the wheel scrolling in the current frame.
  [[nodiscard]] Vec2 WheelDelta() const noexcept;

  // Returns the UTF-8 text typed in the current frame. Valid until the next Update().
  [[nodiscard]] std::string_view Text() const noexcept;

  // Changes how the cursor behaves, through the service.
  void SetCursorMode( CursorMode mode );

  // Returns the service's cursor mode.
  [[nodiscard]] CursorMode CurrentCursorMode() const;

  // Starts reporting typed text, through the service.
  void StartTextInput();

  // Stops reporting typed text, through the service.
  void StopTextInput();

  // Returns whether the service is reporting typed text.
  [[nodiscard]] bool IsTextInputActive() const;

private:
  // Returns the source index of a key. Fails if the key is Unknown or out of range.
  [[nodiscard]] static size_t SourceOf( Key key );

  // Returns the source index of a button. Fails if the button is out of range.
  [[nodiscard]] static size_t SourceOf( MouseButton button );

  // Returns the input's data. Fails if the ID is not of the given kind.
  [[nodiscard]] const Input & InputOf( InputID input, InputKind kind ) const;

  // Fails if the ID is not a created input.
  void CheckInput( InputID input ) const;

  // Fails if the ID is not a created layer.
  void CheckLayer( InputLayerID layer ) const;

  // Runs call now, or after the current event if dispatching.
  void RunOrDefer( DeferredCall call );

  // Runs every deferred call, in order.
  void ApplyDeferred();

  // Checks and maps an action to a source.
  void MapActionTo( size_t source, Trigger trigger, InputID action );

  // Checks and maps a state to a source.
  void MapStateTo( size_t source, InputID state, float value );

  // Records an action binding, if new.
  void ApplyMapAction( size_t source, Trigger trigger, InputID action );

  // Records a state binding and registers its source for polling.
  void ApplyMapState( size_t source, InputID state, float value );

  // Registers a source with the service for polling, if not already registered.
  void TrackSource( size_t source );

  // Asks the service whether a source is held. Fails if the source is not registered.
  [[nodiscard]] bool PollSource( size_t source ) const;

  // Recomputes a state's clamped value from the service and returns it.
  float RecomputeState( InputID state );

  // Stores the component and adds its subscriptions.
  void ApplyAddComponent( InputLayerID layer, EntityID entity, std::unique_ptr<InputComponent> component, std::vector<InputID> subscribed );

  // Adds the subscription to the entity's layer.
  void ApplySubscribe( EntityID entity, InputID input );

  // Removes the subscription from the entity's layer.
  void ApplyUnsubscribe( EntityID entity, InputID input );

  // Removes every subscription of the entry from its layer.
  void Unlink( EntityID entity, const Entry & entry );

  // Release hook: unlinks a component whose entity is being destroyed, keeping its object alive during dispatch.
  void OnEntryReleased( EntityID entity, Entry & entry );

  // Returns the layer's subscriber list for an input, growing it if needed.
  [[nodiscard]] std::vector<EntityID> & SubscribersOf( InputLayerID layer, InputID input );

  // Turns one raw event into action events and delivers them.
  void ProcessRawEvent( const RawInputEvent & raw );

  // Delivers one input event to the layers, then applies deferred calls.
  void Dispatch( const InputEvent & event );
};

}
