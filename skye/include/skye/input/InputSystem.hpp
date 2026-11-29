#pragma once

#include "skye/ComponentStorage.hpp"
#include "skye/Config.hpp"
#include "skye/Entity.hpp"
#include "skye/EntityID.hpp"
#include "skye/IDAllocator.hpp"
#include "skye/MenuText.hpp"
#include "skye/WindowID.hpp"
#include "skye/input/InputBinding.hpp"
#include "skye/input/InputCodes.hpp"
#include "skye/input/InputEvent.hpp"
#include "skye/input/InputService.hpp"
#include "skye/input/PlatformEventHandler.hpp"
#include "skye/input/PlatformKey.hpp"
#include "skye/input/SavedBindings.hpp"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <initializer_list>
#include <memory>
#include <optional>
#include <span>
#include <string>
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
//   input.PollStates( key, now );                                    // Once per frame, after the frame's events.
//
// PollStates() goes after the events so that the platform's key state is current. Tests drive it through
// testing::InputDriver.
//
// Every input has a MenuText: a stable, unique name (its key, which saved controls use, and which helps debugging) and
// the description controls menus show (its label, with '.' between menu subsections). The names are cold data, kept
// apart from everything events and polling use and only looked at by menus, settings files and debugging; everything
// else refers to inputs by InputID.
//
// Inputs come in three kinds, all subscribed to by InputID and delivered the same way:
// - Actions fire on a mapped key or button being pressed or released (Pressed with value 1, Released with value 0),
//   as the platform event is handled. Key repeats are never new presses. Actions carry the platform event's window,
//   and those fired by a mouse button carry the mouse position. Actions exist only as events: nothing records that
//   one fired.
// - States come from polling: MapState() registers its key or button with the service for polling, and each
//   PollStates() sets each state's value to clamp( defaultValue + the values of all its mapped keys and buttons that
//   the service reports held, min, max ). A state sends at most one Changed per PollStates(), stamped with the
//   time PollStates() was given (the frame's time on the Clock's time base), and only if its value differs from the
//   previous PollStates()'s. So a key pressed and released between two PollStates() fires its actions but leaves
//   states unchanged. Changed events carry window 0: a state belongs to no window.
// - Built-in inputs, created with the system, fire Occurred for the platform's other events, as they are handled:
//   MouseMotion() (position and vector, the motion), MouseWheel() (vector: x right, y away from the user),
//   TextInput() (text, a view valid only during the OnInputEvent() call), Quit(), WindowCloseRequested(),
//   WindowResized() (vector, the new size in window coordinates) and WindowFocus() (value 1 on gaining focus, 0 on
//   losing it). Each carries its platform event's window, except Quit(), which carries 0. They cannot be mapped, and
//   are named in the "skye." group ("skye.quit"), so no other input may take those names.
//
// Bindings: each action and state has default bindings and current bindings, and only the current ones fire it. The
// game defines the defaults with MapAction() and MapState(), which also bind them at once while the input follows its
// defaults, as every input does until its current bindings are changed. Controls menus change the current bindings
// with Bind(), Unbind() and ClearBindings(), which stop the input following its defaults, and ResetBindings() and
// ResetAllBindings(), which make it follow them again; none of these touch the defaults. Several inputs may be bound to one control: rebinding one
// input never changes another's bindings, and InputsBoundTo() finds the inputs sharing a control, so a menu can mark
// the conflict. Binding a control to a state registers it with the service for polling; unbinding leaves it
// registered, so IsDown() keeps working. A state's value reflects binding changes from its next poll on.
//
// Saved controls: the system keeps the player's bindings in its config file (CONFIG_NAME, through the ConfigManager),
// one entry per input whose bindings differ from its defaults, keyed by the input's name, its value the bindings as
// SavedBindings.hpp spells them ("character.move_x = d:1, a:-1, right:1"; empty means deliberately unbound). It reads
// the file once, when constructed, and keeps the entries; when an input with an entry's name is created, at any time,
// the saved bindings become its current bindings and it does not follow its defaults, so the game's MapAction() and
// MapState() calls for it only record defaults. Reading never fails and a corrupt file never stops the game: lines
// that do not parse, entries naming a built-in input, unknown controls, malformed bindings and (when the input is
// created) bindings of the wrong kind for it are skipped, keeping that input's defaults, and reported through
// TakeConfigMessages(). Nothing is written until SaveConfig() or RestoreDefaults().
//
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
// - AddComponent, RemoveComponent, Subscribe, Unsubscribe, CreateLayer, SetLayerOrder, MapAction, MapState and the
//   binding changes (Bind, Unbind, ClearBindings, ResetBindings, ResetAllBindings) are deferred: they are checked when
//   called, then applied in call order once the current input event has been delivered, before the next one. Until
//   then the current event carries on as if they had not been called (a component removed by RemoveComponent can
//   still receive it), and IsSubscribed(), HasComponent() and the binding queries report the old state. CreateLayer()
//   returns the new ID at once, usable in other deferred calls. Deferred calls about an entity that is destroyed
//   before they are applied are cancelled when it is destroyed, so they never reach a new entity that gets its ID
//   (which, without generations, cannot be told from it).
//   An action binding added or removed during dispatch counts from the next platform event, even when the current one
//   still has other actions to deliver.
//   A state binding changed during dispatch shows the next time its state is polled: later in the same PollStates()
//   if that state has not been polled yet, otherwise at the next PollStates().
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

  // An action bound to a source, and the trigger that fires it.
  struct ActionTarget {
    InputID action  = 0;
    Trigger trigger = Trigger::Pressed;
  };

  // One input's bindings: an action's are all in actions, a state's in states.
  struct BindingList {
    std::vector<ActionBinding> actions;
    std::vector<StateBinding>  states;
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

  // A saved entry no input has claimed yet.
  struct SavedEntry {
    std::string               name;
    std::vector<SavedBinding> bindings;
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

    void OnKey( WindowID window, Key key, bool down, std::chrono::nanoseconds timestamp ) override;
    void OnMouseButton( WindowID window, MouseButton button, bool down, std::array<float, 2> position, std::chrono::nanoseconds timestamp ) override;
    void OnMouseMotion( WindowID window, std::array<float, 2> position, std::array<float, 2> delta, std::chrono::nanoseconds timestamp ) override;
    void OnMouseWheel( WindowID window, std::array<float, 2> delta, std::chrono::nanoseconds timestamp ) override;
    void OnText( WindowID window, std::string_view text, std::chrono::nanoseconds timestamp ) override;
    void OnQuit( std::chrono::nanoseconds timestamp ) override;
    void OnWindowCloseRequested( WindowID window, std::chrono::nanoseconds timestamp ) override;
    void OnWindowResized( WindowID window, std::array<float, 2> size, std::chrono::nanoseconds timestamp ) override;
    void OnWindowFocus( WindowID window, bool focused, std::chrono::nanoseconds timestamp ) override;
  };

  // A call queued during dispatch. Calls about an entity are cancelled if the entity is destroyed before they run.
  struct DeferredCall {
    std::optional<EntityID>         entity; // The entity the call is about, or nothing.
    std::move_only_function<void()> run;    // Null once cancelled.
  };

  // Marks an entity that has deferred calls queued: its destruction releases the mark, which cancels the calls. An
  // entity's calls cannot rely on asking whether its ID is still alive, as without generations a destroyed entity's
  // slot, reused by a new entity, cannot be told apart.
  struct PendingMark {};

  // Keys first, then mouse buttons.
  static constexpr size_t SOURCE_COUNT = KEY_COUNT + MOUSE_BUTTON_COUNT;

public:
  // The name of the system's config file: config/controls.ini under ConfigManager's default root.
  static constexpr std::string_view CONFIG_NAME = "controls";

  // The keys and labels of the built-in inputs (MouseMotion(), MouseWheel(), TextInput(), Quit(), WindowCloseRequested(),
  // WindowResized() and WindowFocus()), in the reserved "skye" group.
  static constexpr std::string_view MOUSE_MOTION_KEY             = "skye.mouse_motion";
  static constexpr std::string_view MOUSE_MOTION_LABEL           = "Built-in.Mouse Motion";
  static constexpr std::string_view MOUSE_WHEEL_KEY              = "skye.mouse_wheel";
  static constexpr std::string_view MOUSE_WHEEL_LABEL            = "Built-in.Mouse Wheel";
  static constexpr std::string_view TEXT_INPUT_KEY               = "skye.text_input";
  static constexpr std::string_view TEXT_INPUT_LABEL             = "Built-in.Text Input";
  static constexpr std::string_view QUIT_KEY                     = "skye.quit";
  static constexpr std::string_view QUIT_LABEL                   = "Built-in.Quit";
  static constexpr std::string_view WINDOW_CLOSE_REQUESTED_KEY   = "skye.window_close_requested";
  static constexpr std::string_view WINDOW_CLOSE_REQUESTED_LABEL = "Built-in.Window Close Requested";
  static constexpr std::string_view WINDOW_RESIZED_KEY           = "skye.window_resized";
  static constexpr std::string_view WINDOW_RESIZED_LABEL         = "Built-in.Window Resized";
  static constexpr std::string_view WINDOW_FOCUS_KEY             = "skye.window_focus";
  static constexpr std::string_view WINDOW_FOCUS_LABEL           = "Built-in.Window Focus";

private:
  EntityRegistry &                                    registry_;
  InputService &                                      service_;
  ComponentStorage<Entry>                             entries_;
  ComponentStorage<PendingMark>                       pending_;
  IDAllocator<InputID>                                inputIDs_{ 1 };
  IDAllocator<InputLayerID>                           layerIDs_{ 1 };
  std::vector<Input>                                  inputs_;          // Indexed by InputID; [0] unused.
  std::vector<MenuText>                               texts_;           // Cold: names, indexed by InputID; [0] unused.
  std::vector<InputID>                                rebindable_;      // Cold: every action and state, in creation order.
  std::vector<Layer>                                  layers_;          // Indexed by InputLayerID; [0] unused.
  std::vector<InputLayerID>                           layerOrder_;      // Highest priority first.
  size_t                                              layerCount_{ 0 }; // Including layers whose creation is deferred.
  std::vector<InputID>                                states_;          // Every state, in creation order.
  std::vector<BindingList>                            defaults_;        // Cold: indexed by InputID; [0] unused.
  std::vector<BindingList>                            current_;         // Cold: indexed by InputID; [0] unused. actionTargets_ and Input::sources mirror it.
  std::vector<bool>                                   followsDefaults_; // Cold: indexed by InputID; whether mapping also binds.
  std::array<std::vector<ActionTarget>, SOURCE_COUNT> actionTargets_;
  std::array<bool, SOURCE_COUNT>                      tracked_{};      // Registered with the service for polling.
  std::array<bool, SOURCE_COUNT>                      heldByEvents_{}; // From platform events: only filters repeats and stray releases out of actions.
  BuiltIns                                            builtIns_;
  PlatformHandler                                     handler_{ *this };
  std::vector<std::optional<EntityID>>                recipients_; // Copy of one layer's subscribers for the current event; emptied for an entity destroyed during it.
  std::vector<ActionTarget>                           firing_;     // Copy of the actions the current platform event fires.
  std::vector<std::unique_ptr<InputComponent>>        released_;   // Components destroyed during dispatch, deleted after it.
  std::vector<DeferredCall>                           deferred_;
  std::vector<DeferredCall> *                         applying_{ nullptr }; // The calls ApplyDeferred() is running.
  bool                                                dispatching_{ false };
  ConfigHandler                                       config_;         // Cold.
  std::vector<SavedEntry>                             unclaimed_;      // Cold: saved entries for inputs not created yet, in file order.
  std::vector<std::string>                            configMessages_; // Cold: what loading skipped, until taken.

public:
  // Registers the input component type with the registry, creates the built-in inputs and reads the saved controls
  // through the config manager (never failing on their contents). Fails if another InputSystem uses the same registry
  // or config manager. The registry, service and config manager must outlive the system.
  explicit InputSystem( EntityRegistry & registry, InputService & service, ConfigManager & config );

  // Neither copyable nor movable: the registry's release callback points at this system.
  InputSystem( const InputSystem & )             = delete;
  InputSystem & operator=( const InputSystem & ) = delete;
  InputSystem( InputSystem && )                  = delete;
  InputSystem & operator=( InputSystem && )      = delete;

  // Unregisters the input component type, deleting every remaining input component.
  ~InputSystem();

  // Creates an action: an input that fires Pressed or Released events. name is its stable name and description what
  // controls menus show (MenuText's key and label). Fails if they break MenuText's rules or the name is taken.
  [[nodiscard]] InputID NewAction( std::string_view name, std::string_view description );

  // Creates a state: an input with a value, which fires Changed events. Named as NewAction() is. Fails if the names
  // break MenuText's rules, the name is taken, or min > max.
  [[nodiscard]] InputID NewState( std::string_view name, std::string_view description, float defaultValue = 0.0f, float min = -1.0f, float max = 1.0f );

  // Returns the input's name (key) and description (label). Fails if the input is unknown.
  [[nodiscard]] const MenuText & Text( InputID input ) const;

  // Returns the input with the name, or nothing if there is none. Searches every input, so it is meant for loading and
  // saving controls and for debugging, not for code that runs every frame.
  [[nodiscard]] std::optional<InputID> FindInput( std::string_view name ) const;

  // Returns whether the input is an action. Fails if the input is unknown.
  [[nodiscard]] bool IsAction( InputID input ) const;

  // Returns whether the input is a state. Fails if the input is unknown.
  [[nodiscard]] bool IsState( InputID input ) const;

  // Returns every action and state, the inputs players can rebind, in creation order: what a controls menu lists.
  [[nodiscard]] std::span<const InputID> RebindableInputs() const noexcept;

  // Saves the controls: writes an entry for each action and state whose current bindings differ from its defaults (see
  // HasDefaultBindings()), in creation order, then the saved entries no input has claimed yet, replacing the file.
  // Inputs at their defaults are left out, so they get the game's defaults, even changed ones, next time. Reports the
  // current bindings, so deferred changes made during dispatch count only once applied. Returns why if the storage
  // could not write.
  [[nodiscard]] std::expected<void, std::string> SaveConfig();

  // Resets every action's and state's bindings to its defaults (see ResetAllBindings()), forgets the unclaimed saved
  // entries and removes the config file, so the defaults are used from then on, including after a restart. Returns why
  // if the storage could not remove it; the bindings are reset regardless.
  [[nodiscard]] std::expected<void, std::string> RestoreDefaults();

  // Returns the messages about what loading the saved controls skipped since the last call, and forgets them, for
  // the platform layer to log. New ones can appear whenever an input is created.
  [[nodiscard]] std::vector<std::string> TakeConfigMessages();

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

  // Makes the key's press or release fire the action by default: adds the binding to the action's defaults, and binds
  // it now if the action follows its defaults. Mapping the same thing twice does nothing. Fails if the key is Unknown or out of range, the trigger is not
  // Pressed or Released, or the ID is not an action.
  void MapAction( Key key, Trigger trigger, InputID action );

  // Makes the button's press or release fire the action by default. Behaves and fails as MapAction( Key, ... ) does.
  void MapAction( MouseButton button, Trigger trigger, InputID action );

  // Makes the key add value to the state while held, by default: adds the binding to the state's defaults, and binds
  // it now if the state follows its defaults, replacing any value this key already had for it in each. Registers the
  // key for polling either way. The state's
  // value reflects the mapping from the next PollStates() on (with a Changed event if that changes it). Fails if the
  // key is Unknown or out of range, or the ID is not a state.
  void MapState( Key key, InputID state, float value );

  // Makes the button add value to the state while held, by default. Behaves and fails as MapState( Key, ... ) does.
  void MapState( MouseButton button, InputID state, float value );

  // Binds the control to the action, leaving its defaults alone; the action no longer follows them. Binding the same
  // thing twice binds nothing more. Fails if
  // the control is Key::Unknown or out of range, the trigger is not Pressed or Released, or the ID is not an action.
  void Bind( InputID action, ActionBinding binding );

  // Binds the control to the state, replacing any value it already had for it, and registers it for polling, leaving
  // the state's defaults alone; the state no longer follows them. Fails if the control is Key::Unknown or out of range, or the ID is not a state.
  void Bind( InputID state, StateBinding binding );

  // Removes every current binding of the control to the input (both triggers, for an action); the input no longer
  // follows its defaults. Fails if the control is Key::Unknown or out of range, or the input is not an action or a state.
  void Unbind( InputID input, Control control );

  // Removes every current binding of the input, leaving it unbound and no longer following its defaults. Fails if the input is not an action or a state.
  void ClearBindings( InputID input );

  // Replaces the input's current bindings with its defaults, which it follows again. Fails if the input is not an action or a state.
  void ResetBindings( InputID input );

  // Replaces every action's and state's current bindings with its defaults, which each follows again.
  void ResetAllBindings();

  // Returns the action's current bindings, in the order they were bound. Fails if the ID is not an action.
  [[nodiscard]] std::span<const ActionBinding> ActionBindings( InputID action ) const;

  // Returns the state's current bindings, in the order they were bound. Fails if the ID is not a state.
  [[nodiscard]] std::span<const StateBinding> StateBindings( InputID state ) const;

  // Returns the action's default bindings, in the order they were mapped. Fails if the ID is not an action.
  [[nodiscard]] std::span<const ActionBinding> DefaultActionBindings( InputID action ) const;

  // Returns the state's default bindings, in the order they were mapped. Fails if the ID is not a state.
  [[nodiscard]] std::span<const StateBinding> DefaultStateBindings( InputID state ) const;

  // Returns whether the input follows its defaults: true until its current bindings are changed, and again once they are
  // reset. Fails if the input is not an action or a state.
  [[nodiscard]] bool FollowsDefaults( InputID input ) const;

  // Returns whether the input's current bindings are its defaults, in any order, whether or not it follows them. Fails if the input is not an action
  // or a state.
  [[nodiscard]] bool HasDefaultBindings( InputID input ) const;

  // Returns every action and state currently bound to the control, in creation order: more than one means a menu may
  // want to mark a conflict. Fails if the control is Key::Unknown or out of range.
  [[nodiscard]] std::vector<InputID> InputsBoundTo( Control control ) const;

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
  // frame, after the frame's platform events. now is the frame's time on the Clock's time base, which the Changed
  // events carry as their timestamps. Fails if called during dispatch. Only the platform layer and tests hold a
  // PlatformKey.
  void PollStates( PlatformKey key, std::chrono::nanoseconds now );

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
  // Fails if the key is Unknown or out of range.
  static void CheckControl( Key key );

  // Fails if the button is out of range.
  static void CheckControl( MouseButton button );

  // Fails if the control is Key::Unknown or out of range.
  static void CheckControl( Control control );

  // Returns the source index of a key. Fails if the key is Unknown or out of range.
  [[nodiscard]] static size_t SourceOf( Key key );

  // Returns the source index of a button. Fails if the button is out of range.
  [[nodiscard]] static size_t SourceOf( MouseButton button );

  // Returns the source index of a control. Fails if it is Key::Unknown or out of range.
  [[nodiscard]] static size_t SourceOf( Control control );

  // Creates an input of the given kind with its names. Fails if the names break MenuText's rules or the name is taken.
  [[nodiscard]] InputID NewInput( Input data, MenuText text );

  // Returns the input's data. Fails if the ID is not of the given kind.
  [[nodiscard]] const Input & InputOf( InputID input, InputKind kind ) const;

  // Fails if the ID is not a created input, or is not of the given kind.
  void CheckInputKind( InputID input, InputKind kind ) const;

  // Fails if the ID is not a created input.
  void CheckInput( InputID input ) const;

  // Fails if the ID is not an action or a state.
  void CheckRebindable( InputID input ) const;

  // Fails if the ID is not a created layer.
  void CheckLayer( InputLayerID layer ) const;

  // Reads the config file's entries, keeping each valid one until its input is created.
  void LoadConfig();

  // Applies the saved entry for a newly created action or state, if there is one.
  void ClaimSavedBindings( InputID input );

  // Fails if called during dispatch, naming the caller.
  void CheckNotDispatching( std::string_view caller ) const;

  // Starts handling a platform event: fails if called during dispatch, then applies the calls left over from a
  // dispatch that a handler aborted by throwing.
  void BeginPlatformEvent();

  // Runs call now, or after the current event if dispatching. A call about an entity is dropped, if deferred, when the
  // entity is destroyed before it runs.
  void RunOrDefer( std::move_only_function<void()> call, std::optional<EntityID> entity = std::nullopt );

  // Runs every deferred call, in order, skipping the cancelled ones.
  void ApplyDeferred();

  // Cancels the deferred calls about the entity, which has been destroyed.
  void CancelCalls( EntityID entity );

  // Fails unless the binding's control is valid, its trigger is Pressed or Released, and the ID is an action.
  void CheckBinding( InputID action, const ActionBinding & binding ) const;

  // Fails unless the binding's control is valid and the ID is a state.
  void CheckBinding( InputID state, const StateBinding & binding ) const;

  // Checks an action binding, then adds it to the action's defaults and binds it.
  void MapActionTo( InputID action, ActionBinding binding );

  // Checks a state binding, then adds it to the state's defaults and binds it.
  void MapStateTo( InputID state, StateBinding binding );

  // Adds a current action binding, if new.
  void ApplyBind( InputID action, const ActionBinding & binding );

  // Adds or updates a current state binding and registers its source for polling.
  void ApplyBind( InputID state, const StateBinding & binding );

  // Removes the control's current bindings to the input.
  void ApplyUnbind( InputID input, Control control );

  // Removes every current binding of the input.
  void ApplyClear( InputID input );

  // Replaces the input's current bindings with its defaults.
  void ApplyReset( InputID input );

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
  void ProcessSource( size_t source, bool down, std::array<float, 2> position, WindowID window, std::chrono::nanoseconds timestamp );

  // Delivers one input event to the layers, then applies deferred calls.
  void Dispatch( const InputEvent & event );
};

}
