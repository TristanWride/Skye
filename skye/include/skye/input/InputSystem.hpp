#pragma once

#include "skye/ComponentStorage.hpp"
#include "skye/Entity.hpp"
#include "skye/EntityID.hpp"
#include "skye/IDAllocator.hpp"
#include "skye/WindowID.hpp"
#include "skye/input/InputCodes.hpp"
#include "skye/input/InputEvent.hpp"
#include "skye/input/InputService.hpp"
#include "skye/input/PlatformEventHandler.hpp"
#include "skye/input/PlatformKey.hpp"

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

// Turns platform events from an InputService into input events, and delivers them to input components as they
// happen. Nothing is buffered: events are pushed in, and each platform event's input events are delivered before the
// call that handed it over returns. The platform layer (Skye's app runner, never game code) drives it, which the
// PlatformKey passkey enforces:
//
//   service.HandleEvent( platformEvent, input.EventHandler( key ) ); // For each platform event, as it arrives.
//   input.PollStates( key );                                         // Once per frame, after the frame's events.
//
// PollStates() goes after the events so that the platform's key state is current. Tests drive it through
// testing::InputDriver.
//
// Inputs come in three kinds, all subscribed to by InputID and delivered the same way:
// - Actions fire on a mapped key or button being pressed or released (Pressed with value 1, Released with value 0),
//   as the platform event is handled. Key repeats are never new presses. Actions carry the platform event's window,
//   and those fired by a mouse button carry the mouse position. Actions exist only as events: nothing records that
//   one fired.
// - States come from polling: MapState() registers its key or button with the service for polling, and each
//   PollStates() sets each state's value to clamp( defaultValue + the values of all its mapped keys and buttons that
//   the service reports held, min, max ). A state sends at most one Changed per PollStates(), stamped with the
//   service's Now(), and only if its value differs from the previous PollStates()'s. So a key pressed and released
//   between two PollStates() fires its actions but leaves states unchanged. Changed events carry window 0: a state
//   belongs to no window.
// - Built-in inputs, created with the system, fire Occurred for the platform's other events, as they are handled:
//   MouseMotion() (position and vector, the motion), MouseWheel() (vector: x right, y away from the user),
//   TextInput() (text, a view valid only during the OnInputEvent() call), Quit(), WindowCloseRequested(),
//   WindowResized() (vector, the new size in window coordinates) and WindowFocus() (value 1 on gaining focus, 0 on
//   losing it). Each carries its platform event's window, except Quit(), which carries 0. They cannot be mapped.
// IsDown(), MousePosition() and MouseFocusWindow() ask the service, which reads the platform's current state. During
// an event that state may already be ahead of the event being delivered. IsDown() needs the key or button registered
// through MapState() or TrackForPolling(). Cursor mode and text input are per window and go to the service.
//
// Layers: every input component belongs to one layer. Events visit layers in priority order, highest first: creation
// order until SetLayerOrder() is called, and layers created later go last. Within a layer, every component subscribed
// to the event's input receives it, in unspecified order. If any of them returns Consume, the rest of that layer still
// receives the event but lower layers do not.
//
// Dispatch: events are delivered as they are produced and never kept afterwards. A platform event's actions go out
// one by one in mapping order. PollStates() polls the states in the order they were created, delivering each
// state's Changed as soon as it is polled, so during a state's Changed, State() returns the new values of states
// created before it and the previous ones of states created after it; while a platform event is handled, State()
// returns the values from the latest PollStates(). Each input event is delivered to every layer before the next.
// Inside OnInputEvent, handlers may change their own data, queue EventSystem events, call the queries below and
// destroy entities through the registry:
// - A destroyed entity's component receives no further events. Its object is deleted only once the current event's
//   dispatch ends, so a handler may destroy its own entity and keep running until it returns.
// - AddComponent, RemoveComponent, Subscribe, Unsubscribe, CreateLayer, SetLayerOrder, MapAction and MapState are
//   deferred: they are checked when called, then applied in call order once the current input event has been
//   delivered, before the next one. Until then the current event carries on as if they had not been called (a
//   component removed by RemoveComponent can still receive it), and IsSubscribed() and HasComponent() report the
//   old state. CreateLayer() returns the new ID at once, usable in other deferred calls. Deferred calls about an
//   entity that is destroyed before they are applied are dropped.
//   A MapAction() made during dispatch fires from the next platform event, even when the current one still has other
//   actions to deliver.
//   A MapState() made during dispatch shows the next time its state is polled: later in the same PollStates() if that
//   state has not been polled yet, otherwise at the next PollStates().
// - NewAction(), NewState() and TrackForPolling() take effect at once, but a state created during a PollStates() is
//   first polled at the next one. PollStates() may not be called and no platform event may be handled (pushed
//   through EventHandler()): both fail.
//
// Input components are stored in a ComponentStorage registered with the registry, so EntityRegistry::DestroyEntity()
// deletes them. One input component per entity. The registry and service must outlive the system.
// Not thread-safe.
class InputSystem {
private:
  enum class InputKind : uint8_t {
    Action,
    State,
    BuiltIn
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

  // The built-in inputs' IDs.
  struct BuiltIns {
    InputID mouseMotion          = 0;
    InputID mouseWheel           = 0;
    InputID textInput            = 0;
    InputID quit                 = 0;
    InputID windowCloseRequested = 0;
    InputID windowResized        = 0;
    InputID windowFocus          = 0;
  };

  // Receives the service's platform events for the system, keeping the callbacks out of InputSystem's public API.
  class PlatformHandler final : public PlatformEventHandler {
  private:
    InputSystem & system_;

  public:
    explicit PlatformHandler( InputSystem & system ) noexcept;

    void OnKey( WindowID window, Key key, bool down, uint64_t timestamp ) override;
    void OnMouseButton( WindowID window, MouseButton button, bool down, std::array<float, 2> position, uint64_t timestamp ) override;
    void OnMouseMotion( WindowID window, std::array<float, 2> position, std::array<float, 2> delta, uint64_t timestamp ) override;
    void OnMouseWheel( WindowID window, std::array<float, 2> delta, uint64_t timestamp ) override;
    void OnText( WindowID window, std::string_view text, uint64_t timestamp ) override;
    void OnQuit( uint64_t timestamp ) override;
    void OnWindowCloseRequested( WindowID window, uint64_t timestamp ) override;
    void OnWindowResized( WindowID window, std::array<float, 2> size, uint64_t timestamp ) override;
    void OnWindowFocus( WindowID window, bool focused, uint64_t timestamp ) override;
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
  std::array<bool, SOURCE_COUNT>                       heldByEvents_{}; // From platform events: only filters repeats and stray releases out of actions.
  BuiltIns                                             builtIns_;
  PlatformHandler                                      handler_{ *this };
  std::vector<EntityID>                                recipients_; // Copy of one layer's subscribers for the current event.
  std::vector<std::unique_ptr<InputComponent>>         released_;   // Components destroyed during dispatch, deleted after it.
  std::vector<DeferredCall>                            deferred_;
  bool                                                 dispatching_{ false };

public:
  // Registers the input component type with the registry and creates the built-in inputs. Fails if another
  // InputSystem uses the same registry.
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

  // Returns the built-in input fired by mouse motion, with the new position and the motion.
  [[nodiscard]] InputID MouseMotion() const noexcept;

  // Returns the built-in input fired by wheel scrolling, with the scrolling: x right, y away from the user.
  [[nodiscard]] InputID MouseWheel() const noexcept;

  // Returns the built-in input fired by typed text while text input is active, with a view of the UTF-8 text.
  [[nodiscard]] InputID TextInput() const noexcept;

  // Returns the built-in input fired when the user or the system asks the application to quit, for example by closing
  // its last window. It carries window 0.
  [[nodiscard]] InputID Quit() const noexcept;

  // Returns the built-in input fired when the user asks for a window to close, for example with its close button. The
  // window stays open until the application closes it.
  [[nodiscard]] InputID WindowCloseRequested() const noexcept;

  // Returns the built-in input fired when a window is resized, with its new size in window coordinates.
  [[nodiscard]] InputID WindowResized() const noexcept;

  // Returns the built-in input fired when a window gains (value 1) or loses (value 0) keyboard focus.
  [[nodiscard]] InputID WindowFocus() const noexcept;

  // Fires the action when the key is pressed or released. Mapping the same thing twice does nothing. Fails if the key
  // is Unknown or out of range, the trigger is not Pressed or Released, or the ID is not an action.
  void MapAction( Key key, Trigger trigger, InputID action );

  // Fires the action when the button is pressed or released. Fails as MapAction( Key, ... ) does.
  void MapAction( MouseButton button, Trigger trigger, InputID action );

  // Adds value to the state while the key is held, replacing any value this key already had for it, and registers the
  // key for polling. The state's value reflects the mapping from the next PollStates() on (with a Changed event if
  // that changes it). Fails if the key is Unknown or out of range, or the ID is not a state.
  void MapState( Key key, InputID state, float value );

  // Adds value to the state while the button is held. Behaves and fails as MapState( Key, ... ) does.
  void MapState( MouseButton button, InputID state, float value );

  // Returns the state's value as of the latest PollStates() (its clamped default before the first). Fails if the ID
  // is not a state.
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

  // Returns the handler the platform layer passes to the service with each platform event. Each of its callbacks
  // delivers the input events the platform event produces before returning, and fails if called during dispatch. Only
  // the platform layer and tests hold a PlatformKey.
  [[nodiscard]] PlatformEventHandler & EventHandler( PlatformKey key ) noexcept;

  // Polls every state and delivers a Changed for each whose value changed. The platform layer calls it once per
  // frame, after the frame's platform events. Fails if called during dispatch. Only the platform layer and tests hold
  // a PlatformKey.
  void PollStates( PlatformKey key );

  // Registers the key with the service for polling, so IsDown() can be asked about it. Registering twice does nothing.
  // Fails if the key is Unknown or out of range.
  void TrackForPolling( Key key );

  // Registers the button with the service for polling. Registering twice does nothing. Fails if it is out of range.
  void TrackForPolling( MouseButton button );

  // Returns whether the key is registered for polling, by TrackForPolling() or MapState().
  [[nodiscard]] bool IsTracked( Key key ) const;

  // Returns whether the button is registered for polling, by TrackForPolling() or MapState().
  [[nodiscard]] bool IsTracked( MouseButton button ) const;

  // Returns whether the service reports the key held now (not as of a particular platform event). Fails if the key is
  // not registered for polling.
  [[nodiscard]] bool IsDown( Key key ) const;

  // Returns whether the service reports the button held now. Fails if the button is not registered for polling.
  [[nodiscard]] bool IsDown( MouseButton button ) const;

  // Returns the service's current mouse position, in the coordinates of the window under the mouse.
  [[nodiscard]] std::array<float, 2> MousePosition() const;

  // Returns the window under the mouse, from the service, or 0 if there is none.
  [[nodiscard]] WindowID MouseFocusWindow() const;

  // Changes how the cursor behaves over the window, through the service. Fails if the window is not open.
  void SetCursorMode( WindowID window, CursorMode mode );

  // Returns the window's cursor mode, from the service. Fails if the window is not open.
  [[nodiscard]] CursorMode CurrentCursorMode( WindowID window ) const;

  // Starts reporting text typed in the window through TextInput(), through the service. Fails if the window is not
  // open.
  void StartTextInput( WindowID window );

  // Stops reporting text typed in the window, through the service. Fails if the window is not open.
  void StopTextInput( WindowID window );

  // Returns whether the service is reporting text typed in the window. Fails if the window is not open.
  [[nodiscard]] bool IsTextInputActive( WindowID window ) const;

private:
  // Returns the source index of a key. Fails if the key is Unknown or out of range.
  [[nodiscard]] static size_t SourceOf( Key key );

  // Returns the source index of a button. Fails if the button is out of range.
  [[nodiscard]] static size_t SourceOf( MouseButton button );

  // Creates an input of the given kind.
  [[nodiscard]] InputID NewInput( Input data );

  // Returns the input's data. Fails if the ID is not of the given kind.
  [[nodiscard]] const Input & InputOf( InputID input, InputKind kind ) const;

  // Fails if the ID is not a created input.
  void CheckInput( InputID input ) const;

  // Fails if the ID is not a created layer.
  void CheckLayer( InputLayerID layer ) const;

  // Fails if called during dispatch, naming the caller.
  void CheckNotDispatching( std::string_view caller ) const;

  // Starts handling a platform event: fails if called during dispatch, then applies the calls left over from a
  // dispatch that a handler aborted by throwing.
  void BeginPlatformEvent();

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

  // Turns a key or button transition into action events, delivering each as it is produced.
  void ProcessSource( size_t source, bool down, std::array<float, 2> position, WindowID window, uint64_t timestamp );

  // Delivers one input event to the layers, then applies deferred calls.
  void Dispatch( const InputEvent & event );
};

}
