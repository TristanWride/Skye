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
// Mapping: actions fire on a mapped key or button being pressed or released (value 1 or 0). A state's value is
// clamp( defaultValue + the values of all held keys and buttons mapped to it, min, max ); it sends Changed only when
// that value actually changes. Key repeats are never new presses.
//
// Layers: every input component belongs to one layer. Events visit layers in priority order, highest first: creation
// order until SetLayerOrder() is called, and layers created later go last. Within a layer, every component subscribed
// to the event's input receives it, in unspecified order. If any of them returns Consume, the rest of that layer still
// receives the event but lower layers do not.
//
// Dispatch: Update() takes the service's frame and handles its raw events in order. Each raw event can produce several
// input events (its actions first, then its states); each is delivered to every layer before the next. Inside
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
// - NewAction() and NewState() take effect at once. Update() may not be called.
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
    float                    value        = 0.0f; // Current clamped value, for states.
    std::vector<StateSource> sources;             // For states.
  };

  struct ActionBinding {
    InputID action  = 0;
    Trigger trigger = Trigger::Pressed;
  };

  // What one key or button is mapped to.
  struct SourceBindings {
    std::vector<ActionBinding> actions;
    std::vector<InputID>       states;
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
  EntityRegistry &                             registry_;
  InputService &                               service_;
  ComponentStorage<Entry>                      entries_;
  IDAllocator<InputID>                         inputIDs_{ 1 };
  IDAllocator<InputLayerID>                    layerIDs_{ 1 };
  std::vector<Input>                           inputs_;          // Indexed by InputID; [0] unused.
  std::vector<Layer>                           layers_;          // Indexed by InputLayerID; [0] unused.
  std::vector<InputLayerID>                    layerOrder_;      // Highest priority first.
  size_t                                       layerCount_{ 0 }; // Including layers whose creation is deferred.
  std::array<SourceBindings, SOURCE_COUNT>     bindings_;
  std::array<bool, SOURCE_COUNT>               down_{};
  InputFrame                                   frame_;
  std::vector<InputEvent>                      events_;     // Input events produced by the current raw event.
  std::vector<EntityID>                        recipients_; // Copy of one layer's subscribers for the current event.
  std::vector<std::unique_ptr<InputComponent>> released_;   // Components destroyed during dispatch, deleted after it.
  std::vector<DeferredCall>                    deferred_;
  bool                                         dispatching_{ false };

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

  // Adds value to the state while the key is held, replacing any value this key already had for it. If the key is
  // already held, the state's value changes at once without a Changed event. Fails if the key is Unknown or out of
  // range, or the ID is not a state.
  void MapState( Key key, InputID state, float value );

  // Adds value to the state while the button is held. Behaves and fails as MapState( Key, ... ) does.
  void MapState( MouseButton button, InputID state, float value );

  // Returns the state's current value. Fails if the ID is not a state.
  [[nodiscard]] float State( InputID state ) const;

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

  // Takes the service's frame and delivers its events. Call once per frame. Fails if called during dispatch.
  void Update();

  // Returns whether the key is held, as of the raw event being handled during dispatch.
  [[nodiscard]] bool IsDown( Key key ) const;

  // Returns whether the button is held, as of the raw event being handled during dispatch.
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

  // Records a state binding and recomputes the state's value.
  void ApplyMapState( size_t source, InputID state, float value );

  // Recomputes a state's clamped value from its held sources and returns it.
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

  // Turns one raw event into input events and delivers them.
  void ProcessRawEvent( const RawInputEvent & raw );

  // Delivers one input event to the layers, then applies deferred calls.
  void Dispatch( const InputEvent & event );
};

}
