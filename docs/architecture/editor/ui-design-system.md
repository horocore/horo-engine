# GUI Design System

## Required surface localization scopes

Every `EditorModal`, `IWorkspacePanel`, `IGlobalDockPane`, and `GuiScreen` must explicitly initialize
its shared `LocalizedGui` base with a `GuiLocalizationScope`. There is no default
scope. Scopes are validated static literals, defined once by the owning surface
and shared with its view helpers. Localization catalogs retain their existing
canonical keys; surface code supplies keys relative to its declared scope.
Embedded pane and inspector classes inherit `LocalizedGui` directly and declare
their own vocabulary scope; generic dock adapters retain the dock's scope.

The shared resolver always uses the caller's current localization authority.
Surfaces must not cache translated string references across locale activation.
Production scoped lookups compare segmented keys against the existing catalog
without allocating a concatenated lookup key. Extension-provided messages and
model-owned canonical message keys remain explicit external lookups.

Presentation decisions use named functions, early returns, or exhaustive enum
switches. Nested conditional operators are not used in modal, panel, or screen
presentation. Simple two-way conditional expressions remain appropriate when
they do not obscure state or ownership.

See [GUI localization scope migration](../../guides/gui-localization-scope-migration.md)
for the public constructor and localization adapter migration.

## Purpose

The Horo graphical host uses Dear ImGui as its rendering toolkit and provides a
reusable, component-based UI system inspired by React and Vue component
composition.

The GUI is one application. Welcome, project browser, project creation, and
editor workspaces are screens within the same host. Editor Settings and
Build & Release are modal workflow surfaces above the editor workspace, not
application routes or editor tabs. A separate launcher UI or launcher component
set does not exist.

ImGui remains an implementation detail of the GUI module. Engine, application,
editor model, CLI, and MCP code do not depend on ImGui.

## UI Layers

```text
GUI screens, workspaces, feature panels, and modal workflows
              |
      composite components
              |
      primitive components
              |
     layout and interaction
              |
        Dear ImGui adapter

resolved design tokens/theme are immutable frame inputs used by components,
layout, and the adapter
```

Required module layout:

```text
src/editor/
  design_system/
    Theme.h
    ThemeRegistry.h
    ThemeLoader.h
    DesignTokens.h
    components/
      primitives/
      layout/
      composite/
      feedback/
      navigation/
  screens/
    welcome/
    projects/
    workspace/
  modals/
  panels/
  state/
  testing/
```

The snackbar overlay is owned by `HoroEditorSnackbar` and consumes notification
events from the editor data bus. Queue and public header tests run in the
`editor-widgets` profile. The workspace composes the overlay and keeps action
routing. Code that only needs the overlay can link `HoroEngine::EditorSnackbar`;
`HoroEngine::Gui` continues to provide the existing snackbar header.
The status bar renderer also builds in `editor-widgets`. The shell provides
fonts, localization and the status item registry. Native ImGui tests cover
the renderer's input gate independently of the workspace shell.

## Modal And Dock Feature Template

| Surface | Host contract | Feature target | Working example |
|---|---|---|---|
| Modal | `EditorModal` with `Ui::ScopedModalShell` | Owns presentation state and emits a typed intent to its caller | [Prefab review](../../../src/editor/modals/prefab_review/PrefabReviewModals.cpp) |
| Modal form | `Ui::ModalBodyStack` inside the shared shell | Declares fields, their spacing and their action bindings | [Gameplay behavior creation](../../../src/editor/modals/gameplay_behavior/GameplayBehaviorFilenameModal.cpp) |
| Dock tab | `IGlobalDockPane` registered by the workspace host | Owns the pane and projects owner data into rows and controls | [Console](../../../src/editor/screens/workspace/panels/global_dock/panes/console/GlobalDockConsolePane.cpp) |

Keep each surface in its owning feature target. Link the feature to the Editor
Design System and the narrow host contract. Keep project services, commands and
document mutations in their existing owners. The shared UI implementation lives
under `src/editor/widgets/`. Graphical features depend on it. The headless
Editor Core keeps document authoring and undo history independent of widgets,
modal and dock presentation, and ImGui. CMake checks transitive dependencies in
both the full application and isolated builds. Exercise view behavior in the
isolated `editor-modals` or `editor-dock` profile and reusable widget behavior in
`editor-widgets`.

The workspace host applies the [SidebarPanel preset](../../../src/editor/screens/workspace/SidebarPanel.h)
to the right dock and to right-side panels moved to another dock. It reads the
activity icon and localized title from the panel and provides a scrolling body
with theme-scaled sidebar insets. Use the supplied content position and size
for panel controls. Inspector keeps its tab strip and uses the same body preset.
Use secondary buttons for supporting actions and reserve the primary style for
the current main action.

Include `Horo/Editor/EditorUiModal.h` for the modal shell.
Include `Horo/Editor/EditorUiModalSplitPane.h` for the sidebar and content
layout. Use `Ui::ModalBodySplitPane` with the active modal shell and ordered
navigation and content callbacks. The shell supplies the height and the content
pane fills the width remaining beside the navigation.
Include `Horo/Editor/EditorUiLayout.h` for layout regions and UI scale.
Include `Horo/Editor/EditorUiStack.h` for responsive vertical stacks. Existing
callers of `Ui::VerticalStack` must add that include.
These headers belong to `HoroEngine::EditorUiLayout`. Link that target directly
for layout and modal shell work. The existing
`HoroEngine::EditorDesignSystem` link still exposes the layout target.
Its `EditorUiComponents.h` header declares controls and composites. It omits
layout and modal shell includes so their changes rebuild only the views that
use those contracts. Existing callers that obtained layout or modal types
through `EditorUiComponents.h` must include the corresponding header directly.
Table consumers include `Horo/Editor/EditorUiTable.h` and link
`HoroEngine::EditorUiTable`. This replaces the table API formerly declared
in `EditorUiComponents.h`. The table target depends on the theme and keeps
changes to row and column contracts scoped to table consumers. Table-only
callers use `DesignSystem::ComponentSize` for the density preset.
`HoroEngine::EditorTheme` owns the theme and token headers.
`HoroEngine::EditorIcons` owns `Horo/Editor/EditorIcons.h` and the icon
registry and drawing routines. The viewport light markers link the icon and
theme targets directly.
Feature targets that use `EditorGuiContext` can link `HoroEditorGuiContext`
directly. The broader workspace presentation target also provides it for
consumers that use panel attachment, events, or workspace commands.
The GUI context borrows microphone permission, recording and monitoring controls.
Features that call those controls link `HoroEditorMicrophoneControls` and
include `Horo/Editor/EditorMicrophoneControls.h` for permission and recording
or `Horo/Editor/EditorMicrophoneMonitorSettings.h` for local listening.

Use the shared content region when a body needs scrolling, background, or
padding. It opens one child region and restores the current window and style
when the scope exits. Resolve spacing from the current theme and pass it in
resolved UI units.

```cpp
const Ui::ScopedContentRegion body({
    .id = "##Body",
    .size = {width, height},
    .padding = {horizontalPadding, verticalPadding},
});
if (body.IsVisible())
    DrawBody();
```

Use a vertical stack to lay out form sections. It uses available width, sizes
to its contents, and applies the same padding and gap to that arrangement.
An optional maximum width and center alignment keep fields readable on wide
surfaces. Available width still limits the stack in a narrow pane. The stack
scales padding, gap and maximum width using the active UI scale.
Inputs and selectors use the remaining content width by default. A control
with its own sizing policy can override that width within its item.

Modal bodies, workspace tabs and dock panels can compose the same stack. Keep
the fields and their action bindings in the feature. Set insets, gaps and
alignment on the stack so the design system derives the layout from the space
its host provides. Use an explicit content region for sections that need their
own scrolling or background.

Stack height follows the content by default. Set `fillHeight` on a stack that
owns the remainder of a tab, dock pane, or modal body. The stack takes the
height left after earlier controls and scrolls inside that space when needed.

```cpp
Ui::VerticalStack({.id = "##Fields",
                   .padding = {formInset, formInset},
                   .spacing = fieldGap,
                   .alignment = Ui::StackAlignment::Center,
                   .maxWidth = preferredFormWidth},
                  [&] { DrawNameField(); },
                  [&] { DrawDescriptionField(); });
```

Include `Horo/Editor/EditorUiModalStack.h` and use `Ui::ModalBodyStack` for
forms inside a modal. Pass the shell followed by the same stack properties and
ordered fields. The shell reserves space for its measured title and footer, and
the stack scrolls within the remaining height when the fields overflow.

Include `Horo/Editor/EditorUiDockLayout.h` and link
`HoroEngine::EditorUiDockLayout` for dock tab strips and the bottom dock region.
The bottom dock host supplies ordered pane labels, the active index, and its
available size to `ScopedGlobalDockRegion`. The layout owns the strip geometry
and remaining body bounds. The host resolves the resulting tab index to its
registered pane and draws that pane in the body.

In-tree Editor features can link `HoroEditorFormRowsInternal` and include
`editor/widgets/controls/EditorUiFormRows.h` for responsive compound form controls.
`InputTextWithSuffix` accepts the suffix and its logical padding, expands the
input to the available width, and wraps the suffix below it when space is limited.
`ReadOnlyTextWithAction` uses the same layout for read-only values and a button
whose width comes from its localized label.
Use `EndAlignedButton` for a single right-aligned footer action. Its width
follows the shared button presets and available space.

## ImGui Usage Boundary

Feature code does not call raw Dear ImGui widgets directly except inside
approved adapter, layout, or primitive-component implementations. Screens,
panels, tabs, and modal workflows compose design-system components so styling,
identity, accessibility, localization, and tests remain consistent.

Low-level ImGui calls are allowed only where they are the implementation detail
of a reviewed design-system primitive or host integration point. Any new direct
ImGui wrapper must define its typed props/result contract, token usage,
accessibility behavior, and component-gallery coverage before feature code
depends on it.

### External Package Boundary

External packages do not implement that low-level integration point. Embedded
extension tabs, panels, drawers, modal pages and settings pages publish bounded
typed UI schemas and state; the GUI host renders them with the same components,
tokens, localization, focus and accessibility rules as built-in surfaces. A
versioned extension C ABI may carry copied schemas, action requests and lifecycle
values, but never an ImGui context, draw list, SDL event, renderer handle, native
child window or C++ component object.

Advanced external tools use registered host-owned schemas for plots, timelines,
node graphs, image/canvas annotation and other reviewed specialized views. There
is no generic immediate-mode drawing escape hatch. Isolation-sensitive modules
may put their controller in a supervised helper process while retaining the same
host-rendered schema/action contract. See
[ADR-056](../../adr/056-external-editor-ui-boundary.md).

## Editor Platform And Renderer Boundary

The graphical editor uses SDL3 for platform windowing and multimedia
integration. Dear ImGui renderer integration is selected with the active Horo
renderer backend. SDL3 and concrete ImGui renderer backends are implementation
details hidden behind Horo-owned editor adapters.

Reasons:

- SDL3 gives Horo one stable platform surface for windowing, input, gamepads,
  clipboard, timers, and future multimedia-oriented host work.
- Dear ImGui has a maintained SDL3 backend.
- OpenGL and Metal are equal first-class renderer implementations behind the
  same Horo-owned editor rendering contract.
- Renderer selection does not change screen, modal, project-model, CLI, MCP, or
  runtime feature code.

Constraints:

- No public Horo header, screen, panel, modal, project-model, CLI, MCP, or
  runtime subsystem includes SDL3, OpenGL, or raw Dear ImGui backend headers.
- Screens and panels depend on design-system interfaces, not backend objects.
- No concrete GUI backend may become an RHI shortcut or a compatibility layer
  used by another renderer backend.
- A null GUI backend exists for deterministic non-window tests.

GLFW and web/Electron shells remain rejected for the native editor host. SDL3 is
isolated behind the editor platform adapter so renderer or host changes do not
affect editor-facing contracts. Backend implementation order is not an
architectural priority; every interactive backend must satisfy the shared
[Render Backend Parity Contract](../runtime/render-backend-parity-contract.md).

## DPI, Docking, And Viewports

Initial DPI policy:

- Use per-monitor content scale from the SDL3-backed window adapter where
  available.
- Store current scale in editor GUI state.
- Rebuild font resources when the scale bucket changes.
- Express component sizes in design tokens, not raw pixels.
- Screens consume scaled design tokens; they do not query SDL3 or native monitor
  state directly.

Docking policy:

- Welcome, project browser, and project creation are full-route screens and do
  not expose dock nodes.
- Docking is enabled only for the editor workspace after the workspace host
  exists.
- Docking state belongs to editor workspace persistence, not global startup
  state.

Multi-viewport is disabled for the initial bootstrap because it multiplies
platform-window, DPI, focus, and renderer-lifetime cases. Enabling it requires a
future architecture update.

## UI Text

### Workspace caption and inline actions

On Windows the executable owns the optional `EditorGuiContext::caption` state.
The workspace publishes a drag region only when the localized menu and controls
fit. Hosts that omit this field keep native decorations. Rebuild GUI consumers
and live modules together after the context and combo options layout changes.
Caption close requests use the same event path as native close requests.

Use `Ui::InlineAction` for compact icon and text actions on an existing surface.
It retains a localized accessible label when space only allows the icon.

### Semantic typography scale

Visible editor text uses semantic theme roles rather than feature-local pixel
sizes. The packaged scale is:

| Role | Default | Use |
| --- | ---: | --- |
| `caption` | 16 px | metadata, hints, secondary and supporting text |
| `label` | 17 px | controls, tabs, tree rows, badges and field labels |
| `body` | 17 px | paragraphs and primary content |
| `cardTitle` | 18 px | compact card and component-section titles |
| `title` | 20 px | panel and modal titles |
| `heading` | 24 px | section headings comparable to H2 |
| `display` | 30 px | top-level screen headings comparable to H1 |

Feature code obtains these sizes through `Theme::TextPx` and selects the font
family or emphasis separately. It must not introduce raw visible font sizes.
Theme overrides may customize the scale, but normalization preserves a 16 px
minimum and the ordering `body <= cardTitle <= title <= heading <= display`. Component-size
tokens may change padding and interaction geometry without making visible text
smaller than the active `caption` role.
The compact font atlas starts at 16 px. Windows uses Segoe UI with bundled Inter as fallback. Atlas sizes measure line height, not CSS em size. Existing callers keep their
semantic roles; custom themes specifying smaller font bases, caption, label,
or component text are raised to the minimum when loaded.

Bottom-dock tabs share the semantic `BottomDockToolbarSurface`,
`BottomDockContentSurface`, and `BottomDockControlSurface` theme roles. The
toolbar is intentionally elevated above the content surface; individual tabs
must not replace this hierarchy with feature-local toolbar colors.

Every bottom-dock pane uses the shared `GlobalDockPaneLayout` metrics and region
partitioning. A pane may omit its top toolbar or request a left rail; its content
extends to the bottom of the dock without a pane footer. Panes do not redefine
the canonical toolbar, control, table, or spacing dimensions. `GlobalDockPanel` owns registered panes through
`IGlobalDockPane`; built-in and internal module-provided panes use the same
stable identity, localization-key, attach/detach, and draw contract. Pane
registration is completed before panel attachment so service lifetimes remain
explicit and the frame-hot draw path performs no ownership mutation.

User-facing component text uses `UiText` rather than raw visible strings:

```cpp
enum class UiTextKind {
    LocalizedKey,
    ResolvedDisplayText,
    TechnicalText,
};

struct UiTextArgument;

struct UiTextArguments {
    std::span<const UiTextArgument> values;
};

struct UiText {
    UiTextKind kind = UiTextKind::ResolvedDisplayText;
    std::string_view value;
    UiTextArguments args = {};
};
```

`UiText` may represent a localization key, already resolved display text, or
non-localized technical text depending on the surface contract. Visible labels,
tooltips, placeholders, and accessibility labels follow the same localization
rules. Visible text is never used as the only ImGui identity; stable `UiId`
values remain the source of widget identity.

Localized `UiText` may carry typed formatting arguments. Components do not build
user-facing sentences by concatenating translated fragments; complete messages
come from one localization entry so pluralization, word order, and bidirectional
text remain correct.

Text views passed through props are consumed during the component call. Any text
retained beyond the current frame, including delayed tooltips, accessibility
snapshots, component-gallery captures, or test snapshots, is copied into owned
storage by the retaining system.

Text primitives route through the GUI text system before submitting text to
Dear ImGui. Font fallback, glyph coverage, shaping, bidirectional ordering,
truncation, ellipsis behavior, and tooltip fallback are handled consistently in
that path. Feature code does not call raw ImGui text rendering for user-facing
strings.

## Component Contract

Components are reusable functions or focused objects with explicit inputs,
outputs, and optional local state.

```cpp
enum class ComponentSize {
    XS,
    Small,
    Medium,
    Large,
    XL,
};

enum class ButtonVariant {
    Primary,
    Secondary,
    Ghost,
    Destructive,
};

enum class IconPlacement {
    Leading,
    Trailing,
};

struct ButtonProps {
    UiId id;
    UiText label;
    UiText accessibleLabel = {};
    UiText tooltip = {};
    UiIcon icon = UiIcon::None;
    IconPlacement iconPlacement = IconPlacement::Leading;
    ButtonVariant variant = ButtonVariant::Primary;
    ComponentSize size = ComponentSize::Medium;
    bool enabled = true;
    bool loading = false;
    StyleProperties style = {};
};

struct ButtonResult {
    bool pressed = false;
};

ButtonResult Button(const ButtonProps& props);
```

Component rules:

- Inputs are passed through typed `Props` structures.
- User interaction is returned through result values, commands, or callbacks.
- Business logic and project mutation do not live inside components.
- Persistent state is owned by the calling feature or an explicit state object.
- Primitive-local state is limited to ephemeral interaction state such as hover,
  active press, keyboard focus, transient text-edit composition, or bounded
  animation progress. Persistent, project-affecting, or cross-frame feature
  state is passed through explicit state objects owned by the feature.
- ImGui IDs are stable and are not derived only from visible labels.
- Components do not access unrelated global GUI or editor state.
- Component APIs use semantic variants instead of raw colors and dimensions.
- Shared size values map to theme tokens; feature code does not choose control
  heights or padding with numeric literals.
- Loading controls preserve their geometry, prevent duplicate activation, and
  expose progress through the shared feedback primitives.
- Icon-only actions use the dedicated icon-button primitive and require an
  accessible label and tooltip.
- A control with visible text may use that text as its default accessible label;
  icon-only controls, ambiguous controls, and destructive actions provide an
  explicit accessible label and tooltip.
- Optional icons do not change the meaning of a semantic variant. Icon
  placement is explicit and layout remains stable when an icon appears.

### Icon ownership

Editor controls use `UiIcon` identities or resolve stable tokens through
`UiIconRegistry` at catalog and serialized boundaries. The registry is a fixed,
editor-owned table: each identity has one canonical token and one drawing
definition. Aliases map legacy or catalog tokens to an existing identity.

The drawing definition may use the editor's Material Symbols font, a Horo-owned
ImGui drawing routine, or a font glyph with a custom fallback. The font atlas is
built before the editor UI runs, so ordinary panel drawing cannot register new
glyphs or replace icon providers. Atlas glyph ranges are derived from the
registry's font-backed definitions. A runtime extension that needs custom artwork
must use a separate, explicitly owned asset and lifetime contract; it cannot
mutate the built-in icon table.

Panels select icons by meaning rather than by the visual source. The selected
scene object uses `UiIcon::SceneObject` in both Hierarchy and Inspector; the
package icon has its own identity even when it currently uses the same glyph.

- Primitive components remain feature-independent.
- Composite components are built by composing primitives.
- Screens, panels, and modal workflows orchestrate components and application
  use cases.

The same common API conventions apply where meaningful to fields, selects,
badges, menu items, and other controls:

- explicit stable identity
- `Small`, `Medium`, and `Large` sizing
- semantic visual variant
- enabled, disabled, loading, error, and focus state
- optional leading or trailing icon
- accessible label and tooltip metadata

`StyleProperties` carries opt-in call-site presentation such as filling the
available horizontal space and token-backed padding overrides. Component size
remains the primary geometry contract: `XS`, `Small`, `Medium`, `Large`, and
`XL` resolve font size, padding, minimum height, and icon size together.

Tooltips use the shared `Ui::ShowTooltip` or `Ui::ScopedTooltip` primitives.
Their surface, border, radius, padding, typography, wrapping width, and display
scale resolve from the active design tokens; feature code must not call raw
ImGui tooltip APIs or define local tooltip chrome.

The base values are theme data rather than component implementation literals.
Custom themes discovered under `~/.horo/themes/` may override them with:

```json
{
  "tokens": {
    "componentSizes": {
      "xs": {
        "fontSize": 12,
        "paddingX": 8,
        "paddingY": 3,
        "minimumHeight": 24,
        "iconSize": 12
      }
    },
    "styleSpacing": {
      "xs": 4,
      "s": 8,
      "m": 12,
      "l": 16,
      "xl": 24
    }
  }
}
```

The desktop editor applies the persisted appearance scale before drawing each
frame. Logical layout uses the user percentage times the display content scale
divided by framebuffer pixel density. SDL and the renderer retain ownership of
framebuffer conversion. The theme starts from its unscaled metrics on each
change, projects the same scale into native controls and design tokens, and
keeps visible text at or above 16 logical pixels. Existing glyph resources stay
valid while the logical scale changes. When the owning display reports a new
rasterizer density, the editor prepares a separate atlas before its next GUI
frame. The selected OpenGL, Metal or Vulkan owner stages the same RGBA source
through its canonical image registry. The editor publishes the atlas and font roles
together. The previous CPU atlas is retained until Dear ImGui begins the
new frame. Canonical frame retirement owns superseded managed textures.
OpenGL and Metal retain the native startup texture until backend shutdown.
Failed preparation preserves the active atlas and roles.

Shared text scopes still take resolved logical sizes. Desktop editor and native
GUI consumers must rebuild with the updated theme header because font scopes
now store the enclosing window's multiplier for restoration.

Not every primitive exposes every option. A control only exposes properties
that have a defined behavior and token mapping. Feature code composes or wraps a
primitive instead of adding one-off drawing branches to it.

New variants and sizes become part of the shared design-system contract. They
require semantic token mappings, component-gallery coverage, and behavior tests.
Feature-specific names such as `ReleaseBlue` or `HierarchyCompact` are not valid
shared variants.

## Component Categories

Primitives provide the shared visual vocabulary:

- button
- icon button
- text and heading
- text field
- numeric field
- checkbox
- select and combo box
- separator
- badge
- tooltip
- progress indicator
- modal surface
- context menu item

Layout components provide consistent structure:

- stack
- inline row
- grid
- spacing
- section
- panel
- split view
- scroll region
- toolbar

Composite components combine primitives into reusable behaviors:

- search field
- property row
- file picker
- color editor
- asset card
- tree item
- command palette item
- notification
- confirmation dialog
- empty state

Feature-specific behavior belongs in screens, workspaces, panels, and modal
workflows, not primitive components. Welcome and project-management screens use
the same primitives, themes, and layout components as scene-editing workspaces
and editor modals.

Primitive components do not publish to `EditorDataBus` or `EngineDataBus`.
They return interaction results to their owning feature. A screen, panel, tab,
or modal may then invoke a typed command or use case; the state authority
publishes the resulting notification after commit.

## Modal Workflow Surfaces

Large editor modals may contain internal navigation, forms, logs, progress, and
footer actions, but they are composed from the same primitives and semantic
tokens as other GUI surfaces.

The modal-surface primitive provides visual structure only. Exclusive focus,
input blocking, modal stack ownership, close policy, and focus restoration belong
to `EditorModalHost`.

The current GUI implementation exposes this structure through
`Ui::ScopedModalShell`. It owns responsive centering, shared title-bar chrome,
the close affordance, body/footer geometry, and the fixed footer surface.
`Ui::ModalSplitPane` composes an optional leading navigation/sidebar with a
scrollable primary pane. Modal workflows supply content and actions; they do not
redraw this chrome. Compact status metadata uses the semantic `Ui::Badge`
primitive rather than feature-local tag or pill drawing.

Rules:

- modal content fits within the editor client area at every supported UI scale
- long content scrolls inside the modal without moving footer actions off-screen
- keyboard traversal remains inside the active modal
- the dim layer uses semantic overlay tokens and does not replace input gating
- widget popups opened by a modal remain clipped and focused within that modal
- destructive confirmations use a child modal, not an ad hoc nested window
- background panels may appear disabled but cannot receive hidden input

See [Editor Modal Host](./editor-modal-host.md).

ADR-110 navigation documents, panels, operation projections and transient modals
reuse these fields, tables, badges, buttons, split panes, progress/status and modal
shells. Navigation/provider code does not draw feature-local pills or pass raw
ImGui through a provider extension. Long profile/asset/fingerprint values, narrow
docks and every disabled/loading/stale/error state retain the shared typography,
focus, scale and accessibility rules.

## Theme Model

The editor `Theme` and design tokens in this section style HoroEditor only.
[ADR-076](../../adr/076-runtime-ui-style-asset-token-and-inheritance.md) defines the
separate cooked Runtime UI style system. A game style cannot inherit this `Theme`,
reference an editor token, import `ImGuiStyle` or capture user workspace theme
preferences. Runtime-style authoring/preview uses an isolated Runtime UI adapter;
any explicit conversion creates reviewed runtime values rather than a live link.

All visual values are referenced through typed design tokens. Components do not
hardcode colors, font sizes, spacing, radii, or standard dimensions.

Inspector property rows obtain their vertical control separation from the
theme's `propertyRowGap` spacing token. Feature panels must not collapse or
override that gap with local cursor offsets.

```cpp
struct TypographyTokens {
    float bodySize;
    float labelSize;
    float windowTitleSize;
    float sectionTitleSize;
};

struct SpacingTokens {
    float xSmall;
    float small;
    float medium;
    float large;
    float xLarge;
};

struct Theme {
    TypographyTokens typography;
    SpacingTokens spacing;
    ColorTokens colors;
    RadiusTokens radii;
    SizeTokens sizes;
};
```

Components reference semantic tokens:

```cpp
theme.typography.windowTitleSize
theme.spacing.medium
theme.colors.surfacePanel
theme.colors.textMuted
theme.sizes.toolbarHeight
```

Raw literals such as a repeated `48.0f` title size or a direct RGBA color are
not valid component styling.

Visual literals are allowed only in versioned theme resource files and test
fixtures. They are not allowed in GUI component, panel, modal, or screen source
code. The generated or parsed typed `Theme` object is the only styling input
used during rendering.

## Token Categories

The theme system defines:

- typography: font family, weight, size, and line height
- colors: surfaces, text, borders, actions, status, selection, and overlays
- spacing: a consistent spacing scale
- dimensions: control heights, panel sizes, toolbar sizes, and icon sizes
- shape: corner radii and border widths
- interaction: hover, active, disabled, focus, and selection states
- motion: durations and easing metadata where animation is supported

Tokens use semantic names. Components request `colors.actionPrimary`, not
`colors.blue500`.

Motion tokens describe timing only. Animation state is owned by the caller, by
an explicit component state object, or by a bounded GUI animation registry keyed
by stable `UiId`. Components do not create hidden unbounded static maps or
global animation state.

## Theme Resolution

Themes are data-driven and resolved in layers:

```text
packaged base theme
        |
selected packaged or custom preset
        |
optional project branding hints
        |
personal token overrides
        |
runtime accessibility overrides
```

The resolved theme is immutable for a rendered frame. Theme changes are applied
at a frame boundary and propagate to every component using the affected tokens.

When Settings previews a theme or UI-scale change, its preview session updates
`ResolvedEditorSettings` and publishes an editor-session settings notification.
Panels, tabs, and modals invalidate presentation caches and read the resolved
settings on the next frame. They do not read controls or draft fields from
`SettingsModal`.

Theme files are versioned, validated, and produce actionable diagnostics for
unknown, missing, or invalid values. Invalid overrides fall back to the nearest
valid layer without corrupting the active theme.

The selected preset is resolved in this order:

1. `HORO_THEME_FILE`, when set for development or automated testing
2. `HORO_THEME`, when set to a registered preset ID
3. the user's persisted editor setting
4. the packaged default preset

`HORO_THEME_FILE` wins when both environment variables are present. Environment
selection is process-local and is never persisted back to user settings.
Project theme data is treated as optional branding hints and is applied before
personal token overrides. Users may disable project branding for the editor
chrome. Personal accessibility requirements remain the final authority for
minimum size, contrast, and reduced-motion constraints.

## Theme Files And Discovery

Theme presets use a versioned data format:

```json
{
  "schemaVersion": 1,
  "id": "user.midnight",
  "displayName": "Midnight",
  "extends": "horo.base-dark",
  "tokens": {
    "colors": {
      "surfacePanel": "#101722",
      "textPrimary": "#F2F5F8",
      "actionPrimary": "#3B8EF3"
    },
    "spacing": {
      "medium": 8
    },
    "radii": {
      "control": 4
    }
  }
}
```

Theme sources are:

- packaged presets in the application's read-only `themes/` resources
- custom presets in `~/.horo/themes/*.json` (current implementation; target:
  `Platform::UserConfigDirectory()/horo/themes/*.theme.json`)
- an optional project override at `<project>/.horo/theme.json`
- an explicit external preset selected through `HORO_THEME_OVERRIDE`

Current theme file format (flat, for rapid iteration):

```json
{
    "name": "Monokai",
    "WindowBg": "#272822",
    "ChildBg": "#1e1f1c",
    "Text": "#f8f8f2",
    "Border": "#49483e"
}
```

Target format (versioned, with inheritance):

```json
{
    "schemaVersion": 1,
    "id": "user.midnight",
    "displayName": "Midnight",
    "extends": "horo.base-dark",
    "tokens": {
        "colors": {
            "surfacePanel": "#101722"
        }
    }
}
```

Migration from flat to versioned format is planned. Custom presets discovered
at runtime are added to the theme selector alongside built-in presets.
an explicit rescan requested by Settings. Development builds may watch the
active external or custom preset file. Reload follows this contract:

1. Parse and validate into a candidate theme without changing the active theme.
2. Resolve inheritance and all override layers.
3. Atomically install the immutable resolved theme at a frame boundary.
4. Publish one settings/theme notification through the owning settings
   authority.

An invalid reload keeps the last-known-good theme active and reports a
structured diagnostic. Color, spacing, shape, dimensions, and motion changes
apply live. Typography changes that require a font-atlas rebuild are prepared
outside rendering and swapped at a safe frame boundary; they do not require an
application restart.

The local Debug watcher currently implements bounded background inspection of
the selected JSON source, owner-thread frame-boundary publication and a
`Theme::ThemeReloadedEvent`. Font-atlas replacement is not part of this watcher.
The optional native Windows/MSVC and macOS/AppleClang Debug RCC++ integration replaces actual registered
built-in GUI drawing through `GuiLive::IRegistry`, borrowed from `ThemeContext`.
Its typed dispatch preserves reference arguments and value/void results, rejects
signature mismatches, and publishes completed modules only before a frame. There
is no per-screen virtual interface. Feature targets own the registered sources.
`HoroGuiLiveAdaptersInternal` compiles the generated adapters and application
composition receives compiler metadata through its live host. `HoroEditorGuiLiveReloadHost` owns the shared
Windows/macOS runtime lifecycle; executable composition passes typed generated
build inputs, and native compiler/watcher selection stays in the private RCC++
backend. This is engine-development built-in GUI iteration only; project/game
source compilation and external plugins retain their separate authorities.
No repository-wide private include root
is published to the application.

The development import bridge resolves Horo/ImGui calls against the running
host, sharing its context, design tokens and service authorities. This trusted
built-in compiler path is distinct from external package schemas and does not
extend their capabilities. Editor/panel/modal objects remain host-owned and are
borrowed only for synchronous drawing. Member adapters bypass original virtual
tables explicitly. Common screen, workspace, dock and modal call sites own
dispatch; GUI drawing bodies contain no live-reload guards. Generated registrations
derive entry/signature identities and map polymorphic draws by their concrete
host type. `HoroEditorGuiLiveApi` owns `GuiLiveReload.h`, allowing the modal host
to dispatch through this backend-neutral contract without a dependency on
`HoroGui`. Modals never store the registry; headless hosts default to none.
Shared component and presentation-helper sources are compiled with registered
entries into one replacement module. Their inventory derives from the owning
`HoroGui`, `HoroEditorDesignSystem` and `HoroEditorSequenceTimeline` targets. Component implementations need
no per-file dispatch guard. Standalone widget consumers link
`HoroEngine::EditorDesignSystem`. Sequence timeline callers include
`Horo/Editor/SequenceTimelineControl.h` and link `HoroEngine::EditorSequenceTimeline`.
Its transient state is available separately through `HoroEngine::EditorSequenceTimelineModel`.
The existing GUI and document targets publish their respective sequence contracts to callers.
Standalone widgets and headless UI automation link ImGui core. Interactive
hosts that forward SDL window events to ImGui also link
`HoroThirdParty::ImGuiSdl3`.
The shell, status bar and snackbar use the same dispatch contract. Theme/font
authority and native source-widget/platform backends remain in the host.
Mutable state stays in original owners, rather
than module statics. Header, object-layout and signature changes require a host
rebuild/restart. A failed compile/link keeps the last working module. Disabled
builds use null dispatch and retain ordinary GUI linkage.
See [Local editor UI iteration](../../guides/editor-live-development.md) for its
explicit source scope and development-only build option.

## User Customization

Users can:

- choose a built-in or custom theme
- discover custom presets added to the user theme directory
- override individual semantic tokens
- change typography and UI scale
- export and import theme definitions
- restore individual values or the full theme to defaults
- preview changes before persistence

Theme configuration is stored independently from project scene data. Project
theme overrides are optional branding hints: they cannot silently replace
personal token overrides, accessibility settings, or reduced-motion
requirements.

## Accessibility

The design system records accessibility metadata even when the current Dear
ImGui backend cannot expose a complete native accessibility tree. Keyboard
access, visible focus, tooltips, accessible names, and test-visible metadata are
required baseline behavior from the first implementation. Native screen-reader
integration may be added per platform without changing component props.

[ADR-082](../../adr/082-runtime-ui-accessibility-capability-and-ownership.md)
applies the same truthful capability principle to Runtime UI: semantic metadata,
recording tests and native assistive-technology integration are distinct evidence
levels. Editor validation uses the versioned semantic schema but does not own or
patch live runtime nodes, settings, focus or platform dispatch.

The design system supports:

- global UI scaling
- minimum readable font and control sizes; the workspace global dock uses the
  compact typography token from its tab labels as its text-size floor
- contrast validation for semantic color pairs
- keyboard navigation
- modal focus trapping and deterministic focus restoration
- visible focus state
- color-independent status indicators
- reduced-motion preferences where motion exists

## Component Verification

Each shared component has:

- deterministic behavior tests for state and result contracts
- matrix coverage for supported sizes, variants, icons, loading, and disabled
  behavior
- identity and text-contract coverage proving labels, localization changes,
  tooltips, and accessible labels do not change stable widget identity
- text rendering scenarios for font fallback, shaping, bidirectional ordering,
  truncation, and tooltip fallback where applicable
- theme-token tests for required semantic values
- component-gallery matrix coverage for compact and comfortable density, long
  pseudo-localized labels, right-to-left layout where supported, high-contrast
  themes, and 125%, 150%, and 200% UI scales
- rendering scenarios for default, hover, active, disabled, focused, and error
  states where applicable
- screenshot baselines for stable representative themes
- at least one usage example or component gallery scenario

The GUI provides a component gallery that renders reusable components and theme
variants in isolation.

Theme-system verification covers schema validation, source discovery, selection
precedence, inheritance, environment overrides, live reload, last-known-good
fallback, and custom preset import/export.

GUI source review or static checks enforce the raw ImGui usage boundary:
feature screens, panels, tabs, and modal workflows do not bypass approved
design-system primitives for user-facing controls.

## Related Documents

- [GUI Screen Host](./gui-screen-host.md): top-level route and screen lifetime.
- [Editor Panel Host](./editor-panel-host.md): persistent workspace composition.
- [Editor Modal Host](./editor-modal-host.md): exclusive workflow presentation.
- [Input Architecture](../runtime/input-architecture.md): focus, capture, keyboard, and
  interaction-scope routing.
- [Configuration System](../foundation/configuration-system.md): theme selection,
  precedence, and immutable resolved settings.
- [Localization](./localization.md): translated text, font fallback,
  right-to-left layout, and pseudo-localization scenarios.

## Workspace transport and native decorations

The workspace toolbar uses the active `Bg0` surface for both native ImGui
window and menu-bar layers. The 44 logical pixel row presents a centered,
stable three-slot transport: Play/Stop, Pause/Resume and Step. These are shared
icon controls with hover, focus, disabled and persistent selected states.
The profile configuration action follows the transport when available width
permits it; application menus remain native on macOS. Engine version metadata
is not reserved space beside primary workspace actions.

The canonical `EditorPlayState` controls enablement and dispatch. Starting and
Stopping cannot admit a second transition, and Step is enabled only while
Paused. Icons produce existing typed workspace commands rather than controlling
or selecting runtime/render backends directly.

Executable composition owns `EditorWindowChrome`, a target-private native
adapter that receives the same theme surface before GUI frame traversal. It
caches applied surface/text RGB values, updates macOS transparent title-bar
background and light/dark appearance, and applies supported Windows DWM caption
attributes. An owned AppKit title-bar accessory renders the native window title
with the active text color so inactive-window title contrast remains readable.
Native handles and OS APIs remain inside platform-specific executable sources.
Linux server-side decorations remain window-manager owned because SDL exposes
no portable per-window caption color API. Native traffic-light/window controls
and operating-system status indicators retain their native behavior.

## Settings rows and heading casing

Descriptionless settings rows (including keymaps) measure their control group
once and center the label against that measured height. Equal theme spacing
above and below the row keeps both columns centered. Setting rows use whitespace
rather than dividers; only section headings retain their separator. Rows
with descriptions retain their existing wrapped two-column layout.

Settings section headings preserve localized title casing, such as `Input
Mapping`, rather than forcing uppercase at rendering time. English and Turkish
catalogs own their spelling; technical identifiers such as DX11 remain unchanged.

Settings footer actions measure localized labels with the exact button font role
and component padding. Minimum widths are lower bounds; UI scale applies once.
The action group remains right aligned and the status is clipped before that
group so long feedback cannot paint underneath the actions.

Viewport Scene review actions measure and wrap localized labels with the same
button font role and padding. Confirm impact, Apply, and Discard retain distinct
keyboard identities within the displayed review as the label layout changes.

Settings use a compact supporting-copy role: default 14 logical pixels, derived
from the active caption size at a 14/18 ratio and bounded below by 14 times UI
scale. This intentional settings-specific tier implements the compact settings
request; it does not shrink body labels, controls, hit targets or global caption
roles. Described rows wrap within the information column, use theme-backed small
cell padding and XS label/hint spacing without per-row dividers.
Groups use small leading and XS trailing gaps, with no leading gap for the first
group. The settings shell uses a 48-pixel header and 20/14 content padding; sidebar
rows retain a 32-pixel hit target with vertically centered text.

## Scale gizmo geometry

Scale handles are equal-edge cubes in the normalized gizmo world/local frame.
Their eight corners, axis shafts and face normals share the camera rotation and
pivot screen scale; faces never use a fixed 2D depth offset. Front-facing convex
faces are wound clockwise for ImGui antialiasing and supply the same polygons to
picking, with a small screen-space edge tolerance. Axes draw back to front; an
overlapping cube selects the nearest axis, and cube hits retain precedence over
shaft hits. The central uniform-scale handle and end-on fallback remain distinct.
Equal 3D axis lengths naturally foreshorten with camera orientation; normalizing
all screen lengths independently would misrepresent the world/local frame.

Context-menu row auto-fit measures the visible localized label (excluding stable
`###` IDs), optional icon, shortcut and submenu indicator. Popup width is bounded
by the display and the shared maximum. Labels reserve right padding and adornment
space; remaining overflow is ellipsized and the full visible label appears on
hover. Menu text retains its normal typography role.

### Physics component authoring

Add Component groups supported entries by Rendering, Audio, Gameplay, Scripts,
and Physics. Scripts lists registered behavior descriptors and provides the
existing source-creation workflow. Collider and Trigger Collider are separate
creation intents over the same typed collider model. A new local collider stages
an explicit static body when needed; this does not activate native Physics.

The main Physics form exposes editable properties and named collision-profile
and Physics-material references. Internal generation/schema/slot metadata is not
part of the main form. Component identity is a disabled input in Details.
Reference choices come from committed project settings and the pinned asset
registry, refreshed on settings save and asset projection changes. Missing
references remain unresolved and receive actionable empty-state guidance; draw
must not read files or synthesize project identities. Apply and Discard retain
the existing detached transaction boundary.

### Host leave confirmations

Leave guards use the shared modal shell in its opt-in native modal-popup mode;
existing EditorModalHost surfaces retain their default window mode. The popup
mode adds balanced OpenPopup/BeginPopupModal/EndPopup ownership without moving
navigation policy into the design system. Callers skip body/footer rendering
when IsOpen is false. Header X and Escape map to Stay only when that action is
allowed by the current typed requirement. Footer actions are measured in their
actual font and locale, right-aligned with padding, and stacked at narrow widths.
Resolution occurs after the shell has closed, through the existing host revision
and allowed-action checks.

This additive C++ shell option changes ModalShellProps/ScopedModalShell layout:
rebuild GUI consumers and restart existing Live UI hosts before using the new
binary. Existing source callers keep their default non-popup behavior; only the
host leave view opts in. No extension C ABI changes. Render regressions cover
both default shell users and the popup mode, including localized narrow layouts
and allowed/disallowed close actions.
