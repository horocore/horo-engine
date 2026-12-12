# Input Architecture

## Purpose

This document defines platform input collection, frame snapshots, action
mapping, editor and gameplay routing, focus, capture, modal exclusivity,
rebinding, and deterministic simulation consumption.

## Core Decisions

- Platform events are normalized into immutable input snapshots.
- Raw device state and semantic actions are separate layers.
- Input routing follows explicit interaction scopes and focus ownership.
- Editor modals block workspace and gameplay command handling before handlers
  execute.
- Fixed simulation consumes tick-assigned input commands, not mutable live
  device state.
- Bindings are typed configuration with conflict validation.
- Input is not distributed through the general process data bus.
- Gamepad input is a first-class runtime input device, not an optional addon.
- Optional packages may improve gamepad mappings, glyphs, vendor metadata, and
  advanced device features, but common controllers must work without installing
  an external package.

`HoroEngine::InputPresentation` owns portable binding values, their value
validation, and canonical control labels under
`Horo/Runtime/InputPresentation.h`. Widgets link this target for shortcut
labels. Existing consumers of `Horo/Runtime/Input.h` continue to receive the
same declarations and symbols through `HoroEngine::Input`, which owns
collection, routing and profile storage.

The editor shortcut policy builds with the standalone `input` profile. The
workspace supplies focus and capture state. Save has priority, while text or
popup capture leaves Undo, Redo and scene shortcuts unconsumed.

## Layer Model

```text
OS / Window Events
       |
       v
Platform Input Collector
       |
       v
RawInputSnapshot
       |
       v
Input Router + Action Maps
       |
       +-- GUI text/navigation input
       +-- Runtime UI player/viewport contexts
       +-- Editor commands and viewport controls
       +-- Gameplay InputFrame
```

The platform collector owns device state. Consumers receive immutable snapshots
for one frame.

Accessibility sticky modifiers, hold/repeat thresholds and toggle actions are
semantic interpretation in `InputMapping`/router after collection; they never
rewrite physical transitions in `RawInputSnapshot`. Focus loss, disconnect,
binding replacement and context removal release synthetic action state before it
can leak into another context. Gamepad reassignment retires mappings for the
transferred and displaced controllers while preserving other players' toggles.
Confirming the same assignment or removing an unassigned generation leaves the
assignment revision and action state unchanged. Mapping adds no per-event
allocations or unbounded waits. See [Accessibility Architecture](./accessibility-architecture.md).

## Raw Snapshot

```cpp
struct RawInputSnapshot {
    FrameNumber frame;
    KeyboardState keyboard;
    PointerState pointer;
    std::vector<GamepadState> gamepads;
    TextInput text;
    ModifierState modifiers;
    WindowInputState window;
    bool focusLostThisFrame;
};
```

It includes held state and transitions:

- down
- pressed this frame
- released this frame
- repeated text/navigation events where applicable

Scroll, pointer delta, and text input are frame-local values.

`window.focused` records the final state. The collector latches
`focusLostThisFrame` on loss and clears it at the next collection boundary.
A host that supplies snapshots directly must also retain that interruption
when focus returns in the same frame. Rebuild consumers of `RawInputSnapshot`.
Runtime UI cancels pending pointer gestures and keyboard drag alternatives
before interpreting another activation. A fresh action in a subsequent
frame starts with no pending drop. Collected actions commit neutral values
on an interrupted frame. Player ports remain ineligible for that frame, so
a held XR action can generate a fresh edge on the next focused commit.

## Event Collection

Native callbacks update a platform-owned collector or bounded event queue. After
the host polls events, the collector commits one snapshot.

Callbacks do not:

- mutate scene or editor state
- invoke application use cases
- publish one data-bus event per key or pointer movement
- call renderer or GUI business logic

## Action Mapping

```cpp
struct ActionDescriptor {
    ActionId id;
    ActionValueType valueType;
    InputContextId context;
    std::vector<InputBinding> defaultBindings;
};
```

Actions may be digital, one-dimensional, or two-dimensional. Text and IME
composition remain snapshot data for the focused text surface; they are not
encoded as semantic action bindings.

Examples:

```text
editor.save
editor.undo
viewport.orbit
viewport.move
gameplay.move
gameplay.jump
```

Bindings may combine keys, buttons, axes, modifiers, and chords. They use typed
device controls rather than arbitrary display strings.

## Input Contexts

Contexts form an ordered routing stack:

```text
Native Dialog
Modal Child
Modal Root
Focused GUI Widget
Editor Tool Capture
Editor Workspace
Gameplay
Global Non-Mutating Commands
```

The first eligible context may consume an input transition. Held state is still
available only where policy allows it.

Contexts are pushed and removed through RAII tokens. A destroyed tab, modal,
tool, or play session cannot leave an active context behind.

The host can explicitly register a `FocusedGuiWidget` with
`InputContextPropagation::GameplayPassThrough` for non-mutating inspection.
This widget retains its normal priority and exclusive text focus, but its presence
alone does not exclude the existing Gameplay context. All other contexts,
modal/native-dialog barriers, window focus and per-transition consumption still
apply. It cannot admit workspace/tool contexts or grant any gameplay capability.
The ordinary two-argument registration remains Exclusive. This is the central
policy used by the runtime console's explicit pass-through option; adapters must
not bypass `IsContextActive` or read raw input to emulate it.

[ADR-078](../../adr/078-runtime-ui-input-context-and-player-routing.md) specializes
the ADR-073 UI ownership boundary with generation-checked
`RuntimeUiInputContextId` values. Device, input user, local player, logical viewport
and UI context remain distinct identities joined by immutable assignment and
attachment revisions. A context declares one single-player, shared-player, game-
instance or unassigned-join audience plus a typed viewport policy.

In a packaged game, host-critical dialogs, game-instance modals, player/viewport
modals and ordinary UI routes precede their associated gameplay context. In editor
play, native dialogs, editor modals and the focused editor widget/tool precede
Runtime UI; the game UI context is eligible only when its embedded game viewport
owns focus. Runtime UI cannot consume editor shortcuts from an unfocused viewport.

Each action transition is consumed at most once and recorded in an immutable
`InputConsumptionLedger`. Non-exclusive UI blocks only handled transitions;
Viewport, Player and GameInstance exclusive modals block associated lower contexts
even when unhandled, except for a finite host-owned safety/global passthrough list.
Gameplay input frames consume only the ledger-filtered projection for their exact
player/tick mapping.

Runtime UI pointer/focus routing uses the last successfully presented
`UiInteractionSnapshot`, not an unpublished layout. Failed/skipped presentation,
scope or viewport destruction, route replacement, focus/device loss, suspension
and shutdown neutralize the context and release capture. Split-screen players keep
independent focus/capture unless an explicit game-instance modal policy blocks
them. UI actions are typed application/gameplay commands for owner safe points,
not direct ECS mutations from input handlers.

Device assignment changes publish transactionally, neutralize held input/capture
under the old owner and start the new owner from an explicit neutral snapshot.
Per-player/context modality (`KeyboardMouse`, `Gamepad`, `Touch`, `Pen`,
`Accessibility`, `Unknown`) changes only from routing-eligible meaningful evidence
after deadzone/noise filtering. Modality drives presentation/glyphs but never
reassigns a device or grants routing priority.

## Focus And Capture

Focus selects the keyboard and accessibility target. Capture grants a surface
continued pointer delivery during an active gesture.

Capture:

- has one owner
- records the initiating button/pointer
- ends on release, Escape/cancellation, focus loss, modal/native-dialog opening,
  pointer-device loss, owner destruction, context removal, or token destruction
- prevents competing viewport and GUI gestures

Opening a root modal cancels workspace capture, gizmo drag, drag/drop, and
incomplete editor gestures before activating modal scope.

The editor wraps its synchronous project and location folder pickers in
`NativeDialog` RAII contexts. Their destruction restores the preceding context
stack without leaving ambient dialog state behind.

## Modal Exclusivity

While `EditorInteractionScopeKind::Modal` is active:

- only the top modal and its widget popups receive input
- editor shortcuts do not execute
- viewport navigation and picking are suppressed
- gameplay input is neutralized unless the modal explicitly represents an
  in-game overlay with a separate contract
- background model and job updates continue without interactive input

A dim layer alone is not an input barrier. Central routing enforces exclusivity.

See [Input Layer and Modal Ownership](./input-layer-ownership.md) for the
`EditorInteractionScope` ↔ `InputContextKind` mapping, frame-order invariants,
and `PointerCaptureToken` cancellation catalogue.

## Text Input

Text input uses native text/composition events and is separate from physical key
bindings. Active text widgets consume editing commands before global shortcuts.

IME composition is owned by the focused text surface and is cancelled or
committed according to platform policy when focus scope changes.

The Input router grants text focus to one eligible GUI, modal, or native-dialog
context. Committed text is taken at most once in its collection frame; a context
without text focus, including gameplay, cannot take it. A text-focus transfer,
context destruction, window-focus loss, or modal preemption cancels the old
pre-edit and discards already-collected committed text for that frame. Regaining
window focus in the same collection still requires an explicit text-focus grant.
Only a subsequent native composition update can establish pre-edit for the new
owner. A native commit clears the previous pre-edit. The raw
snapshot remains immutable evidence, not permission to deliver text to a widget.

SDL hosts that own their own text surfaces start native text input and update its
candidate area in logical window coordinates through `SdlInputBackend`; they stop
it when focus leaves that window. The SDL collector is bound to one exact window
ID and discards keyboard, pointer, text, and focus events from other windows.
HoroEditor's ImGui SDL adapter already owns
those native start/stop and candidate-position hooks for editor fields, so the
editor does not also invoke the Input SDL hook on the same window. The editor
forwards all non-committed-text SDL events to ImGui unchanged; committed text
enters ImGui once from the bounded Input snapshot, where ImGui selects its
focused editor field.

The target-private `HoroRuntimeUiInput` adapter is the downstream composition
seam for Runtime UI text controls: it requires both the router's exact text-focus
context and an exact `UiActionSource`, then passes committed text to the focused
`UiControlStateMachine` only. It exposes pre-edit evidence to its caller without
pretending that the control model owns native candidate presentation. No packaged
Runtime UI host is currently composed; a future host must bind this seam to its
presented focus, modal transitions, native text-input lifecycle, and candidate
geometry rather than bypassing Input or adding an Input-to-RuntimeUi dependency.

## Gameplay Input Frames

### RUI-005.8 Navigation composition

`HoroEngine::RuntimeUiInput` also owns the public `UiNavigationInput` adapter over
the existing Input router, focus graph and action queue. Hosts install canonical
keyboard/D-pad/left-stick action descriptors explicitly. The adapter reads routed
semantic values with exact gamepad generation and post-filter meaningful evidence;
it never tests backend identities or device names. Canonical glyph IDs and static
label fallback belong to Input. Missing icon packs do not affect navigation;
unmapped/raw bindings return typed unsupported capability evidence.

One adapter belongs to one exact Input token and UI player/layer owner generation.
It emits at most one focus step and one queued submit/cancel action per frame;
simultaneous cancel takes precedence. Held repeat uses an owner-supplied monotonic
unscaled clock and never catches up a missed interval. Modality hysteresis changes
only presentation. It never rewrites focus, modal restoration, controls or pending
owner actions. Foreign players, consumed presses, pointer hover, noise and blocked
contexts cannot establish modality or start navigation.

Creation/rebind validate finite bounds of 512 action definitions, 512 overrides,
32 effective bindings per navigation action, 64 Input contexts and 16 current or
previous gamepads. Successful pumping allocates no storage; collection/commit and
load-time action configuration remain outside that guarantee. Preemption, host
suspension, modal/assignment changes, disconnect and reload disarm held input until
neutral. Configuration replacement returns `NeedsRebind`; stale UI owner evidence
fails closed. Hosts retain the existing presentation and retirement responsibilities;
this adapter does not implicitly compose a packaged UI host.

The runtime transforms action state into a simulation input frame:

```cpp
struct GameplayInputFrame {
    SimulationTick tick;
    Vec2 move;
    Vec2 look;
    bool jumpPressed;
    bool interactPressed;
};
```

One fixed tick consumes one assigned input frame. When several simulation ticks
run during one presentation frame, edge-triggered actions are consumed according
to the action's declared policy and do not fire accidentally on every catch-up
tick.

`GameplayInputFrameBuilder` is owned per player by the host input boundary. After
the snapshot is committed and higher-priority UI consumers have updated the
consumption ledger, the host calls `Capture(router, gameplayContext, player)`
once, before `FixedUpdate`. Fixed simulation calls only `Consume(simulationTick)`
and receives a value frame; it never receives the router, collector, snapshot,
or mutable device state. `Consume` is allocation-free and uses the scheduler's
one-based tick ordinal. The host must call it once for each attempted tick in
strict tick order, and owns retry/rollback policy if a fixed-update participant
fails.

Held axes use the latest admitted capture for every catch-up tick. Press edges
are latched across presentation frames with no fixed tick, then assigned to the
next tick exactly once. A second capture of the same committed snapshot is
ignored. Losing focus or gameplay context ownership clears both held values and
pending edges so input cannot leak through a modal or resume later. A replacement
context or binding revision, a backwards sample clock, an assignment change in the
captured player scope or withdrawal of a collected source clears the previous
capture before sampling the new frame. A per-player revision records both ends
of an explicit transfer, even when ownership returns before the next capture.
Confirming the same assignment or changing an unrelated player's devices
preserves pending edges when the captured scope and its sources stay valid.
Pointer loss, including removal and reconnection within one frame, withdraws
queued pointer presses and repeats. Independent edges survive even when a
pointer binding activated the same action. Ordinary releases preserve taps.
A cutoff with no samples from a previously contributing source withdraws its
gameplay authority for that cutoff. Within a still-contributing source, omitting
one action withdraws its queued press independently of other actions. The
same action can retain an independent press from another source or physical
binding. A valid sample reporting a released control
preserves an earlier tap until the next tick. The same registration can resume
contributing after suspension.
`Reset()` clears a builder when the host replaces the player or session.
Recording stores the
already assigned value frames; replay feeds those frames directly to simulation,
without repeating action routing or OS events.

For jump and interact, configured semantic repeat edges enter the same pending
command latch as activation edges. Multiple edges before a fixed tick coalesce
into one command. A repeat therefore survives a presentation frame with no tick,
but does not fire again on later catch-up ticks. Movement transition bits retain
their physical/semantic transition meaning and do not turn repeats into presses.

If a routed binding cannot advance because its host sample clock is absent or
mapping capacity is exhausted, capture clears the complete held/pending command
projection. An earlier zero-tick frame cannot leave a stale command queued after
that failure. `LastCaptureStatus()` retains the original `ClockUnavailable` or
`CapacityExceeded` outcome, including duplicate captures of the same sample.
Optional missing actions remain neutral; an eligible capture still resolves.

The concrete frame also carries the move action's `down`, `pressed`, and
`released` bits. These preserve existing semantic callbacks even when opposing
movement bindings cancel the axis value; their edges follow the same once-per-
tick latch policy.

Migration from the initial `Consume(router, context, tick, player)` API: move
routing to the host's pre-fixed-update phase using `Capture`, then replace the
fixed-update call with `Consume(tick)`. No production caller of the initial API
existed when this contract was qualified; the input unit test was updated. The
editor play screen also moves its old fixed-update `ReadAction` call to a
pre-fixed `OnInputSnapshot` callback and passes the scheduler tick through
`GuiScreenHost::OnFixedUpdate`. Screen implementations overriding that callback
must accept the new tick argument.

### INP-001.5 qualification

| Acceptance criterion | Executable or audit evidence |
| --- | --- |
| Recorded replay has identical commands | `Gameplay Commands Survive Zero Tick Frames And Match Different Presentation Cadences` records and replays the full tick-stamped sequence; `Recording Replays Exactly` covers cursor exhaustion/reset. |
| Tick assignment is cadence-independent | The same test compares a zero-tick-then-catch-up schedule against one tick per presentation. `Actions And Fixed Tick Edges Resolve Once` checks held/edge behavior across two catch-up ticks. |
| Move semantic transitions survive projection | `Tick Frames Preserve Move Action Edges When Opposing Axes Cancel` checks pressed/released independently of net movement. |
| Fixed simulation does not read raw device state | `GameplayInputFrameBuilder::Consume` takes only `SimulationTick`; the router is limited to `Capture`. An audit of `src/runtime`, `src/editor`, `apps`, and `tests/fixtures/gameplay_e2e` found raw input collection in adapters/router/editor presentation only, not fixed-update implementations. The editor play screen's former fixed-update `ReadAction` call was moved to `OnInputSnapshot`. `Gameplay Capture Uses The Consumption Ledger Before Tick Production` verifies the routing boundary. |

The focused local command is `ctest --test-dir build/skeleton -R
'^(HoroInputTests|HoroGuiScreenHostLifecycleTests|HoroEditorPlaySessionControllerTests)::'
--output-on-failure --parallel 2` (35/35 on Linux). The hosted current-head
status remains the source of truth for the full platform matrix; see the PR
checks rather than preserving a stale status in this document.

This representation supports recording, replay, tests, and future networking
without replaying OS events.

## Rebinding And Persistence

Binding overrides are user configuration by default. A game project may define
its own action schema and packaged defaults.

Rebinding validates:

- reserved operating system shortcuts
- duplicate or conflicting bindings in active contexts
- unsupported device controls
- required actions left unbound
- modifier and chord ambiguity

Display labels are generated by the platform/UI adapter and are not persistent
binding identity.

## Device Lifecycle

Device connection and disconnection update the next snapshot. Gameplay assigns
devices through explicit player/device policy.

Loss of an active device produces neutral state and a typed notification. It
does not leave keys, buttons, or axes logically held.

## Gamepad Support

Gamepad support is part of the runtime input contract. The engine owns the
canonical gamepad model, snapshot integration, action-map binding support,
rebinding validation, device lifecycle, player assignment, normalization,
disconnect behavior, haptics contract, and virtual test backend.

The baseline engine distribution must provide a usable common-controller path:

- canonical `GamepadState`, `GamepadDeviceId`, `GamepadButton`, and
  `GamepadAxis` types
- basic controller mapping fallback using platform game-controller APIs or an
  SDL/XInput-style canonical layout strategy
- unknown-controller fallback that exposes supported buttons and axes safely
- action binding support for buttons, triggers, sticks, and D-pad controls
- configurable deadzone and axis normalization policies
- disconnect neutralization
- player/device assignment
- virtual gamepad injection for tests and headless runs
- simple rumble/haptics interface where the platform supports it

Optional packages may extend gamepad support with larger controller mapping
databases, glyph packs, Steam Input integration, DualSense advanced features,
Nintendo layout metadata, adaptive triggers, lightbar, touchpad, or other
vendor-specific capabilities. These packages improve correctness, presentation,
and device-specific richness; they do not define whether gamepad input exists.

### Device Identity

Gamepad identity is not a stable integer index alone. Device handles include a
session generation so stale references cannot silently point at a different
controller after disconnect/reconnect:

```cpp
struct GamepadDeviceId {
    uint32_t slot;
    uint64_t sessionGeneration;
};
```

The slot is presentation-friendly. The session generation protects ownership and
lifetime-sensitive state.

### Canonical Controls

The engine exposes physical position-oriented canonical controls:

```cpp
enum class GamepadButton {
    South,
    East,
    West,
    North,
    LeftShoulder,
    RightShoulder,
    LeftStick,
    RightStick,
    Start,
    Select,
    DPadUp,
    DPadDown,
    DPadLeft,
    DPadRight,
};

enum class GamepadAxis {
    LeftX,
    LeftY,
    RightX,
    RightY,
    LeftTrigger,
    RightTrigger,
};
```

Gameplay and editor actions bind to canonical controls, not vendor display
labels. A project should bind `gameplay.jump` to `GamepadButton::South`; the UI
can then present Xbox `A`, PlayStation `Cross`, or Nintendo south-position text
through a glyph provider.

### Player Assignment

Player assignment is explicit and supports mixed device ownership:

```text
Player 1 -> Keyboard/Mouse
Player 2 -> Gamepad A
Player 3 -> Gamepad B
```

Future local co-op flows such as "press any button to join" are built on top of
device lifecycle and assignment primitives. They do not bypass the action-map or
snapshot model.

### Controller Motion Collection

Controller gyroscopes use an explicit `GyroscopeSource::Gamepad` binding.
The copied SI sample belongs to the exact `GamepadDeviceId` incarnation in the raw
snapshot; ordinary player assignment and transition consumption apply before
semantic publication. Platform motion remains a separate explicit source, never
a fallback for an unavailable controller. Desired source/calibration live in the
canonical binding profile, not in a second motion-preference authority.

The host derives controller collection interest from validated effective bindings
at configuration boundaries. SDL enables supported native sensors only for
requested, bound-window, focused collection. Disablement, focus/window changes
and disconnect neutralize old evidence. A native enable failure is unavailable,
not support. Queued SDL events from a retired collection epoch are rejected using
the SDL event-clock cutoff; sensor timestamps remain copied nanoseconds in their
independent native clock domain. No rate integration, clock-epoch conversion,
player assignment or profile discovery occurs in the platform adapter.

### Deadzone And Normalization

Deadzone policy is binding/context-specific, not a single global constant:

```text
leftStick.move      radial deadzone 0.18
rightStick.camera   radial deadzone 0.12
trigger.accelerate  threshold 0.05
menu.navigation     digital threshold 0.50
```

Normalization happens before action resolution so gameplay consumes stable
values independent of backend quirks. Raw values may be exposed only through
diagnostic or explicitly raw-input APIs.

### Glyph And Presentation Providers

The engine owns the `GlyphProvider` interface but not every icon pack:

```text
Action: gameplay.jump
Binding: GamepadButton::South
Glyph provider:
  Xbox        -> A
  PlayStation -> Cross
  Nintendo   -> south-position policy label
```

Glyph packs are packages. The absence of a glyph pack falls back to canonical
text labels and does not break input.

### Haptics Boundary

Core haptics is intentionally narrow:

```cpp
class IGamepadHaptics {
public:
    virtual Result<void> PlayRumble(GamepadDeviceId id, RumbleEffect effect) = 0;
    virtual Result<void> Stop(GamepadDeviceId id) = 0;
};
```

Advanced vendor features such as adaptive triggers, lightbar, touchpad gestures,
or HD rumble require explicit capability descriptors and may be delivered by
optional packages or platform integrations.

### Virtual Test Backend

Headless and deterministic tests use a virtual gamepad backend:

```cpp
VirtualGamepad pad;
pad.Connect();
pad.Press(GamepadButton::South);
pad.SetAxis(GamepadAxis::LeftX, 1.0f);
```

Virtual input commits through the same snapshot path as platform devices. Tests
must not mutate gameplay state by bypassing the input service.

## XR Input And Interaction Profiles

The XR backend publishes bounded pose/action snapshots and projects admitted
OpenXR actions into the same canonical Horo action router. Input does not poll
OpenXR or retain native action/path handles.

[ADR-159](../../adr/159-xr-action-tracking-and-input-projection-ownership.md)
defines the normative handoff. Application/project policy declares canonical actions
and product requirements; Input owns semantic schemas, contexts, player assignment,
overrides, routing and transition consumption; XROpenXR owns native action sets/actions/
spaces/paths, synchronization and location; XRRuntime owns the generation-scoped Horo
snapshot. A host-composed adapter is the only XR-to-Input publisher.

XR device identities include the XR session generation. Grip/aim poses,
buttons, axes, hand joints, and haptic targets become invalid when tracking,
focus, interaction profile, device, or session generation changes. The next
input frame neutralizes affected actions instead of preserving stale values.

Suggested-binding data is schema-versioned independently from ordinary user
input profiles. Resolution records:

- the runtime-selected interaction profile;
- the engine action and native component-path mapping;
- generic fallback and unsupported bindings;
- conflicts and missing required actions;
- active-profile changes during a session;
- migration of compatible user overrides after schema changes.

Native OpenXR paths are physical binding identities, not localized labels or
gameplay action IDs. Presentation uses the existing glyph/label provider model.
Frame-hot hand joints use fixed-capacity or owner-backed spans rather than one
heap allocation per hand per frame.

XR sampling has one bounded owner-thread opportunity after native runtime-event handling
and before the normal `BuildInputSnapshot` commit. Late callback/worker results enter the
next frame. The adapter cannot create actions, choose a player, bypass context priority
or consume a transition. On focus, tracking, profile, device, permission or session loss,
it supplies explicit unavailable state and Input commits neutralization rather than
reusing the last snapshot.

Gameplay fixed ticks receive an immutable tick-assigned Horo projection with exact
source sample/generation. They never query XRRuntime for a latest pose. Rendering-time
late poses cannot rewrite that projection. Catch-up ticks follow declared edge/hold
policy, and any pose interpolation/extrapolation must be an explicit simulation policy.

Gestures are produced by finite host-composed recognizers from immutable admitted data,
then routed as canonical action candidates by Input. A recognizer owns neither focus nor
gameplay meaning. Hand joints and eye gaze additionally require purpose-bound privacy
admission; derived access does not grant logging, replay, telemetry or AI retention.

XR haptics follow the same ownership principles as gamepad haptics but include
session/device generation, action/subpath target, duration, frequency where
supported, cancellation, and explicit unsupported fallback. Ordinary input or
focus loss cancels effects owned by the lost scope.

The Input/application haptic coordinator owns request scope, validation and cancellation;
XROpenXR owns native apply/stop. Accepted, submitted and physically completed are
distinct states. Device/profile/session changes, timeout and shutdown cancel old work;
no timer or callback outlives its owner generation.

[ADR-161](../../adr/161-xr-interaction-runtime-ui-locomotion-and-accessibility-ownership.md)
keeps an XR ray, direct point, proximity volume, Physics hit or gesture as evidence until
normal Input routing admits the associated semantic action. Runtime UI owns UI focus and
capture; gameplay owns use/grab/locomotion meaning; Character owns movement. The XR
adapter cannot choose a player, bypass the consumption ledger or mutate either target.

## Data Bus Relationship

High-frequency input does not travel through `EngineDataBus` or
`EditorDataBus`. The authoritative input service is queried once per frame or
tick.

Low-frequency committed changes may publish notifications:

- bindings changed
- active device changed
- input capability changed

## Implemented Module And Persistence Topology

The backend-neutral implementation is the `HoroInput` CMake target, exported as
`HoroEngine::Input`, with its public contract in `include/Horo/Runtime/Input.h`.
It depends only on Foundation plus the private JSON parser used by profile
persistence. SDL collection and rumble live in the separate `HoroInputSdl`
target; SDL types do not cross the public runtime boundary. Headless consumers
compose `RawInputCollector` and `VirtualGamepad` without SDL or a window.

Profiles use schema version 1 and are replaced atomically. The active project
layers profiles in this order:

1. action descriptor defaults
2. `.horo/input.json` project defaults
3. editor-global user profile under `.horo/input/editor.json` in the platform
   user configuration home
4. project-user override under `.horo/input/projects/<projectId>.json` in that
   same user configuration home

Parsing, schema, or binding validation failure preserves the last valid router
profile and emits a diagnostic; profiles are never partially applied. New
projects create a valid `.horo/input.json` during atomic project staging.

The editor registers real action descriptors and exposes them through the
`Input Mapping` workspace panel. INP-001.6 retains the existing Settings input
workflow as the editor-global profile editor. Input Mapping edits project-user
overrides. Both use Input's typed profile representation, validation and atomic
serializer. The active router supplies effective bindings to workspace/source
interaction and module commands. Settings drafts represent the global layer;
they are composed with the active project's layers before routing activation.
Paused Play in the Game panel opens the same Input Mapping surface at its
current dock. It preserves the paused scene and authors the same project-user
overrides as opening Input Mapping directly.

`ResolveBindingProfilePaths` resolves project and user paths beneath their
admitted roots. Project IDs are single portable UTF-8 filename components;
separators, reserved Windows names and escaping redirects are rejected before
profile I/O. The host protects the admitted parent namespace through access.
`LoadBindingProfileLayers` loads a complete ordered candidate. Runtime pause
menus use `InputRouter::ReloadProfile` to project the authored layers onto their
existing action registry. Inactive editor/module overrides remain on disk.
`CommitBindingProfileChange` validates the effective candidate before publishing
one per-action change to the selected user scope and activating the same router.
An edit does not copy project defaults into the global user file.

Editor and runtime rebinding use `InputBindingCapture`. Creation snapshots
gamepad baselines on the owner thread. Polling uses committed frames, exact
context/configuration/assignment/device generations and the router's existing
weak lifecycle anchor. It retains no snapshot references and allocates no normal
poll storage. Focus loss, preemption, Escape, retired owners and changed device
generations cancel capture. A per-context revision preserves these interruptions
across skipped polls, including a pointer disconnect followed by a reconnect,
an intervening gamepad topology change, or a temporarily preempting widget.
Fresh captures start from the current revision. A continuously absent pointer
does not block keyboard capture. Rebuild consumers of the changed private
capture storage before exchanging capture objects across modules.
Resting raw trigger axes require deliberate motion.
The host declares `RawAxisCaptureRange`: centered stick, trigger resting at -1,
or trigger resting at +1. The initial sample alone cannot distinguish a held
stick from a resting trigger. Moving a raw axis that did not start near neutral
in the declared range terminates capture with `NeedsAxisCalibration` and no
binding. The host releases/recenters the control or selects its range, then
starts a fresh capture. Input Mapping exposes this choice through the shared
localized controls; runtime pause-menu hosts pass the same typed option.

Raw trigger bindings persist `DeadzoneKind::UnipolarFromNegativeOne` or
`UnipolarFromPositiveOne`. These policies normalize signed raw samples to [0, 1]
before axial deadzone, digital threshold and action aggregation. They are valid
only for raw gamepad axes; canonical axes already have their declared range.
Capture deadzones cover the admitted near-neutral raw starting sample. Raw
snapshots and physical control/glyph identities remain unchanged.

Terminal delivery neutralizes routing in the capture frame and blocks lower
contexts through the following close frame. The host retains its context through
terminal delivery; hidden editor presentation withdraws its own capture.
The Input Mapping panel replaces a selected binding while preserving the other
controls and the selected binding's output component/scale. Adding, removing and
selecting axis component/direction publish complete per-action overrides through
the same validated scope. Capture completion cannot activate another panel control.

The raw-range revision fixes captures that otherwise remain active when a signed
raw trigger returns to an endpoint. Existing deadzone values 0 through 3 and
schema-1 profiles retain their meaning; the new policies append values 4 and 5.
Older strict readers reject those unsupported values and preserve their last
valid profile rather than silently interpreting a trigger as a signed stick.
Existing raw-axis overrides keep their signed meaning. To migrate a raw trigger,
select its trigger type in Input Mapping and rebind from its released position,
or pass the corresponding range to the runtime capture API before committing.
`InputBindingCapture::Create` now has a fourth, defaulted range argument. Existing
source calls retain centered behavior, but binary consumers must rebuild and
hosts must handle `NeedsAxisCalibration`. Affected callers include Input Mapping,
runtime pause-menu consumers and capture fixtures. The public header remains
owned by `HoroInput`; its compile-only rebinding consumer covers explicit range
selection without exposing the target-private normalization helper.

The former embedded `editor_settings.json` `input.bindingProfile` is imported
when the canonical editor-user file is absent. Settings save or project-entry
migration establishes the prior valid user profile before retiring that field.
New Settings writes omit it. A corrupt canonical file emits an error and cannot
revive a stale embedded profile.

Input Mapping offers a read-only validation of saved profile layers. The check uses the
same layer precedence and registered action projection as reload. An explicit
empty override of a required action appears as a missing binding in the check.
A required axis needs at least one binding with a nonzero scale. For a 2D
axis with radial gamepad filtering, validation also checks that the combined
deflection of keys, buttons and normalized axes can exceed the deadzone for
at least one exact modifier combination. A mandatory radial filter applies
even to keyboard alternatives when no pad is assigned. Gyroscope rates saturate at
their calibrated full scale. Wheel deltas can exceed one, so a nonzero
wheel binding skips this bound. Axes requiring different modifiers cannot form a
diagonal. A chord-gated axis can contribute only when its own deadzone
also applies. Axes requiring a subset of the same keys, including no
keys, impose their deadzones even at zero scale. Digital actions still
deliver press and release edges when the scale is zero. Each wheel impulse
starts a new press, so a wheel binding with a positive hold duration cannot
satisfy a required digital action on its own. It still consumes the impulse
before a later binding on the same wheel axis. An immediate alternative
cannot fire when it uses the same modifier state and sticky policy and
requires all the keys of that earlier hold. The editor clears a saved-profile
verdict when the router configuration changes.

Keyboard/pointer player ownership is explicit through `AssignKeyboardMouse`.
Player zero owns those controls initially. Player-filtered reads exclude other
owners. Reassignment releases the former player's keyboard, pointer and
keyboard-dependent chord mappings once. It clears the player sticky latch
without transferring it to the new owner. Aggregate reads retain editor/global
delivery and their sequential modifiers. Gamepad bindings without
keyboard chords remain eligible while another player holds keyboard modifiers.
Pointer-device loss retires pointing controls, including remapped button
and wheel toggles, while keyboard and gamepad ownership continues. The
committed snapshot records even a disconnect and reconnect in one frame,
so capture and accessible pointer gestures cannot span that boundary.
Focus loss retires every control and rejects later unfocused events.
When SDL reports loss and regain in one collection frame, the adapter commits
the neutral frame before resuming controls in the next frame. The router can
then retire pointer capture, text focus, and queued gameplay input at that cutoff.
On its first collection frame, the SDL adapter admits currently attached devices
with fresh generations and neutral controls, including when an earlier collector
consumed their initial add events. Disconnect
release evidence belongs to the old player for one frame and does not erase a
held keyboard binding. Digital bindings contribute thresholded zero/one pulses
before their configured scale and action aggregation, including a press/release
pair committed in one frame; analog bindings retain continuous signed values.

Raw gamepad controls have stable numbered text glyphs and participate in Runtime
UI navigation. `IInputGlyphProvider` is an optional host-pinned package adapter;
`ResolveInputGlyph` requires the same canonical identity and falls back to core
text for missing or unsupported package presentation. Runtime UI retains the
provider through its descriptor/presentation lifetime. The SDL adapter accepts
host-admitted mapping records. Raw-to-canonical upgrades and mapping changes
publish a fresh device generation through ordinary event collection, requiring
explicit reassignment. Installing a mapping also schedules device discovery on
the next input frame so a raw controller can upgrade when its add event was
already drained. A joystick that remains attached after losing its canonical
mapping can return through the raw device path. Rumble checks native capability, validates finite
amplitudes and stops on focus/window/mapping retirement and adapter shutdown.

### INP-001.6/7 consumer migration

The new profile/capture/player/glyph APIs are additive in the existing `HoroInput`
public header. Header ownership and target dependencies retain their existing
registrations. Input, Runtime UI, editor Services/GUI, application hosts, XR
consumers and staged public-header consumers rebuild together. Explicit
player-filtered reads now receive keyboard/pointer values only from their owner;
hosts assigning those controls to another player call `AssignKeyboardMouse`.
Existing aggregate reads retain their signature. The appended optional glyph
provider in `UiNavigationInputDescriptor` and borrowed router in
`EditorGuiContext` preserve omitted aggregate defaults while requiring consumer
rebuilds. Package retirement recreates adapters after releasing old borrowed
presentations. InputCollection's existing registration invalidation and neutral
commit contract also applies after profile or assignment changes.
Digital consumers that previously inspected a continuous axis through a Digital
descriptor must declare Axis1D instead. Digital consumers use the descriptor's
threshold and retain independent down/pressed/released flags. Editor Settings
validates global binding edits against admitted project layers before saving;
unchanged action/profile activation preserves routing and collection generations.

The [qualification matrix](input-system-qualification.md) records executable
coverage and outstanding platform/device evidence.

## Testing

### INP-001.3 Context, Focus, Capture, and Modal Evidence

The editor router admits exactly one highest-priority, most-recent context for
keyboard focus and pointer acquisition at a time. The Runtime UI focus graph
retains one target per exact player/presentation scope, so a modal in one
split-screen scope does not overwrite another player's focus. There is no
process-global focus pointer. A modal's router token and the editor screen
host's disabled presentation/menu gate block workspace handlers before
dispatch; gameplay action reads are neutral while their context is ineligible.

| Acceptance criterion | Executable evidence |
|---|---|
| Modal/native-dialog transitions never reach lower contexts, including open/close frames | `InputContextTests`, `EditorModalHostTests`, `GuiScreenHostLifecycleTests` |
| One eligible focus/capture owner and owner/context destruction safety | `InputContextTests`, `UiFocusGraphTests` |
| Release, Escape, focus/device loss, modal open, preemption, owner removal, context removal, and explicit cancellation | `InputTests`, `InputContextTests`, `ViewportPanelRenderTests` |
| Workspace gesture cancelled before modal `OnOpen` | `EditorModalHostTests`, `ViewportPanelRenderTests` |

The PR's current-head [GitHub checks](https://github.com/horocore/horo-engine/pulls?q=is%3Apr+HORO-1792)
provide Linux/macOS/Windows and hosted quality-gate evidence; this document
does not assert a platform result before those checks complete.

Required tests cover:

- pressed/released frame semantics
- context priority and consumption
- modal blocking and focus restoration
- pointer capture cancellation
- text input versus shortcut routing
- fixed-tick edge consumption during catch-up
- deterministic recorded input replay
- binding conflict validation
- device disconnect neutralization
- headless injection without a native window
- canonical gamepad mapping fallback without external packages
- stale gamepad handle rejection after disconnect/reconnect
- mixed keyboard/gamepad player assignment
- binding-specific gamepad deadzone policies
- glyph-provider fallback when no glyph package is installed
- virtual gamepad injection through the snapshot path
- XR interaction-profile changes and binding-schema migration
- XR focus/tracking/session loss neutralization
- bounded hand-joint snapshots and stale XR device rejection
- XR haptic cancellation and unsupported fallback

## Related Documents

- [Input Mapping Editor UI Reference](../../../mock-studio/designs.md#architecture-runtime-input-mapping-editor): action maps, bindings, device preview, and conflict detection panel.

- [Input Layer and Modal Ownership](./input-layer-ownership.md): layer ownership table, context kind priority, `EditorInteractionScope` mapping, frame-order invariants, and per-layer testing obligations.
- [Runtime Lifecycle](./runtime-lifecycle.md)
- [Editor Modal Host](../editor/editor-modal-host.md)
- [GUI Screen Host](../editor/gui-screen-host.md)
- [Configuration System](../foundation/configuration-system.md)
- [Platform Abstraction](../foundation/platform-abstraction.md)
- [XR Architecture](./vr-ar-architecture.md)

### Bounded External-Source Collection Migration

`HoroInput` owns `InputCollection.h`. The application borrows a port from its existing
`InputRouter` and exact live context. A host may derive player filtering from an
existing connected-device assignment or explicitly bind a local player for an
external source through `ActionCollectionForPlayer`. The producer receives a
port with sealed player and context scope. The host retires the source and
commits neutral Input before transferring a live registration to another player.
Existing keyboard and gamepad ownership stays independent.
Registration validates existing action ID, value shape and context, without creating
an action or bypassing the resolved XR binding policy. Input has no XR dependency.

The port's weak lifecycle anchor protects retirement; no token dereferences a retired
router. The router is nonmovable. Owner-thread checks precede router access. The shared
anchor's reference-count operations protect only lifetime, not mutable routing state;
there is no new mutex, ambient registry or cross-thread mutation. Wrong-thread token
destruction leaves bounded ownership reserved until explicit owner retirement, rather
than mutating the router. Normal success paths use fixed arrays (four sources and 256
registered action slots total) and allocate no frame storage.

One explicit collection transaction stages normalized scalar candidates, then commits
through the existing raw-snapshot publication and consumption ledger. Atomic rejection,
cancellation, late callbacks and stale map/assignment/source/frame tokens cannot publish
partial values. A device-bound append checks the staged raw snapshot, so disconnect or
slot reuse returns a stale-source error before commit. Cancellation withholds routing
until the next actual commit. Revocation immediately withdraws held values and
invalidates pending commands at the next gameplay capture. The registration
remains reserved until a real neutral commit. Its release evidence remains
readable during that frame. Replacement cannot become eligible before this boundary.
Map/profile replacement invalidates registrations and requires the same neutral commit.

Missing XR contributions are zero for that source only. Values aggregate with existing
physical bindings in deterministic registration-slot order, using the existing clamp
and context/focus/consumption policy. As with multiple existing physical bindings,
down/pressed/released aggregate independently: a semantic release does not erase a held
keyboard value or suppress a physical press, and a held provider does not erase another
provider's release. Producers supply no pressed/released flags: Input derives and consumes their edges once per committed
frame. Native sampling and presentation-late poses cannot mutate a committed cutoff.

Legacy `BeginFrame(raw)` keeps its signature and directly commits the empty-source path;
it does not discard a fallible transaction result. With no registrations this path has
no capacity, source-validation or admission failure. Existing InputService/platform callers
need no migration. The explicit XR application caller uses Begin/Append/Commit before
normal input consumers. Raw snapshot lifetime is unchanged. All public consumers rebuild
because InputRouter's private implementation and the additive header ownership changed.

`InputCollectionFrame::Append` is const-qualified on the transaction handle: it stages
values on the same weakly retained owner without changing the handle's owner or serial.
It still requires the creating thread and an open cutoff, and cannot append after
Commit/Cancel. Existing calls require no source migration; consumers must rebuild for
the changed member-function signature, and explicitly typed member pointers must use
the const-qualified signature. `XRInputProjection::Append` and the non-installed
application sampling adapters accept the same handle by const reference; the host
retains the mutable handle for Commit/Cancel. Explicitly typed projection member
pointers must also adopt that const-reference parameter. Const does not grant
concurrent collection access.

### Reserved Source Admission Before Dependent Readiness

`InputActionSourceToken::Validate` is an additive read-only admission query required by
host-composed XR preparation. Native preparation can span a context, profile, assignment
or router retirement boundary before the canonical XR lifecycle issues its candidate.
The same reserved source must therefore be revalidated before publishing Ready, rather
than discovering a revoked source on its first Append. The query delegates to the SAME
existing weak-owner/thread/source/configuration/context/assignment validator; it creates
no second registration, snapshot, consumption ledger or callbacks. Success does not
allocate or mutate collection state. Existing callers need no migration. The actual
new consumer is `XRInputProjection::Bind`, with staged public-header consumer and
retired-router/map/move/off-thread/allocation regression coverage.

`XRInputProjection::Prepare(port, plan)` reserves one Input source and copies only role/type
metadata, without issuing a Horo session or predicting a binding revision. After the
canonical lifecycle issues its candidate, `Bind(candidate, coordinator.Revision())` seals
that SAME reserved token to the actual canonical binding publication and revalidates the
source before activation. The former `Prepare(port, plan, revision)` and `Bind(candidate)`
signatures are deliberately migrated: the application cannot know the coordinator's
revision before it has the issued candidate. The actual callers are the application XR
owner and focused XRInputProjection tests; Create's existing signature is unchanged and
continues to perform the same two stages atomically. All affected XRApi/public consumers
must rebuild. Zero revisions, duplicate/foreign rebinds, or a retired registration fail
without changing the admitted session/revision. Existing Create delegates atomically and preserves its
invalid-input diagnostic and cleanup policy. A failed/stale Bind cannot append data or
revive an old generation. Reset and failed/destructed preparation still require Input's
real neutral commit before replacement; the host does not manufacture a commit or
consume another source's keyboard/gamepad transitions.
