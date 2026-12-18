# Build System

## Purpose

This document defines the CMake-based build system for Horo Engine. It covers
target organization, dependency direction, CMake presets, dependency
management, and the rules for adding new modules and targets.

The build system is designed to be:

- deterministic across platforms
- cache-friendly for local development and CI
- explicit about dependencies between modules
- easy to extend without breaking downstream targets

## Source Encoding

C++ source files and narrow string literals use UTF-8. MSVC builds apply
`/utf-8` to C++ translation units so Unicode literals and filesystem fixtures
do not depend on the developer machine's ANSI code page. Existing native
workspace style tests retain their exact Japanese filename and displayed-label
checks. The headless workspace style suite is mandatory in Windows CI. C
translation units and non-MSVC compiler flags are unchanged.

## CMake Presets

CMake presets live in `CMakePresets.json` and `CMakeUserPresets.json` (optional,
local-only). Presets encode the build type, generator, toolchain, and common
variables so that every developer and CI job uses the same configuration.

### Canonical Presets

CMake presets encode the build type, generator, toolchain, and common variables.
They are orthogonal to build profiles: a preset selects *how* to build, while a
profile selects *what* to build.

| Preset | Generator | Build Type | Purpose |
|---|---|---|---|
| `debug` | Ninja | Debug | Local development, default |
| `xcode-debug` | Xcode | Multi-config, Debug default | macOS IDE project generation |
| `debug-msvc` | Ninja + MSVC | Debug | Windows local development |
| `release` | Ninja | Release | Release builds, packaging |
| `release-msvc` | Ninja + MSVC | Release | Windows release builds |
| `sanitizer` | Ninja | Debug | ASan/UBSan validation |
| `coverage` | Ninja | Debug | Coverage instrumentation |

Configure a preset once:

```bash
cmake --preset debug
```

Then build:

```bash
cmake --build --preset debug
```

Generator families never share a binary directory. In particular,
`xcode-debug` writes to `build/xcode-debug` rather than overriding the
generator of `debug` in `build/debug`. The Xcode preset does not configure
`CMAKE_C_COMPILER_LAUNCHER` or `CMAKE_CXX_COMPILER_LAUNCHER`; CMake documents
compiler-launcher integration for Makefile and Ninja generators, not Xcode.

### Windows MSVC Link Scheduling

Ninja schedules one MSVC link at a time for Horo executables, shared libraries,
and loadable modules by default. The pool applies to the product and isolated
profiles. C++ compilation and static archives use the ordinary Ninja job budget.

Set `-DHORO_NINJA_LINK_JOBS` to a positive integer to size the pool. A value of
`0` disables the Horo pool. Explicit CMake link pools take precedence.

## Build Profiles

A build profile selects which targets participate in a build. Profiles speed up
the developer loop by avoiding unnecessary targets.

| Profile | Builds | Required CMake state | Typical Use |
|---|---|---|---|
| `editor` | `HoroEditor` and everything it depends on | `HORO_ENGINE_BUILD_TESTS=OFF` | Full editor development |
| `cli` | `horo-engine`, `horopak`, and their dependencies | `HORO_ENGINE_BUILD_TESTS=OFF` | CLI tooling and CI |
| `runtime-only` | Foundation, Assets, Scene, Render, Physics, Audio, Network, Pipeline | `HORO_ENGINE_BUILD_TESTS=OFF` | Runtime/engine work without editor or GUI |
| `tests` | All test targets and their production dependencies | `HORO_ENGINE_BUILD_TESTS=ON` | Running the test matrix |

Profiles are passed to `dev.py`:

```bash
python3 scripts/dev.py build --profile cli
python3 scripts/dev.py build --profile editor
python3 scripts/dev.py build --profile runtime-only --preset release
python3 scripts/dev.py build --profile tests
```

`dev.py` maps each profile to both a set of CMake target names and the CMake
cache inputs required for those targets to exist. Profiles are not CMake
presets; they are developer-facing shortcuts layered on top of presets.

Before building, `dev.py` compares the selected profile and its configure inputs
with a stamp in the preset's build directory. A missing or changed stamp runs
CMake again with the profile's explicit values, for example:

```bash
cmake --preset debug -DHORO_ENGINE_BUILD_TESTS=ON
```

The script must not treat an existing `build.ninja` or IDE project as proof that
the build directory is configured for the selected profile. Switching from
`cli` to `tests`, or back, reconfigures before target selection. The `test`,
`test --all`, and test-building `check` commands use the same tests-profile
configure path rather than assuming Catch2 and test targets already exist.

Use `--module` to configure and build an isolated module directly.

```bash
python3 scripts/dev.py build --module editor-core
python3 scripts/dev.py test --module editor-core --suite HoroPCGSceneBakeTests
python3 scripts/dev.py test --module editor-workspace
python3 scripts/dev.py test --module editor-workspace --suite HoroWorkspaceDockRoutingTests
python3 scripts/dev.py test --module editor-viewport
python3 scripts/dev.py test --module editor-viewport --suite HoroEditorViewportProjectionTests
python3 scripts/dev.py test --module editor-viewport --suite HoroEditorViewportNavigationTests
python3 scripts/dev.py test --module editor-viewport-interaction --suite HoroEditorViewportInteractionTests
python3 scripts/dev.py test --module editor-viewport-scene --suite HoroEditorViewportSceneTests
python3 scripts/dev.py test --module editor-viewport-scene --suite HoroEditorViewportPickingCoreTests
python3 scripts/dev.py test --module editor-viewport-scene --suite HoroEditorViewportSnapshotTests
python3 scripts/dev.py test --module editor-viewport-markers --suite HoroEditorViewportLightMarkersTests
python3 scripts/dev.py test --module editor-viewport-markers --suite HoroTransformGizmoGeometryTests
python3 scripts/dev.py test --module editor-inspector
python3 scripts/dev.py test --module editor-inspector --suite HoroNavigationInspectorSessionTests
python3 scripts/dev.py test --module editor-inspector --suite HoroInspectorPresentationTests
python3 scripts/dev.py test --module editor-inspector --suite HoroEditorSceneDocumentValidationTests
python3 scripts/dev.py test --module editor-hierarchy --suite HoroEditorHierarchyProjectionTests
python3 scripts/dev.py test --module editor-prefab-hierarchy --suite HoroEditorPrefabHierarchyModelTests
python3 scripts/dev.py test --module editor-dock
python3 scripts/dev.py test --module editor-widgets
python3 scripts/dev.py test --module editor-ui-layout
python3 scripts/dev.py test --module extension-editor-forms
python3 scripts/dev.py test --module extension-editor-icons
python3 scripts/dev.py test --module extension-host
python3 scripts/dev.py test --module editor-settings
python3 scripts/dev.py test --module editor-source-widget --suite HoroSourceEditorWidgetTests
python3 scripts/dev.py test --module editor-startup-views
python3 scripts/dev.py test --module editor-startup-views --suite HoroProjectCreationViewPresentationTests
python3 scripts/dev.py test --module editor-ui-canvas --suite HoroEditorUiCanvasPresentationTests
python3 scripts/dev.py test --module editor-decision --suite HoroEditorDecisionCanvasRenderTests
python3 scripts/dev.py test --module editor-environment-query --suite HoroEditorEnvironmentQueryAuthoringTests
python3 scripts/dev.py test --module editor-environment-query --suite HoroEditorEnvironmentQueryWorkspaceSourceTests
python3 scripts/dev.py test --module editor-packages --suite HoroEditorPackageModalTests
python3 scripts/dev.py test --module editor-navigation-bake --suite HoroEditorNavigationBakeRenderTests
python3 scripts/dev.py test --module editor-input-mapping --suite HoroEditorInputMappingTests
python3 scripts/dev.py test --module editor-widgets --suite HoroEditorSequenceDocumentViewTests
python3 scripts/dev.py test --module editor-widgets --suite HoroEditorWorkspaceToolbarTests --suite HoroEditorAccessibilityContrastViewTests
python3 scripts/dev.py test --module host-protocols -R Mcp
python3 scripts/dev.py test --module render-graph
python3 scripts/dev.py test --module vfx-frame
python3 scripts/dev.py test --module input
python3 scripts/dev.py test --module asset-runtime
python3 scripts/dev.py test --module xr-runtime
python3 scripts/dev.py test --module ai-core
python3 scripts/dev.py test --module navigation-runtime
python3 scripts/dev.py test --module navigation-scene-model
python3 scripts/dev.py test --module physics-collision
python3 scripts/dev.py test --module audio-core
python3 scripts/dev.py test --module editor-audio-preview
python3 scripts/dev.py test --module network-core
python3 scripts/dev.py test --module animation-core
python3 scripts/dev.py test --module scene-source
```

The `editor-viewport-scene` profile builds the product's scene view, render
data, picking and placement code with its portable fixtures. Native GPU,
Scene extraction, and complete viewport host tests run in the product graph.

The supported module names include `editor-core`, `editor-workspace`,
`editor-viewport`, `editor-viewport-scene`, `editor-viewport-markers`,
`editor-inspector`, `editor-physics-inspector`, `editor-hierarchy`, `editor-prefab-hierarchy`,
`editor-dock`, `editor-widgets`, `editor-ui-layout`, `extension-editor-forms`,
`extension-editor-icons`, `extension-host`, `editor-modals`, `editor-settings`,
`editor-source-widget`, `editor-startup-views`, `editor-ui-canvas`, `editor-decision`,
`editor-environment-query`, `editor-input-mapping`, `editor-audio-preview`,
`host-protocols`, `render-graph`, `vfx-frame`, `input`, `asset-runtime`, `xr-runtime`, `ai-core`,
`navigation-runtime`, `navigation-scene-model`, `physics-collision`, `audio-core`, `network-core`,
`animation-core`, and `scene-source`. Each uses its own
CMake graph and output directory under
`build/modules/`. Both commands accept `-B` to reuse another output directory
configured for the same module. The first `build` configures with tests disabled
and builds the selected production target. The `test` command enables headless
tests in the same directory. Subsequent calls reuse the configured Ninja graph
when the requested settings match its cache. Ninja still regenerates the graph
when a CMake input changes. Explicit configure overrides and `--clean` use
the configure path. A production build preserves the existing test setting
unless `--no-testing` is passed.

Combine `--module` with `--suite <target>` to configure or reuse the module,
build only that test target and its dependencies, and run its matching CTest
entries. A CTest regex alone filters execution after the module build.

The scene document validation suite links the authored values and validation
rules without the scene document or GUI. Use it when changing name, camera,
audio source, or listener validation.
Repeat `--suite` to build several selected targets together and run their
matching cases. Every requested suite must contain a case after filtering.

```bash
python3 scripts/dev.py test --module editor-startup-views \
  --suite HoroProjectCreationViewPresentationTests --suite HoroProjectCreationControllerTests
```

`editor-startup-views` runs Welcome, Project Loading, and Project Creation
presentation tests in offscreen ImGui. The project wizard uses
`HoroEngine::EditorProjectCreationController` for draft validation. The
existing `HoroEngine::EditorProjectCreation` target still provides the
controller and owns the service that writes project files. Project opening,
persistence, and routing are validated in their integration suites.

The `editor-ui-layout` profile checks shared content region and modal shell
behavior offscreen using the production layout and theme targets. The
`editor-widgets` profile also checks their composition with shared controls.
Isolated profiles and the full build use the same ImGui and Catch2 target
definitions. The interactive Editor adds SDL and renderer adapter targets.
`HORO_ENABLE_IMGUI_UI_TESTS=ON` adds ImGui Test Engine sources and compile
definitions for that build tree.

The `extension-editor-forms` profile builds the declarative form model, semantic
layout and theme token validation with their headless tests. Its link graph is
limited to the extension schema and Foundation.

The `extension-editor-icons` profile builds the production SVG icon validator
and CPU rasterizer with their headless tests. LunaSVG and PlutoVG are private
dependencies of the rasterizer. The profile uses the same pinned sources,
disabled system font loading and license verification as the full Editor build.

The `extension-host` profile builds the production native extension host and
its dynamic service fixtures. It exercises negotiation, publication, lifetime,
shutdown and public header contracts. Its build graph omits the Editor GUI,
marketplace transport, built-in asset importers, signature provider and script
VMs. Product qualification exercises those integrations in their host builds.

The `editor-modals` profile builds the source document close confirmation,
Scene conflict comparison and their focused tests using the production
presentation targets. The workspace controller and change proposal targets
stay outside this profile.

The `editor-physics-inspector` profile builds the authored body, collider, and
constraint fields and runs their offscreen layout test. It uses the same
presentation target and typed Physics definitions as the Editor.

The `editor-audio-preview` profile builds the production preview and audio
frontend. It checks the public headers and runs frontend lifecycle and
streaming tests against Null audio.

The `editor-terrain-presentation` profile builds the production foliage palette
and terrain asset creation form with their offscreen tests. The workspace binds
the palette actions and the form's typed submission to the active project.

The `editor-settings` profile builds the same settings service and store as
the Editor and runs their headless configuration, persistence, migration,
keymap and localization tests. Local preview preferences are available from
`Horo/Network/NetworkPreviewPreferences.h` and the header-only
`HoroEngine::NetworkPreviewPreferences` target. Existing network consumers
retain access through `NetworkProjectSettings.h` and `HoroEngine::NetworkApi`.
The full Editor test target also checks that the settings service and Runtime
Console can share a configuration authority.

The `editor-dock` profile builds the shared Dock controls and the Build Output,
Console, MCP, Network, and Operations panes. Offscreen tests use the same pane
targets as the full Editor. The profile also builds the Audio, Performance, and
Physics preview panes from their sample data without runtime backends.
Asset Browser grid geometry and content projection also run here.
Actual build cancellation and workspace composition
are covered by their integration tests in the full profile.
Both configurations enforce the same transitive dependencies for the panes and
their offscreen tests. The `HoroEditorDockChecks` target builds the Dock suites
and can serve as the boundary for a diff-based run.

```bash
python3 scripts/dev.py impact -B build/debug --base origin/main --within-target HoroEditorDockChecks --test
```

The GUI live reload bridge produces the compiler response file and, on
Windows, the export definition for the Editor link step. Source-only
compilation uses the generated configuration header and leaves bridge
generation to the executable link.
The built-in registration objects compile in `HoroGuiLiveAdaptersInternal`
against the live reload API and RCC++ headers. They become part of `HoroGui`
when it is archived. Runtime replacements still use the actual GUI source
compilation settings from the host.

`cmake/isolated-build-profiles.json` defines the CMake cache flag, configure
entry point, and optional developer command target for each isolated profile.
CMake watches the manifest as a configure input. Entries with a build target
appear in `dev.py --module` selections. Android package qualification uses its
explicit toolchain configure flow.

For a native module profile, register its configure entry in the manifest. In
that entry, pass the shared target fragments to `horo_add_isolated_sources`
using paths relative to the source directory. Use
`horo_add_isolated_tests` with a fragment relative to the test directory when
the profile runs Catch2 tests. `horo_verify_isolated_links` can enforce the
production target's transitive link boundary. The full product and the profile
include the same target and test definitions.

For project metadata and network policy changes, the `project-network-settings`
profile builds the portable source reader and network settings against the
same generated compatibility catalog as the full product. It uses
`HoroNetworkProjectPolicy` for the network settings codec and its value
contracts. It configures no Editor, network messaging, transport backend
or migration executor.

```bash
python3 scripts/dev.py test --module project-network-settings --suite HoroProjectCompatibilityTests
```

The application, engine source and test directories use response files for
MSVC Ninja compile commands. The compiler reads staged include paths from the
file, keeping the Windows process command line within its length limit.

For daily changes in a configured checkout, select the actual module or test
target. This reuses the existing cache, compiler and feature options and lets the
generator rebuild the selected dependency graph. A generator still reconfigures
when a real configuration input changes.

The regular `dev.py build` and `dev.py test` commands also reuse a complete
Ninja configuration when their requested settings match its cache. A change
to the build type, test options, profile or explicit configure arguments
still runs CMake before building.

```bash
python3 scripts/dev.py build -B build/debug --target HoroEditorCore
python3 scripts/dev.py build -B build/debug --target HoroMcpRegistry
python3 scripts/dev.py test -B build/debug --target HoroMcpEditorTestTests -R '^HoroMcpEditorTestTests'
python3 scripts/dev.py test -B build/debug --suite HoroInspectorBehaviorBindingTests
python3 scripts/dev.py test -B build/debug --suite HoroSceneDocumentCoreTests
```

`build --target` accepts multiple explicit targets and keeps the configured
options. Targeted build and test commands use the CMake and CTest executables
recorded in that build's cache. Use a configure build when changing the
toolchain or enabled features.

`HoroEditorCore` builds the scene document and history, persistence and
recovery, source documents, change proposals, and workspace command contracts.
It works with the same configured tree as the product or with the graphical
Editor disabled. It is a build target. Consumers link the individual libraries
that own the contracts they use.

Editor-owned authoring code lives under
[`src/editor/core/`](../../../src/editor/core/README.md). Shared scene
formats, math and gameplay data stay in their owning libraries.

Use `HORO_HOST_PROTOCOLS_ONLY=ON` in a separate build directory to configure
CLI parsing, host error translation and MCP session and registry libraries.
The full executable hosts compose those same libraries with the product services.

```bash
cmake -S . -B build/host-protocols -G Ninja -DHORO_HOST_PROTOCOLS_ONLY=ON
cmake --build build/host-protocols --target HoroHostProtocols
cmake --build build/host-protocols
ctest --test-dir build/host-protocols --output-on-failure
```

Set `BUILD_TESTING=OFF` for a library-only build. The full build also runs the
CLI dispatcher fixtures that consume the native process interface.

Use the standalone widgets profile for work on the Editor design system,
common ImGui controls, icons, themes, contrast inspection, and sequence timeline.
The widget target definitions live in [`src/editor/widgets/`](../../../src/editor/widgets/README.md).
Its tests render into a headless ImGui context.

```bash
cmake -S . -B build/editor-widgets -G Ninja -DHORO_EDITOR_WIDGETS_ONLY=ON
cmake --build build/editor-widgets
ctest --test-dir build/editor-widgets --output-on-failure
```

`HoroEditorWidgets` builds just the production widget libraries. The
standalone profile uses the same implementations and test cases as the full
Editor build. `HoroEditorAccessibilityContrastViewTests` checks the same
contrast view with an offscreen context and no viewport renderer.

Use `editor-pcg` for the CPU evaluator, PCG document and preview sessions,
the workspace canvas model, or the offscreen preview surface. The draw tests
use the production UI controls. The Editor host, renderer and runtime Scene
stay outside this profile.

```bash
python3 scripts/dev.py test --module editor-pcg --suite HoroPCGWorkspaceModelTests
python3 scripts/dev.py test --module editor-pcg --suite HoroPCGTests --suite HoroPCGDocumentTests
python3 scripts/dev.py test --module editor-pcg --suite HoroPCGPreviewTests
```

Use `editor-decision` for Decision graph projection, history, canvas rendering,
sidecar storage and paired save recovery. The graph model, history and storage
suites build as headless targets. The history suite exercises the same owner
that the workspace uses for prepared root swaps and coordinated replay. The
render suite uses the production canvas and node editor in an offscreen ImGui
context.

```bash
python3 scripts/dev.py test --module editor-decision --suite HoroEditorDecisionGraphModelTests
python3 scripts/dev.py test --module editor-decision --suite HoroEditorDecisionGraphHistoryTests
python3 scripts/dev.py test --module editor-decision --suite HoroEditorDecisionCanvasRenderTests
python3 scripts/dev.py test --module editor-decision --suite HoroEditorDecisionAuthoringViewRenderTests --suite HoroEditorBlackboardPresentationTests
python3 scripts/dev.py test --module editor-decision --suite HoroEditorDecisionLayoutStorageTests --suite HoroEditorDecisionSaveJournalTests
```

Use `editor-ui-canvas` for the document view, inspector controls and detached
draft state. The production presentation target consumes portable UI Core
types. Its tests link the same production presentation and draft targets as
the Editor. The profile also builds the desktop Play caption overlay and
checks localized placement offscreen. Document, persistence and resource
tests run under their own targets.

```bash
python3 scripts/dev.py build --module editor-ui-canvas
python3 scripts/dev.py test --module editor-ui-canvas --suite HoroEditorUiCanvasPresentationTests
python3 scripts/dev.py test --module editor-ui-canvas --suite HoroEditorViewportPlayCaptionsTests
```

Use `editor-xr-simulator` for the headset-free simulator and its editor panel.
The profile builds production panel and control drawing with the backend-neutral
simulator, Input, and Localization. Its tests use offscreen ImGui and run
independently of the workspace and native XR backends.

```bash
python3 scripts/dev.py test --module editor-xr-simulator --suite HoroEditorXRSimulatorPanelTests --suite HoroEditorXRSimulatorControlsTests --suite HoroXRSimulatorTests
```

Use `editor-source-interaction` for lexical analysis, detached edit planning,
and source-review transactions. The edit-planning suite builds the lexical
and language-result targets. The source-review suite builds document
ownership, persistence, and proposal history. Both suites run in the
headless profile.

```bash
python3 scripts/dev.py test --module editor-source-interaction --suite HoroSourceInteractionTests
python3 scripts/dev.py test --module editor-source-interaction --suite HoroSourceReviewTests
```

Use the isolated source profile to build the Editor Core and produce its SDK.
It configures the shared authoring libraries and their pinned JSON dependency.
Keep its build directory separate from the full application build. This
example uses a single-configuration Debug build.

```bash
cmake -S . -B build/editor-core -G Ninja -DCMAKE_BUILD_TYPE=Debug -DHORO_EDITOR_CORE_ONLY=ON
cmake --build build/editor-core --target HoroEditorCore
cmake --install build/editor-core --component HoroEditorCoreSdk --prefix build/editor-core/sdk
ctest --test-dir build/editor-core -R '^HoroEditorCoreSdkExternalConsumer$' --output-on-failure
```

Set `CMAKE_PREFIX_PATH` to the installed SDK prefix in the consumer, use
`find_package(HoroEditorCore 0.4.0 EXACT CONFIG REQUIRED)`, and link the owning
library such as `HoroEditorCore::SceneDocument`. Other entry points are
`ScenePersistence`, `SourceDocuments`, `ChangeProposals` and
`WorkspaceCommandContracts` in the same namespace. The package is a C++
development artifact. Use the same platform, architecture, compiler version,
build configuration and C++ ABI flags as the producer. Configure multi-config
consumers with the configurations present in the installed SDK. Independently
distributed binary extensions continue to use the [versioned extension C ABI](../extensions/plugin-system.md).
The `HoroEditorCoreSdkExternalConsumer` test relocates the package and builds an
external executable that reviews an authored scene change and undoes it.
It runs in the isolated profile and in full builds configured with
`HORO_INSTALL_EDITOR_CORE_SDK=ON`.

Use `--source` to find and build the configured CMake targets that compile a
translation unit or have a recorded dependency on a header. Paths are relative
to the checkout root, and the option can be repeated. `graph --source` inspects
the existing graph without building.

```bash
python3 scripts/dev.py graph -B build/debug --source src/runtime/save/SaveCommands.cpp
python3 scripts/dev.py build -B build/debug --source src/runtime/save/SaveCommands.cpp
python3 scripts/dev.py build -B build/debug --source src/runtime/save/SaveCommands.cpp --compile-only
python3 scripts/dev.py build -B build/debug --source src/runtime/assets/runtime_provider/AssetProviderRead.h
```

Source selection supports single-config Ninja. The build refreshes the Ninja
manifest before finding owners, so CMake target moves take effect. Header
selection uses only compiler dependencies Ninja already recorded for objects
that still belong to the current graph. A clean or partially built directory
can therefore lack some consumers. Use `--target` to check a specific
application or test suite, including a consumer that has never been built.

Use `--compile-only` for a compiler check. Ninja builds the selected object
files and precompiled headers along with their prerequisites.
Build the owning target or run a test suite when you need updated libraries,
executables, or link-time validation.

Add `--within-target` to a source-only compiler check when a shared header has
consumers across several modules. It selects matching objects and precompiled
headers reachable from that target in the configured Ninja graph.

```bash
python3 scripts/dev.py build -B build/debug --source include/Horo/Editor/EditorGuiContext.h --compile-only --within-target HoroWorldLayerOutlinerRenderTests
```

Use `test --suite` when the executable target and CTest suite share a name. The
command builds that target and selects its exact test name and its namespaced
cases. Use `test --target` with an explicit filter when the names differ.

`HoroModuleScriptHeadlessTests` checks in-process extension hosts, source
admission, and script authoring queries. `HoroModuleScriptProductHostTests`
checks Editor Play and project recovery. `HoroModuleScriptCliTests` runs the
scenarios that launch the native `horo-engine` executable. The Windows preset, macOS
reference SDK job and local cross-module runner select these three suites and
`HoroScriptModuleRuntimeAdapterTests` for Lua and JavaScript parity. The macOS
job requires test discovery for each executable and archives separate JUnit
files with the SDK results.

### Changed-file build impact

```bash
python3 scripts/dev.py impact -B build/debug --base origin/main
python3 scripts/dev.py impact --dirty --module auto -B build/debug --compile-graph
python3 scripts/dev.py impact -B build/debug --source src/runtime/save/SaveCommands.cpp
python3 scripts/dev.py impact -B build/debug --base origin/main --compile-only -j 4
python3 scripts/dev.py impact -B build/debug --source tests/unit/editor/EditorWorkspaceControllerBlackboardTests.cpp --compile-graph
python3 scripts/dev.py impact --module editor-widgets --source src/editor/widgets/controls/EditorUiLayout.cpp --test
python3 scripts/dev.py impact --module auto --source src/editor/screens/workspace/panels/game/GameViewportPresentation.cpp --test
python3 scripts/dev.py impact --module auto --source src/editor/core/workspace/WorkspaceDockLayoutState.h --compile-graph
python3 scripts/dev.py impact --module auto --source src/editor/core/document/SceneDocumentSnapshot.h --within-target HoroEditorSceneRuntimeConversionTests --test
python3 scripts/dev.py impact --module auto --base origin/main --compile-graph
```

For a single implementation change, name the suite that exercises that code.
The Editor layout and live-workspace CLI suites build in their own profiles.
A Runtime Scene Core change can use the scene lifetime suite in an existing
product graph. The host-protocol profile also covers CLI registry and MCP tool
registration. The input profile covers the runtime input collector.

```bash
python3 scripts/dev.py impact --module editor-ui-layout --source src/editor/widgets/controls/EditorUiLayout.cpp --within-target HoroEditorUiLayoutTests --test
python3 scripts/dev.py impact -B build/debug --source src/runtime/scene/RuntimeSceneView.cpp --within-target HoroRuntimeSceneVfxBoundaryTests --test
python3 scripts/dev.py impact --module host-protocols --source apps/horo-engine/cli_host/WorkspaceLiveCli.cpp --within-target HoroWorkspaceLiveCliTests --test
python3 scripts/dev.py impact --module host-protocols --source src/cli/CliCommandRegistry.cpp --within-target HoroCliCommandRegistryTests --test
python3 scripts/dev.py impact --module host-protocols --source src/mcp/McpToolRegistry.cpp --within-target HoroMcpRegistryTests --test
python3 scripts/dev.py impact --module input --source src/runtime/input/RawInputCollector.cpp --within-target HoroInputTests --test
```

The `--base origin/main` command uses the merge-base diff and local tracked or untracked
edits. Use `--dirty` for staged, unstaged, and unignored untracked changes in
the current worktree. It retains both sides of moves and uses the same target
routing and validation. Choose one selector from `--dirty`, `--base`, and
`--source`. The report lists Markdown under `docs/architecture/` and `docs/adr/`
separately so these notes can accompany source changes without widening the
native build. The `--source` option investigates the given files. For resolvable translation
units it refreshes the configured single-config Ninja graph and emits JSON
with each file's owning targets, the affected executables and loadable
libraries, and their union as `build_targets`. Run it against each relevant
configured build profile to see platform-specific consumers.

For a header staged by several profiles, `--within-target` restricts automatic
selection to configured Ninja graphs containing the requested target. The
selected graph still needs current compiler dependency records for the scoped
check. If several profiles qualify, choose one through `--module NAME`.

Use `--module` to select an isolated profile by name. It uses
`build/modules/<name>` by default and configures a missing Ninja tree with tests
enabled. Specify `-B` alongside the module to use a different output directory
for the same profile. Existing compiler and build-type settings are preserved.
`--test` enables CTest in that tree if necessary. A mixed diff can include files
outside the module's graph, so pass `--source` to focus on known module inputs.

`--module auto` uses the Ninja graphs already configured under
`build/modules/`. Pass C, C++ or Objective-C sources and staged headers, or use
`--base` for a diff with those inputs and architecture notes. The diff uses the
same merge base and working tree as the explicit-profile command. Architecture
notes appear in the report as documentation.
When the build lease is available, the planner runs Ninja's public-header
inventory check in one configured profile. Profiles using the same CMake and
validated inventory can reuse that result for the current routing pass when
their Ninja regeneration inputs are present, current, and have a supported
layout. Once a receipt can be reused, independent profile checks share the
`--jobs` budget. Each worker refreshes stale manifests and reads the resulting
graph for one profile at a time. CMake continues to serialize configuration
for profiles with the same FetchContent cache. The selected graph also
refreshes before resolving the build or test scope. With `--within-target`,
source queries inspect only the requested targets' prerequisites. A source
qualifies for a profile when its compiler rule belongs to the requested graph.
An `impact` request that only reports can run while another command holds the
lease. It uses the configured Ninja graphs without changing them and marks its
JSON report with
`"graph_source": "configured-snapshot"`. A header report also needs current
compiler dependency records. Retry after the active build if the graphs or
required records change during the read, or if the graph is missing or the
records are insufficient.

When profiles compile a translation unit for the same set of CMake targets,
the planner uses the profile that declares those targets as its own. Each
profile declares its default target and can list additional `impact_owners`
in `isolated-build-profiles.json`. This keeps focused tests with the feature
that owns the changed code. The planner checks those compiler owners again
after refreshing the selected graph. Among the remaining candidates it prefers
a single profile covering the group. When inputs have different owners, each
input must have a unique profile and the report lists one plan per module.

Add `-B` with `--module auto` for a patch that spans isolated modules and the
product. The planner uses the supplied product Ninja graph for files with no
configured isolated owner. Each plan reports its `build_directory`. The
product plan has a null `module` value. Execution requires an exact scope in
every selected graph. The product graph needs `BUILD_TESTING` and a configured
CTest inventory for `--test`.

```bash
python3 scripts/dev.py impact --module auto -B build/debug --source src/editor/screens/workspace/panels/game/GamePanelView.cpp --source apps/HoroEditor/main.cpp --compile-graph
python3 scripts/dev.py impact --module auto -B build/debug --base origin/main --compile-only -j 4
```

For header routing, CMake records the source path of each staged header in
`target-includes/forwarded-headers.txt`. Reconfigure a module once to generate
the inventory. Build, test and compile-only requests wait for the lease,
refresh the graphs and verify compiler dependency records before executing
all selected plans under that lease. Use `--module NAME` or an explicit build directory for private headers,
ambiguous ownership or build configuration changes. Use the product build
directory to validate a header across product targets. Target comparisons
require a single graph.

Translation units are queried in batches so large diffs reuse each Ninja graph
load. Missing owners leave the scope unresolved, including when Ninja returns
only part of a batch before encountering an unknown source.
The impact planner asks Ninja to run CMake's built-in help target before
querying ownership. This refreshes the manifest once, with its normal glob
checks and no product compilation.

Use `--compile-only` to check a diff by passing its exact `compile_outputs` to
Ninja. It compiles those objects and their prerequisites without requesting the
affected libraries or executables. Unresolved scope requires an explicit fallback.
Use `--compile-graph` to inspect that object graph before compiling. It counts
selected and prerequisite CMake objects separately and groups the prerequisites
by their owning targets. It includes order-only edges such as generated
test module prerequisites. Warm builds can reuse existing objects, so the counts
describe reachability rather than scheduled work.
Supply `--fallback-target` with `--compile-only` to explicitly compile the
objects in a known target's graph when the exact scope is unresolved. This
works before compiler dependency records are available and leaves link and
test execution to the usual build and test commands.
When the fallback matches a single `--within-target`, the planner can reuse
valid records to omit unaffected objects. The report lists the conservative
selection under `fallback_compile_outputs`. It includes known consumers,
objects whose records could not establish coverage, and dependents of
precompiled headers in that selection. The fallback uses the complete target
graph if Ninja cannot establish the boundary or a required PCH is missing.

```bash
python3 scripts/dev.py impact --module editor-widgets --source include/Horo/Editor/EditorUiLayout.h --compile-only --fallback-target HoroEditorUiComponentsRenderTests
```

Use `--build` for link validation and `--test` for behavioral validation.

Repeat `--within-target` to limit the plan to the combined prerequisite graph
of named targets. The report includes those boundaries and counts shared
objects once. Once the planner verifies the selected graph's compiler records,
it skips inputs with no consumers inside the boundary. Missing source owners
and incomplete compiler records still require fallback validation. A fallback
target can be paired with a single matching boundary.

```bash
python3 scripts/dev.py impact -B build/debug --base origin/main --within-target HoroGlobalDockConsolePaneTests --test
python3 scripts/dev.py impact --module editor-viewport --source src/editor/screens/workspace/panels/game/GameViewportPresentation.h --within-target HoroGameViewportPresentationTests --within-target HoroEditorViewportNavigationTests --test
```

For header edits the plan requires valid compiler dependency records for
objects outside the compile selection and checks configured precompiled headers.
When `MSVC` emits a PCH as a companion to a compiler object, the plan checks
the PCH exists and uses Ninja's record for the producer object. When that PCH
is selected, the plan also compiles its configured dependents.
With `--within-target`, Ninja can list just the selected records in one
query. Large selections stream the log once. Objects selected through a source
or a recorded header match already enter the compile plan, so stale inputs in
those records do not block selection. Every object outside the selection still
needs a current record for its primary source and unchanged dependencies.
A CMake regeneration can leave unaffected object files current. For an older
record outside the selected compile outputs, the planner asks Ninja to check
the commands and dependencies in a dry run. A dirty result keeps the
full-profile fallback.
A clean or partially built selected graph, a requested CMake file change, or
an input with unresolved ownership yields `full-profile`. Without an explicit
target boundary, a header with zero recorded consumers also yields
`full-profile`. Use the profile's normal validation scope in those cases.

To audit header reach after a complete build of a clean revision, capture the
compiler's input records from its configured Ninja graph:

```bash
python3 scripts/capture_header_dependencies.py -B build/ci --revision HEAD --within-target all
```

The JSON records the built revision, target boundary, compiler outputs, and
the consumers of tracked and generated headers. Ninja verifies every compiler
record in the requested boundary before the capture is emitted. Paths in the
report are relative to the checkout or the build tree. Generated headers are
listed separately because the compiler can open a configured copy without
opening its tracked source. The capture records the exact compiler recipe
fingerprint, the observed build header hashes, and an ordered dependency digest
per compiler output. The dependency digest binds the resolved paths and file
contents, including dependencies outside the tracked header inventory.

A configure-only successor can check that evidence against the expected base.

```bash
python3 scripts/capture_header_dependencies.py -B build/ci --revision HEAD --within-target all \
  --prepare-generated --check-profile /path/to/baseline.json --base "$HORO_PR_BASE_SHA"
```

The comparison requires the exact Git merge base, in-place tracked header
edits, and matching compile recipes. Use the same checkout and build path
spelling because include search paths are part of the recipe fingerprint.
CMake declares re-exports and copies in `target-includes/header-provenance.tsv`
using build-relative output, checkout-relative source, and operation. The
evidence reader admits rows only when the source is tracked as a regular
file and both paths resolve to regular files at their recorded locations.
An observed generated header must match its captured digest. A declared copy may
change when its tracked source changed and the configured bytes match that
source. The build-input preparation declarations in
`target-includes/preparable-compile-products.tsv` let Ninja refresh explicitly
registered outputs. The audit rejects a preparation graph that reaches a
compiler, linker, or unrecognized rule. The generated source
revision may change when its entire contents correspond to the exact base
and successor revisions. Its recorded consumers join the candidate scope.

Canonical Linux `main` Debug runs publish an immutable Actions artifact
after the full build. The PR job looks up the exact event base SHA in the
canonical CI workflow's main-branch push or manual runs. The runner profile
and producer attempt are part of the artifact name. The download checks
the repository and run identity, size, archive digest and payload name
before the profile audit reads the report.

On Linux with GNU compilers and no precompiled headers, add
`--verify-head-dependencies` to recheck the proposed exclusions. Ninja's
declared custom-command outputs before compilation must match the built base
and exist as regular files. This includes sibling outputs that the base compiler
may only have checked for existence. When requested, preparation runs the
registered generators before the audit. SDL's pinned Wayland scanner outputs
are derived from its configured target sources. The gameplay generator
registers each module's descriptor source in engine builds, and release-note
and project metadata generators register their owning outputs. Preparing a
registered output also materializes the other files from that same Ninja
command. With CMake 3.27 or newer, the gameplay command uses its explicit
source and input dependencies for Ninja generation. Linking the gameplay
module still requires its linked libraries. A Ninja dry run rejects products
that would still be regenerated.

The verifier then uses the configured compiler recipes in dependency-only
mode. Ninja reads the compiler depfiles in a temporary directory. The audit
compares each excluded output with its base record and reports how many
outputs it verified. Unrecognized recipes, missing inputs, and changed
dependency paths or bytes reject the proposed scope.

A successful scan maps the affected compile outputs to their configured
sources and owners, then follows the Ninja link graph to their executable and
loadable consumers. Compiler outputs affected only by the validated Git
revision header are listed separately so ownership checks can distinguish
routine provenance updates from feature code.

Use `--linux-header-audit` with
`.github/scripts/select_pr_debug_scope.py` to compare the observed header
candidates with the existing Linux source ownership and executable registry
without running a compiler scan.
Unregistered owners, an unexpected executable, and a loadable consumer all
leave the header edit outside the focused registration.

An existence query such as `__has_include` can change the tokens seen by the
compiler while leaving the dependency list identical. Add
`--preprocessor-proof` when capturing a GNU base, and pass it with
`--verify-head-dependencies` when verifying a successor. The base capture
checks the preprocessor's dependency records against the compiled records.
The successor compares dependency and preprocessed-output digests for every
omitted translation unit. Preprocessor output is hashed as it streams.

Pass one `--focused-target` per proposed build target, including the fixed
qualification targets, to verify the proposal's Ninja closure before running
GCC. Every candidate, including the Git revision object, must be present in
that closure. The proposal must build a strict subset of the reference
objects. The scan then checks only outputs outside the proposed closure.

The workflow uses these candidates for diagnostics. Admission also needs a
proof that costs less than the full Debug build. Clean PR jobs use the full
profile when they lack current header evidence.

The native Editor and CLI both read Git revision metadata from
`HoroProductSourceRevisionInternal`. The generated header belongs to that
target's single source file, so a new revision recompiles the metadata
object and relinks the hosts. The SDK packaging target uses the same
build-time Git refresh. The refresh records the checkout's HEAD and active
ref dependencies, including packed refs, reftable and linked worktrees.
An unchanged revision leaves the generated header and SDK metadata intact,
so Ninja can prove a no-op while checking the scope of a partial build.

Add `--build` to compile and link the listed targets in the same configured
profile. For an unresolved scope, provide the profile's established validation
target explicitly.

```bash
python3 scripts/dev.py impact -B build/debug --base origin/main --build -j 4
python3 scripts/dev.py impact -B build/ci-windows --base origin/main --build --fallback-target HoroCiWindowsChecks
```

The command reports an error before compiling when the scope is unresolved
and no fallback target was supplied. Use `--test` to build and run CTest cases
whose direct command uses a selected executable. GUI-labeled cases are
excluded. An empty match after a nonempty build plan is an error.

```bash
python3 scripts/dev.py impact -B build/debug --base origin/main --test -j 4
python3 scripts/dev.py impact -B build/ci --base origin/main --test --fallback-target HoroCiWindowsChecks --test-preset ci-windows-debug
```

With `--test-preset`, both discovery and execution use the CTest preset's
filter. Focused execution further restricts the cases to affected executables.
Fallback uses the complete preset, including its execution and report settings.
For profiles without a preset, the fallback label must describe the tests
covered by the fallback target.
Cases launched through a script or wrapper can use the profile's normal
CTest selection.

Windows PR jobs compare the plan with the existing `HoroCiWindowsChecks`
preset target after configuration. This produces counts
of directly affected objects and the full object graphs of the selected and
preset targets, including their overlap. Focused Windows Debug validation
covers C++ sources whose owning targets are registered with
`WINDOWS_FOCUSED_OWNER` on a direct Catch2 suite or with
`horo_register_windows_focused_test` for a standalone CTest executable.
CMake emits those registrations after configuration. A PR can combine these
modules and their test sources when the graph contains exactly their registered
direct test consumers. The selector checks that the report came from the
refreshed Windows preset graph and that the selected targets reach fewer compile
outputs than `HoroCiWindowsChecks`.
Header changes can use the same selection when the configured graph has complete,
current compiler dependency records and every affected compile target is registered.
The records must come from objects built against the current Ninja graph. A
fresh CI build directory or graph with older records uses the complete preset.
Camera projection builds with `editor-viewport` using the camera contract and
Foundation. `SceneComponents.h` still exposes `CameraProjection`. Consumers of
the enum alone can include `Horo/Runtime/Scene/CameraProjection.h` and link
`HoroEngine::SceneCameraContract`. Light marker picking and transform gizmo
geometry run in the `editor-viewport-markers` profile using offscreen ImGui
frames. Each test suite builds only its visualizer and shared dependencies.
Readers of light values can link `HoroEngine::RenderLightTypes` and include
`Horo/Runtime/Render/RenderLight.h`. `RenderScene.h` still exposes the same light
values to scene submission callers.

Viewport transform mathematics, pointer capture, and navigation participate through
their headless test targets. The navigation target takes routed input and camera
values. It returns an intent without depending on the workspace, settings store,
or ImGui. The desktop viewport adapter translates the intent into an Editor
command and manages the cursor. Desktop rendering keeps its existing validation.
Terrain authoring and cooking, Prefab hierarchy, Mixer documents, and World Bake
also participate. Animation graph documents, Blackboard schema documents,
Navigation Inspector sessions, Navigation project settings, and the PCG workspace
model use their existing headless suites. Navigation project settings also run
their standalone public-header consumer. Prefab hierarchy changes run the model,
document integration, and Scene Document suites. Terrain cooking changes also
validate the producers, render integration, and public-header consumers in the
Windows preset. Workspace
world-source changes run both the workspace and World Bake suites because the
bake application consumes the workspace model.
The focused runner requires the preset to discover a runnable case for
every selected executable, including standalone public-header consumers.
Register a suite only when its executable and the normal build prerequisites
provide everything its tests use.
Other changes and planning failures use the complete Debug preset.
Auxiliary configurations keep their existing validation paths.

```bash
python3 scripts/dev.py impact -B build/ci --base origin/main --within-target HoroCiWindowsChecks --compare-target HoroCiWindowsChecks
```

Linux PR jobs using the product Debug configuration check the combined Ninja
graph of `all` and the two explicit shader cookers. Focused validation covers
audited CLI and Editor unit-test
translation units, including layout, tables, notifications, UI components and
the status bar. It also covers the Animation document and Audio preview host implementations.
Editor console startup, image providers, Navigation Bake, presentation surface,
and user-state migration use their focused suites when the configured graph
matches their registrations.
CMake emits
`build/ci/linux-focused-tests.tsv` from Catch suite opt-ins. `LINUX_FOCUSED`
derives a suite's sole C++ source. A mixed target lists its qualifying sources
with `LINUX_FOCUSED_SOURCES`, and CMake validates that the target compiles them.

`horo_register_linux_focused_production` validates named C++ sources against
their CMake target and emits the source owners and exact executable paths in
`build/ci/linux-focused-production.tsv`. The registration distinguishes direct
test executables from build-only consumers such as the Editor application.
The selector and runner require the refreshed Ninja owner, build target,
executable and artifact sets to match the combined registrations. Changes to
headers, unregistered sources, build configuration or scopes with loadable
consumers use the complete Debug preset. Declared header ownership alone is
insufficient on a clean runner, where implementation targets can see the full
private `src` tree and lack compiler dependency records.

When the focused selection consists of registered unit-test sources, the Debug
job builds the selected test executables and their normal prerequisites. It
runs the discovered CTest cases for those executables. The complete Debug
preset and focused production changes, including mixed production and test
changes, build the Editor composition and run its OpenGL smoke with Mesa.
Focused production changes also keep the offline shader cookers and the CLI
and reference SDK qualifications. The selected cases use the normal
preset-filtered `build/ci/ctest.xml` report.

A suite can opt into early isolated Debug qualification by naming a profile
with `LINUX_ISOLATED_PROFILE` alongside its focused source registration. The
canonical main artifact records the owning test executable, its compile recipes,
and which compiler outputs consumed the source. When the exact PR base on the
same runner image supplies that evidence, a diff limited to edits of covered
test sources can select the recorded profiles before configuring the product.
Each isolated graph must register the same suites and match their product
compile recipes after normalizing checkout and build paths. Missing or
mismatched evidence sends the PR through the configured product path. Once
a plan passes, the job builds its selected test executables and writes the
JUnit results per profile. A failed selected build or test fails the job.

For an isolated Debug PR, a separate receipt from the same canonical main run
can also omit unchanged Linux qualification variants. Each variant needs a
successful native CTest run and a complete Ninja graph and compiler dependency
record. All edited test sources must be outside its declared inputs, observed
compiler inputs and CTest invocation metadata. Opted-in C++ files are test
implementation sources. Any runtime fixture they supply must be declared in
the build graph or the CTest command.

The receipt covers Release Audio, the three Navigation provider variants and
native OpenXR independently. A missing, incomplete or inapplicable receipt
keeps that variant's full configure, build and test path. Network validation
and the configure-only check for the disabled OpenXR graph have separate gates.

### Editor dependency map

The arrows show selected direct CMake dependencies. This map covers the Editor
composition and the shared contracts relevant to live authoring.

```mermaid
flowchart TD
    Editor[HoroEditor] --> Gui[HoroGui]
    Editor --> Services[HoroEditorServices]
    Editor --> ProductAdapters[HoroEditorScreenProductAdaptersInternal]
    Gui --> Shell[HoroGuiScreenHost]
    Gui --> NavigationBakeView[HoroEditorNavigationBakePresentationInternal]
    NavigationBakeView --> NavigationBakeWorkspace[HoroEditorNavigationBakeWorkspace]
    NavigationBakeWorkspace --> NavigationBakeContracts[HoroNavigationBakeContracts]
    Gui --> PackageView[HoroEditorPackageModalInternal]
    PackageView --> PackageSession[HoroEditorPackageAdapters]
    PackageSession --> PackageOperations[HoroPackageOperationContracts]
    Gui --> Startup[HoroEditorStartupScreens]
    Startup --> Shell
    ProductAdapters --> Shell
    Shell --> Frame[HoroRuntimeFrame]
    Shell --> Registry[HoroEditorServiceRegistry]
    Shell --> Import[HoroEditorAssetImportModal]
    Gui --> Design[HoroEditorDesignSystem]
    Gui --> Menu[HoroEditorMenuModel]
    Menu --> Primitives[HoroScenePrimitiveCatalog]
    SceneAuthoring[HoroSceneAuthoring] --> Primitives
    SceneAuthoring --> AudioSceneModel[HoroAudioSceneModel]
    Gui --> Status[HoroEditorStatusBarModel]
    Gui --> Notifications[HoroEditorNotifications]
    Gui --> Hierarchy[HoroEditorHierarchyModel]
    Gui --> Timeline[HoroEditorSequenceTimeline]
    Editor --> Console[HoroEditorRuntimeConsoleViewInternal]
    Services --> CanvasSource[HoroUiCanvasSourceHostInternal]
    Services --> ProjectMigrations[HoroProjectMigrations]
    CLI --> PrefabCook[HoroPrefabCookHost]
    PrefabCook --> CanvasSource
    PrefabCook --> ProjectMigrations
    Console --> Design
    Console --> ConsoleUI[HoroRuntimeConsoleUi]
    Console --> ConsoleScene[HoroRuntimeConsoleSceneInternal]
    Timeline --> Design
    Timeline --> TimelineModel[HoroEditorSequenceTimelineModel]
    Services --> TimelineModel
    TimelineModel --> SequenceAsset[HoroCinematicSequenceAsset]
    SequenceAsset --> AssetIdentity[HoroAssetIdentity]
    Assets[HoroAssets] --> AssetIdentity
    Assets --> Publication[HoroAssetSourcePublication]
    History[HoroEditorAgentHistoryInternal] --> Publication
    Publication --> AssetIdentity
    CollisionSettings[HoroProjectCollisionSettings] --> Publication
    CollisionSettings --> PhysicsModel[HoroPhysicsModel]
    Physics[HoroPhysics] --> PhysicsModel
    SurfaceSettings[HoroProjectSurfaceSettings] --> PhysicsModel
    SurfaceSettings --> Publication
    NavigationSettings[HoroNavigationProjectSettings] --> Publication
    EditorModel[HoroEditorModel] --> NavigationDocument[HoroEditorNavigationDocument]
    Gui --> ViewportState[HoroEditorViewportStateInternal]
    Gui --> SelectionState[HoroEditorSelectionStateInternal]
    Gui --> WorldSelection[HoroEditorWorldSelectionInternal]
    SelectionState --> SceneIdentity
    WorldSelection --> WorldWorkspace[HoroEditorWorldWorkspace]
    EditorModel --> WorldWorkspace
    EditorModel --> WorldPreview[HoroEditorWorldStreamingPreview]
    WorldPreview --> WorldWorkspace
    ViewportState --> SceneValues[HoroEditorScenePresentationValuesInternal]
    EditorModel --> SceneValues
    SceneValues --> SceneAuthoring
    NavigationDocument --> AssetIdentity
    Editor --> Panel[HoroMcpEditorCommandPanelInternal]
    Panel --> Design
    Panel --> Command[HoroMcpEditorCommandsInternal]
    Services --> Workspace[HoroWorkspaceCommandContracts]
    EditorModel[HoroEditorModel] --> SceneDocument[HoroEditorSceneDocument]
    Core[HoroEditorCore] -. build .-> SceneDocument
    Core -. build .-> ScenePersistence[HoroEditorScenePersistence]
    Core -. build .-> SourceDocuments[HoroEditorSourceDocuments]
    Core -. build .-> Proposals[HoroEditorChangeProposals]
    Core -. build .-> Workspace
    SceneDocument --> Primitives
    SceneDocument --> SceneEditPreparation[HoroEditorSceneEditPreparation]
    SceneEditPreparation --> GameplayAuthoringModel[HoroGameplayAuthoringModel]
    SceneEditPreparation --> SceneSourceModel[HoroSceneSourceModel]
    SceneSourceModel --> AISceneModel[HoroAISceneModel]
    SceneDocument --> PrefabAuthoring[HoroPrefabAuthoring]
    PrefabAuthoring --> AssetCatalog[HoroAssetCatalog]
    EditorModel --> PhysicsEditPreparation[HoroEditorPhysicsEditPreparation]
    PhysicsEditPreparation --> SceneEditPreparation
    EditorModel --> NavigationEditPreparation[HoroEditorNavigationEditPreparation]
    NavigationEditPreparation --> SceneEditPreparation
    Services --> Layout[HoroEditorWorkspaceLayout]
    Layout --> Workspace
    Gui --> Splitter[HoroEditorWorkspaceSplitterInternal]
    Splitter --> Input[HoroInput]
    Gui --> Registry[HoroEditorWorkspacePanelRegistry]
    Registry --> PanelContract[HoroEditorWorkspacePanelContract]
    PanelContracts[HoroEditorPresentationContracts] --> PanelContract
    PanelContract --> Localization[HoroEditorLocalization]
    Gui --> ViewportProjection[HoroEditorViewportProjectionInternal]
    Gui --> ViewportPicking[HoroEditorViewportPickingInternal]
    ViewportPicking --> ViewportProjection
    ViewportPicking --> ViewportScene[HoroEditorViewportScene]
    Gui --> AssetDropPolicy[HoroEditorAssetDropPolicyInternal]
    Gui --> AssetViewportPlacement[HoroEditorAssetViewportPlacementInternal]
    AssetViewportPlacement --> ViewportProjection
    AssetViewportPlacement --> Snapshot[HoroEditorViewportSnapshotInternal]
    Gui --> PrefabDropGeometry[HoroEditorPrefabDropGeometryInternal]
    PrefabDropGeometry --> AssetViewportPlacement
    PrefabDropGeometry --> SceneDefinition[HoroRuntimeSceneDefinition]
    Gui --> Extraction[HoroEditorRenderExtraction]
    Extraction --> Snapshot
    Extraction --> SceneDocument
    Snapshot --> ViewportScene
    Snapshot --> PrimitiveMesh[HoroPrimitiveMesh]
    PrimitiveMesh --> MeshData[HoroMeshData]
    Extraction --> SceneLights[HoroSceneRenderExtraction]
    MountedWorldHost[HoroMountedWorldHostInternal] --> WorldOrigin[HoroWorldRenderOrigin]
    WorldOrigin --> WorldStreaming[HoroWorldStreaming]
    SimulatorScene[HoroEditorXrSceneInternal] --> Extraction
    SimulatorScene --> SceneConversion[HoroEditorSceneRuntimeConversion]
    SceneConversion --> SceneDocument
    Extraction --> ViewportScene
    Gui --> Dispatch[HoroEditorGuiLiveApi]
    Services --> Dispatch
    Editor --> ReloadHost[HoroEditorGuiLiveReloadHost]
    ReloadHost --> Dispatch
    Command --> Workspace
    Panel --> Pipe[HoroWorkspaceLivePipeInternal]
    Panel --> Protocol[HoroWorkspaceLiveProtocolInternal]
    CLI[horo-engine] --> Invocation[HoroNativeCliInvocationInternal]
    CLI --> WorkspaceCLI[HoroWorkspaceLiveCliInternal]
    WorkspaceCLI --> Invocation
    WorkspaceCLI --> Pipe
    WorkspaceCLI --> Protocol
    Editor --> Immersive[HoroMcpEditorImmersiveInternal]
    Immersive --> Workspace
    Immersive --> SceneIdentity[HoroSceneIdentity]
    Immersive --> XRCore[HoroXRCoreApi]
    XRApi[HoroXRApi] --> XRCore
    XRApi --> RenderApi[HoroRenderApi]
```

Run `HoroWorkspaceLiveProtocolTests` for serialization and
`HoroWorkspaceLiveCliTests` for terminal command admission and native dispatch in the
`host-protocols` profile. Both suites build the production libraries.

```bash
python3 scripts/dev.py test --module host-protocols --suite HoroWorkspaceLiveProtocolTests
python3 scripts/dev.py test --module host-protocols --suite HoroWorkspaceLiveCliTests
```

Build `HoroEditorMcpCommandPanelTests` for panel interaction and
`HoroEditorWorkspaceCliIntegrationTests` on Windows for the full native
terminal and Editor workflow.

In Ninja builds, the CLI integration test builds its native CLI fixture at
executable link time. `HoroEditorWorkspaceControllerTests` does the same for
its gameplay modules and revision files. Use `impact --compile-only` to check
the C++ sources of either test using the generated fixture paths.

Editor panel checks can build the production code that owns each interaction.
Use the integrated Editor tests for workspace routing and multi-panel behavior.

```bash
python3 scripts/dev.py test --module editor-hierarchy --suite HoroHierarchyEditSessionTests --suite HoroHierarchyPanelRenderTests
python3 scripts/dev.py test --module editor-inspector --suite HoroInspectorEditSessionTests
python3 scripts/dev.py test --module editor-game-inspection --suite HoroGameInspectionTests
python3 scripts/dev.py test --module editor-dock --suite HoroAssetBrowserInteractionSessionTests --suite HoroAssetBrowserViewTests
python3 scripts/dev.py build --module editor-dock --target HoroEditorGlobalDockAssetViewInternal
python3 scripts/dev.py test --module editor-widgets --suite HoroEditorThemeLiveReloadTests
python3 scripts/dev.py test --module save-manager-projection --suite HoroRuntimeSaveManagerProjectionTests
python3 scripts/dev.py impact --module scene-source --source src/scene/cook/CookedSceneDefinition.cpp --test
```

In a configured Editor build, the Settings and World Composition presentation
tests build their production libraries and run without the Editor application.
The same build exposes a standalone AI authoring widgets target.

```bash
cmake --build build/debug --target HoroSettingsModalLifecycleTests HoroSettingsModalPresentationTests HoroWorldCompositionPresentationTests HoroEditorAiAuthoringWidgetsInternal
ctest --test-dir build/debug --output-on-failure -R '^Horo(SettingsModal(Lifecycle|Presentation)|WorldCompositionPresentation)Tests::'
```

The Source and World Composition profiles configure the same production
views as the Editor. They also expose focused test targets to the automatic
impact planner.

```bash
python3 scripts/dev.py test --module editor-source-widget --suite HoroSourceEditorWidgetTests
python3 scripts/dev.py test --module editor-world-composition --suite HoroWorldCompositionPresentationTests --suite HoroWorldLayerOutlinerRenderTests
python3 scripts/dev.py test --module editor-world-composition --suite HoroWorldSourceGeometryTests
python3 scripts/dev.py test --module editor-world-composition --suite HoroWorldSourceViewportTests
cmake --build build/debug --target HoroEditorUiCanvasPresentationTests
ctest --test-dir build/debug --output-on-failure -R '^HoroEditorUiCanvasPresentationTests::'
```

The geometry suite links the authored source model and viewport projection.
It can build and run without the World Streaming runtime, editable workspace,
or a GUI backend.
The viewport suite runs the source pointer and form interactions with offscreen
ImGui and detached document evidence. It links the production source tool and
shared controls within the same profile.

Build `HoroEditorSequenceTimelineTests` for the isolated timeline rendering path.
Build `HoroEditorUiComponentsRenderTests` for shared controls, icons, theme and
accessibility metadata. Use `HoroEditorRuntimeConsoleRenderTests` for the console
and its runtime diagnostic sources, and `HoroEditorIntegratedPanelRenderTests`
for the snackbar and workspace panels that require the GUI host.
`HoroTerrainViewportToolTests` exercises gesture cancellation and localized
Terrain controls with the document host and offscreen ImGui. The workspace
suite also exercises controller and Scene integration.
Build the screen host, Asset Import modal, and neutral GUI draw preparation checks directly
from an existing Editor configuration. These tests use the same production
targets as the Editor and omit the workspace, Play and native graphics backends.

```bash
cmake --build build/debug --target HoroEditorStartupScreens HoroGuiScreenHostLifecycleTests HoroGuiScreenPresentationTests HoroAssetImportModalLifecycleTests HoroAssetImportModalPresentationTests HoroEditorGuiCompositionTests
ctest --test-dir build/debug --output-on-failure -R '^Horo(GuiScreen(HostLifecycle|Presentation)|AssetImportModal(Lifecycle|Presentation)|EditorGuiComposition)Tests::'
```

Headless prefab cooking and Editor document sessions share the Canvas source
codec. Project compatibility preflight and migration transactions are owned by
`HoroProjectMigrations` and shared by the terminal and Editor.
Configure rejects a link path from the terminal or XR simulator sample to
`HoroEditorServices`.
Presentation contracts borrow the live drawing registry by pointer. Drawing
code that dispatches through the registry includes `GuiLiveReload.h` and links
the dispatch target directly. `HoroGuiLiveReloadDispatchTests` exercises
dispatch with the graphical Editor disabled.

Project authoring interfaces that borrow the mutation coordinator or lease
forward-declare it. Implementations that acquire or inspect a lease include
`ProjectMutation.h`. `HoroProjectMutationAdmissionTests` links the production
guard and native filesystem directly, so lock validation runs without the
Editor or migration pipeline.

Viewport projection, pixel mapping and picking-ray math use the camera values
target. `HoroEditorViewportProjectionTests` runs that code without the Editor
document model or a renderer. The viewport scene target owns render-scene
adapters, draw preparation and the borrowed picking view. Render extraction
supplies that view from the active snapshot. The picking target consumes
it synchronously, with no dependency on the document or extraction targets.
`HoroEditorViewportPickingCoreTests` exercises picking directly, and
`HoroEditorViewportPickingTests` covers the document-to-viewport path.
Asset drag payload validation and hierarchy drop rules use the lightweight
document revision and scene identity types. `HoroAssetSceneDropPolicyTests`
runs those rules independently. Viewport placement and previews use their own
target and consume render extraction at that boundary.

`HoroInspectorBehaviorPreparationTests` builds detached behavior edit
preparation and canonical fingerprinting from authored scene values.
`HoroInspectorBehaviorBindingTests` also builds the document and history owner
to verify commit, undo and rollback.
`HoroColliderEditPreparationTests` runs collider projection, geometry, snapping
and detached physics preparation. The scene document tests cover publication,
history and owner fences.
`HoroNavigationInspectorPreparationTests` builds detached navigation editing
and graph validation independently of the document and history owner.
`HoroInspectorBehaviorBindingTests` builds the authoritative scene document
target directly. The composed Editor model adds World Streaming and Play conversion.
`HoroSceneDocumentCoreTests` exercises camera, light, transform, component
identity, and Physics and Navigation Inspector transactions using the isolated
document target. Use `HoroSceneDocumentTests` for integration with runtime
conversion, rendering extraction, prefab workflows, and Editor services.
CMake checks the scene document's transitive link dependencies at configure
time. Import and cook execution, renderer targets, runtime AI, and networking
stay in their owning composition layers.
CMake also checks the viewport extraction closure. Its scene projection uses
authored values without pulling in the full Navigation API, audio capture,
gameplay module registration or committed World origin projection.
The menu, status bar and notification tests link their individual model or
service targets and can build with the graphical Editor disabled.

Inspect configured Ninja targets before building them.

```bash
python3 scripts/dev.py graph -B build/debug --target HoroEditorSequenceTimelineTests
python3 scripts/dev.py graph -B build/debug --target HoroEditorSequenceTimelineTests --dot > timeline.dot
python3 scripts/dev.py graph -B build/debug --target HoroEditorSequenceTimelineTests --timings
python3 scripts/dev.py graph -B build/debug --target HoroEditor --header-fanout
python3 scripts/dev.py graph -B build/debug --target HoroGui --direct --header-fanout
```

The summary counts unique CMake object outputs by owning target from the
configured build. Repeat `--target` to inspect multiple targets with shared
outputs counted once. The count describes the full dependency graph. Incremental
work depends on which inputs changed since the last build.

Add `--direct` to count only objects owned by the selected CMake targets.
It also scopes the compiler timing and header fan-out views. Use concrete
target names such as `HoroGui`. An aggregate build target can have zero
direct objects even when its dependency graph is large.

`--timings` reads each selected object's latest completed record in
`.ninja_log` and ranks targets by cumulative compiler job time. The report
includes the number of objects with recorded timings. Jobs can overlap, and
the records can come from different builds. The totals describe compiler work
across the selected objects.

`--header-fanout` ranks the 20 checkout headers seen by the most object files in
the selected graph. The report shows its compiler record coverage and excludes
generated forwarding headers and external dependencies. It reads the configured
graph and dependency log without starting CMake or compilation. Run it after
building the selected targets for more complete coverage. Use `impact` to check
the exact build scope of a proposed change, including dependency freshness.

Use `ninja -C <build> -t deps <object>` after compiling an object to inspect
the headers read by its compiler. Target links establish which modules can be
built in isolation. Compiler dependencies identify which public headers
invalidate objects across those modules.

Use `horo_forward_build_header` for build-tree headers that expose a single
internal contract. It preserves the output timestamp when the generated include
line is identical, so a CMake reconfigure leaves unrelated C++ consumers current.
The GUI live-reload export and response files also retain their timestamps
when regenerating from an equivalent compiler database. Its host export
inventory follows the targets that own the reloadable drawing sources.

The `editor-navigation-bake` profile builds the panel, confirmation dialog and
offscreen tests from the shared bake contracts. Product composition links the
same presentation target alongside its separately owned bake service. The
`editor-packages` profile similarly builds the package modal, its session and
offscreen tests against the operation contract.

```bash
python3 scripts/dev.py test --module editor-navigation-bake --suite HoroEditorNavigationBakeRenderTests
python3 scripts/dev.py test --module editor-packages --suite HoroEditorPackageModalTests
```

### Editor command tests

Use `HoroMcpEditorTestTests` for editor MCP command and transport tests.
`HoroMcpEditorGameplayTestIntegrationTests` covers the configured gameplay
test workflow with the native test service.

`HoroGameplayTestService` runs the configured test inventory and checks its
build identity through `HoroGameplayBuildInputs`. Both the build and test services
use that input identity and the same project lock path. Test-only consumers link
`HoroEngine::GameplayTestService`. Code that calls the build service includes
`GameplayBuildService.h` and links `HoroEngine::GameplayBuild`.
The native Navigation bake identity tracks provider sources and headers from
the bake host's configured link dependencies at build time. Content edits
refresh the generated identity only for consumers
of native Navigation baking. Adding or removing tracked inputs updates its file
inventory through CMake regeneration.
The inventory change updates existing native bake cache keys once.

The versioned Extension SDK keeps unchanged headers and staged tools across
CMake regeneration. Configure refreshes changed metadata and removes obsolete
package entries. Build targets stage the current tool executables.

The CLI profile is the default for headless CI jobs. It excludes:

- `HoroEditor`
- `HoroEngine::Gui`
- `HoroEngine::Mcp`
- `HoroEngine::EditorModel`
- `HoroEngine::EditorServices`
- renderer backends not required by CLI tools

This keeps CLI pull requests fast and avoids pulling GUI stack dependencies
when they are not needed.

Local development defaults to the `editor` profile because most contributors work
on the editor and runtime together. Headless CI jobs default to the `cli`
profile to minimize build time for tooling-only changes.

Developer build profiles are not product roles. In particular, `runtime-only`,
`cli`, a Release configuration, headless execution or renderer omission does not
mean client, listen-server or dedicated-server. Under
[ADR-103](../../adr/103-network-project-configuration-and-build-profile-ownership.md),
the product release profile produces a typed `NetworkArtifactPlan` naming exact
ADR-102 modes, targets, private providers, platform variants and qualification
evidence. Configure/build/package consume that pinned plan and fail if required
content is unavailable; they never infer network capability from a renderer/device
tier or silently include a server/provider target.

### Adding A New Preset

New presets must be reviewed if they change compiler flags, generator, or
toolchain. Presets are not the place for target-specific toggles; use target
options or per-target compile definitions for those.

## Target Hierarchy

Targets are grouped into libraries and executables. Library targets follow the
module structure defined in [System Design](../foundation/system-design.md).

`apps/CMakeLists.txt` is the assembly list for executable composition. It includes
the existing target declarations from their owning host:

- `apps/shared/cmake/Composition.cmake`: multi-host packages, signatures,
  module activation, Scene/Physics lifetime adaptation, animation identities and
  native navigation preparation.
- `apps/HoroEditor/cmake/Composition.cmake`: Editor-specific adapter libraries.
- `apps/HoroEditor/cmake/Host.cmake`: the graphical executable, platform setup,
  live UI, packaging and concrete backend selection.
- `apps/HoroEditor/cmake/ShaderTools.cmake`: offline graphical-product cook tools.
- `apps/horo-engine/cmake/Host.cmake`: terminal/network composition and its
  headless link-boundary check.
- `apps/cmake/SdkTools.cmake`: extension validation, conformance, package tools
  and SDK staging.

These files use `include`, retaining the `apps/` source and binary directory
scope. Relative sources, source properties and generated internal-header paths
therefore keep their existing identities. Target names, compile contracts and
dependencies remain explicit; this organization introduces no additional target
or public include root. Shared composition is declared before its consumers;
offline Editor tools follow the optional graphical executable so their existing
`if(TARGET HoroEditor)` attachment remains effective.

```text
apps/
    HoroEditor
    horo-engine
    horopak

mcp/
    HoroEngine::Mcp

extension/
    HoroEngine::PluginApi
    HoroEngine::PluginHost

editor/
    HoroEngine::EditorModel
    HoroEngine::EditorServices
    HoroEngine::EditorRenderExtraction
    HoroEngine::EditorViewportScene
    HoroEngine::EditorViewportOpenGL
    HoroEngine::EditorViewportMetal
    HoroEngine::Gui

application/
    HoroEngine::Application

pipeline/
    HoroEngine::Pipeline

render/
    HoroEngine::RenderApi
    HoroEngine::RenderFrontend
    HoroEngine::RenderBackendRegistry
    HoroEngine::RenderModuleAbi
    HoroEngine::RenderModuleHost
    HoroEngine::RenderOpenGL
    HoroEngine::RenderNull
    HoroEngine::RenderVulkan
    HoroEngine::RenderMetal
    HoroEngine::RenderD3D12

scene/
    HoroEngine::SceneModel
    HoroEngine::SceneRuntime

test/
    HoroEngine::TestSdk

physics/
    HoroEngine::Physics

audio/
    HoroEngine::AudioApi
    HoroEngine::AudioRuntime
    HoroEngine::AudioNull

network/
    HoroEngine::NetworkApi
    HoroEngine::NetworkRuntime
    HoroEngine::NetworkTransportNull
    HoroEngine::NetworkTransportGNS

asset/
    HoroEngine::Assets

platform/
    HoroEngine::Platform

foundation/
    HoroEngine::Foundation
```

Concrete renderer targets are equal sibling build products. Release profiles may
package each concrete renderer independently; building the editor core does not
require one installed product artifact to contain every renderer. Product
discovery and loading follow
[Renderer Distribution And Availability](../runtime/renderer-distribution-and-availability.md),
while development/test profiles may link concrete targets directly for fast
contract coverage.

Each target is declared in its own `CMakeLists.txt` with an explicit source
list. Globbing source files is forbidden.

```cmake
add_library(Application)
add_library(HoroEngine::Application ALIAS Application)

target_sources(Application
    PRIVATE
        src/OpenProjectUseCase.cpp
        src/SaveSceneUseCase.cpp
        src/BuildProjectUseCase.cpp
)

target_include_directories(Application
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(Application
    PUBLIC
        HoroEngine::SceneModel
        HoroEngine::Assets
        HoroEngine::Pipeline
    PRIVATE
        HoroEngine::CompileOptions
        HoroEngine::Platform
)
```

Namespaced aliases are the stable link API used by other targets. Commands that
create, modify, install, or export a target use its real name (`Application`),
not its alias (`HoroEngine::Application`).

### Initial Editor Bootstrap Targets

The first graphical editor bootstrap is split across narrow targets rather than
one monolithic GUI library:

```text
HoroEngine::EditorModel         scene document, selection, and viewport state
HoroEngine::EditorServices      project/settings/localization/input orchestration
HoroEngine::EditorRenderExtraction generic mesh snapshot and picking extraction
HoroEditorViewportProjectionInternal camera projection and picking-ray math
HoroEngine::EditorViewportScene render-scene and draw preparation
HoroEngine::Gui                 ImGui screens, modals, panels, and shared controls
HoroEngine::EditorViewportOpenGL matching app-private OpenGL GUI/texture bridge
HoroEngine::EditorViewportMetal matching app-private Metal GUI/texture bridge
HoroEngine::EditorSourceEditor  embedded source editor adapter, LSP/AI presentation hooks
HoroEngine::EditorGraphEditor   embedded node graph editor adapter
HoroEditor                      executable composition root
```

`apps/HoroEditor/main.cpp` owns process entry only and delegates to
`src/editor/app`. It must not accumulate editor architecture.

The initial backend dependencies are SDL3, Dear ImGui, and an OpenGL loader only
if the selected platform/toolchain path requires one. These dependencies are
private to the smallest Horo-owned adapter target. No SDL3, OpenGL, or raw Dear
ImGui backend type may appear in public Horo headers.

Screen, modal, panel, and design-system code is owned by `HoroEngine::Gui`.
Model and services targets do not link Dear ImGui, SDL, OpenGL, or Metal.
Backend-specific GUI texture resolution remains inside the matching app-private
viewport bridge and is selected only by `HoroEditor` composition.

Embedded editor-widget dependencies are private to their adapter targets:

- `HoroEngine::EditorSourceEditor` may depend privately on Zep. Public Horo
  headers expose source-editor value types and controller interfaces, not Zep
  types. `goossens/ImGuiColorTextEdit` remains the fallback for narrow text/diff
  surfaces if Zep proves too invasive.
- `HoroEngine::EditorGraphEditor` may depend privately on `imgui-node-editor`.
  `imnodes` remains an allowed fallback for prototype or simple internal graph
  tools.

These adapters do not own source-file persistence, language intelligence,
behavior validation, shader graph validation, or graph compilation. They render
and translate user interaction into Horo-owned commands.

### Audio Backend Composition

[ADR-067](../../adr/067-platform-audio-backend-strategy.md) owns the planned
output-backend target roles and supported 1.0 matrix. Common Audio API, model, and
runtime targets expose only Horo contracts. WASAPI, Core Audio, PipeWire,
SDL3Audio, and NullAudio are separate concrete targets with private dependencies
and target-platform guards; no backend publishes Windows SDK, Apple framework,
PipeWire/SPA, or SDL audio headers or usage requirements.

Executable composition roots link only the backend peers admitted by that product
and target OS, then call explicit inert registration functions before startup
selection. Linking SDL3 for windowing/input does not activate or require the
SDL3Audio backend. Minimal/headless products may link NullAudio only or omit Audio
entirely. Static initialization never enumerates or opens devices, initializes a
native service, starts a thread/callback, or mutates ambient state.

## Dependency Direction

The build system enforces the dependency direction declared in
[System Design](../foundation/system-design.md):

```text
foundation
    |
platform, assets, scene-model, render-api, audio-api, network-api, plugin-api
    |
physics, audio-runtime, network-runtime, scene-runtime, render-frontend, pipeline
    |
application, editor-model, editor-services
    |
editor-ui, mcp, plugin-host
    |
apps
```

Rules:

- A target may only depend on targets at its own level or below.
- `PUBLIC` dependencies must be reflected in the target's public headers.
- `PRIVATE` dependencies must not appear in public headers.
- ImGui is private to `HoroEngine::Gui`.
- OpenGL, Vulkan, Metal, DirectX/D3D12, and native window-system headers are
  private to their renderer backends and platform adapter targets.
- Native audio, socket, TLS, and dynamic-library headers remain private to
  concrete backends and plugin host targets.
- Third-party dependencies are private unless present in a public contract.

### Header Visibility

The source layout and the compiler-visible layout are intentionally different.
Public headers keep their stable `Horo/...` include spelling in the source tree,
while CMake creates a separate build-tree include view for each owning target.
Linking one target therefore does not make unrelated Horo headers discoverable.

`cmake/HoroPublicHeaderOwnership.cmake` is the authoritative ownership registry.
Every `include/Horo/*.h` file is listed exactly once and configure rejects missing
or duplicate ownership. `horo_configure_target_header_boundary` removes broad
repository include roots from usage requirements and publishes only the owning
target's staged view when the target owns public headers. Publicly linked
dependencies contribute their own views in the normal CMake dependency chain.

Headers under `src/` are target-private by default and must never be exposed by a
production target's `PUBLIC` or `INTERFACE` include directories. A source header
needed by another target is an architecture decision: move the stable contract
to its owning public surface or introduce a narrowly scoped, non-installed
internal interface target. Adding `${PROJECT_SOURCE_DIR}/src` back as a public
include root is not an allowed migration shortcut.

See [Header Visibility And Ownership](../foundation/header-visibility-and-ownership.md)
for the classification and migration contract.

The architecture dependency check runs in CI and rejects forbidden include or
link directions.

## Dependency Management

Third-party dependencies are fetched at configure time using CMake
`FetchContent`. Dependency versions and options are declared in a central
`cmake/Dependencies.cmake` file.

### Dependency Pinning

Every dependency must be pinned to an immutable Git commit SHA. Tags are not
allowed because a tag can be force-moved. This guarantees reproducible builds
across developer machines and CI.

```cmake
# Wrong — mutable tag
FetchContent_Declare(
    SDL3
    GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
    GIT_TAG release-3.4.12
)

# Correct — immutable SHA
FetchContent_Declare(
    SDL3
    GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
    GIT_TAG f87239e71e42da91ca317a12eefb82cfbf3393eb
)
```

`GIT_SHALLOW TRUE` must not be combined with a commit SHA. CMake only supports
shallow Git clones when `GIT_TAG` names a branch or tag, which are not accepted
as immutable CI pins. Git dependencies pinned by SHA therefore use a full
clone. For large repositories where history size is material, prefer a release
archive with `URL` and `URL_HASH SHA256` instead of weakening the pin:

```cmake
FetchContent_Declare(
    SDL3
    URL https://github.com/libsdl-org/SDL/archive/f87239e71e42da91ca317a12eefb82cfbf3393eb.tar.gz
    URL_HASH SHA256=<reviewed-archive-sha256>
)
```

When updating a dependency, the SHA change is reviewed like a source code
change. The old SHA and the new SHA must both be visible in the diff.

[ADR-104](../../adr/104-default-navigation-provider-and-recast-detour-adoption.md)
selects Recast Navigation commit
`9f4ce64458dfae86e1239c525ddc219c4e9e06f1` for the first grounded NavMesh
provider. Its implementation change must declare that exact revision here,
register it in the dependency fingerprint/manifest and lock the reviewed native
options. Runtime-only products link Detour plus only requested optional modules;
bake/cook compositions add Recast privately. Tags, system packages and a floating
`main` checkout are not compatible substitutions.

### Configure Performance

By default `FetchContent` checks the remote on every configure call. This is
disabled in Horo so that configure stays fast:

```cmake
set(FETCHCONTENT_UPDATES_DISCONNECTED ON CACHE BOOL "" FORCE)
```

With this flag, an absent dependency is still downloaded. For an existing Git
checkout, however, the update step cannot contact the remote. Changing to a SHA
that is not already present locally fails instead of silently using the old
revision. The dependency update procedure below removes the old checkout before
reconfiguring so the new immutable revision is downloaded cleanly.

### Dependency Declaration

`cmake/Dependencies.cmake` declares every third-party dependency and makes it
available:

```cmake
include(FetchContent)

set(HORO_SDL3_REVISION
    "f87239e71e42da91ca317a12eefb82cfbf3393eb"
)
set(HORO_NLOHMANN_JSON_REVISION
    "a123b456c789d012e345f678a901b234c567d890"
)

FetchContent_Declare(
    SDL3
    GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
    GIT_TAG "${HORO_SDL3_REVISION}"
)

FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG "${HORO_NLOHMANN_JSON_REVISION}"
)

FetchContent_MakeAvailable(SDL3)
horo_register_resolved_dependency(
    NAME SDL3
    KIND GIT
    EXPECTED_IDENTITY "${HORO_SDL3_REVISION}"
    SOURCE_DIR "${sdl3_SOURCE_DIR}"
)

FetchContent_MakeAvailable(nlohmann_json)
horo_register_resolved_dependency(
    NAME nlohmann_json
    KIND GIT
    EXPECTED_IDENTITY "${HORO_NLOHMANN_JSON_REVISION}"
    SOURCE_DIR "${nlohmann_json_SOURCE_DIR}"
)

if(BUILD_TESTING)
    set(HORO_CATCH2_REVISION
        "6ee0826dcae55ed1e06b2c5701981221e979e1e6"
    )
    FetchContent_Declare(
        Catch2
        GIT_REPOSITORY https://github.com/catchorg/Catch2.git
        GIT_TAG "${HORO_CATCH2_REVISION}"
    )
    FetchContent_MakeAvailable(Catch2)
    horo_register_resolved_dependency(
        NAME Catch2
        KIND GIT
        EXPECTED_IDENTITY "${HORO_CATCH2_REVISION}"
        SOURCE_DIR "${catch2_SOURCE_DIR}"
    )
endif()

horo_write_resolved_dependency_manifest()
```

Production dependencies are made available independently so configure errors
identify the failing declaration clearly. Test-only dependencies are declared
and populated only when the canonical test option is enabled. The same
`BUILD_TESTING` guard controls `add_subdirectory(tests)`, so CLI,
runtime-only, and production release configurations do not download or
configure Catch2.

The desktop and Android renderer configurations reuse `Vulkan::Headers`.
Horo disables the upstream Vulkan C++ module in that dependency's
configuration so a default Ninja build does not compile an unused module.

Every selected FetchContent dependency is registered manually immediately
after its successful `FetchContent_MakeAvailable()` call and inside the same
selection guard. The revision variable is shared by the declaration and
registration so the expected identity cannot drift through duplicated
literals. `horo_write_resolved_dependency_manifest()` is called once after all
dependency-selection branches. The architecture check fails with the dependency
name and required helper call when a selected dependency is not registered. See
[Build Cache](./build-cache.md#layer-2-fetchcontent-cache) for the manifest
schema and CI verification command.

Targets link against the imported target directly:

```cmake
target_link_libraries(HoroEngine::Gui
    PRIVATE
        SDL3::SDL3
        nlohmann_json::nlohmann_json
)

target_link_libraries(test_scene_project_model
    PRIVATE
        HoroEngine::SceneModel
        Catch2::Catch2WithMain
)
```

### Caching Dependencies

`FETCHCONTENT_BASE_DIR` points to the dependency cache location. Locally it
defaults to `build/debug/_deps`. CI caches the fetched sources separately. See
[Build Cache](./build-cache.md).

### Updating A Dependency

For a Git dependency:

1. Change the immutable `GIT_TAG` commit in `cmake/Dependencies.cmake`.
2. Delete the local fetched copy: `rm -rf build/debug/_deps/<name>-src`.
3. Reconfigure: `cmake --preset debug`.
4. Verify the populated checkout resolves to the reviewed commit.
5. Run affected tests and CI jobs.
6. Update lock metadata if the project maintains a dependency lock file.

For an archive dependency, update the archive URL and content hash together:

```bash
curl --fail --location \
  --output dependency.tar.gz \
  "https://github.com/<owner>/<repo>/archive/<commit>.tar.gz"
cmake -E sha256sum dependency.tar.gz
```

Record the printed digest as `URL_HASH SHA256=<digest>`, review both changed
values in the same diff, and delete the local populated source before
reconfiguring. CI repeats archive hash verification during download; a mismatch
is a configure failure.

Changes to `cmake/Dependencies.cmake` and dependency-selection inputs change the
shared dependency fingerprint described in
[Build Cache](./build-cache.md#layer-2-fetchcontent-cache). All workflows
therefore receive a new FetchContent cache namespace automatically. Dependency
updates do not require a manual CI cache purge. Comments and formatting in this
file also change the fingerprint intentionally, so documentation-only edits to
dependency declarations can produce a conservative CI FetchContent cache miss.

### Vendoring Exception

A dependency may be vendored into `third_party/` only if:

- it requires local patches
- it is not available through a reliable Git remote
- its size or configure time makes FetchContent impractical

Vendored dependencies must include a `README.horo.md` describing the version,
purpose, and any local modifications.

A CI check enforces the vendoring rules:

```bash
# ci/vendor-check.sh
errors=0
for dir in third_party/*/; do
    if [ ! -f "${dir}README.horo.md" ]; then
        echo "Missing README.horo.md in ${dir}"
        errors=1
    fi
done
exit $errors
```

The check runs as part of `scripts/dev.py check` and in CI.

## Adding A New Module

For Editor features, put document operations and their typed contracts in
the feature's owning target. The GUI, native CLI and MCP adapters consume
that target where they expose the operation. Keep presentation and host
registration in their respective composition targets. Give the feature a
focused test target that can execute against its production library.

1. Create a directory under `src/<module>/` with `include/` and `src/`
   subdirectories.
2. Add `src/<module>/CMakeLists.txt` declaring the real target and its
   `HoroEngine::<Module>` alias.
3. Link the real target privately to `HoroEngine::CompileOptions`. Add
   `HoroEngine::SanitizerOptions` or `HoroEngine::CoverageOptions` only through
   the established preset-controlled pattern.
4. Declare dependencies as `PUBLIC`, `PRIVATE`, or `INTERFACE`; do not publish a
   repository-wide include root.
5. Add public headers under `include/Horo/<Module>/`, assign every new header to
   the real target in `cmake/HoroPublicHeaderOwnership.cmake`, and verify the
   generated per-target consumer target.
6. Decide whether the target uses no PCH, defines a module-specific PCH, or can
   safely `REUSE_FROM Foundation` under the compatibility rules below.
7. Add the module to the root `src/CMakeLists.txt` and verify its dependency
   direction.
8. If the module is part of the installable SDK surface, add an
   `install(TARGETS <real-target> EXPORT HoroEngineTargets ...)` rule and its
   public headers. Never pass the namespaced alias to `install()` or `export()`.
9. Add unit tests under `tests/test_<module>/` and register the appropriate test
   lane.
10. Update [System Design](../foundation/system-design.md) and this document.

## Adding A New Test Target

Test targets are separate executables linked against production libraries.
They must not compile production source files directly.

```cmake
add_executable(test_scene_project_model
    test_scene_project_model.cpp
)

target_link_libraries(test_scene_project_model
    PRIVATE
        HoroEngine::SceneModel
        Catch2::Catch2WithMain
)

catch_discover_tests(test_scene_project_model)
```

Add the test to the fast lane in `tests/CMakeLists.txt` unless it is explicitly
slow, GUI-only, or platform-specific.

## Adding A New App

Application executables live in `apps/<name>/`. Installed product hosts depend on
higher-level libraries plus the renderer component/module host; they do not link
every concrete renderer. The component service resolves one exact verified
module and the module host adapts it into the host-owned
`RenderBackendRegistry`. `RenderFrontend` does not discover modules or select
concrete graphics APIs.

```cmake
add_executable(HoroEditor
    src/main.cpp
    src/HoroEditorApp.cpp
)

target_link_libraries(HoroEditor
    PRIVATE
        HoroEngine::Gui
        HoroEngine::Mcp
        HoroEngine::Application
        HoroEngine::RenderFrontend
        HoroEngine::RenderBackendRegistry
        HoroEngine::RenderModuleHost
        HoroEngine::Platform
)
```

Development, unit-test, and dedicated-server profiles may explicitly link a
concrete backend and call its registration function to avoid product packaging
overhead. Linking still does not activate a backend through static
initialization. Product editor profiles exercise component manifest, signature,
ABI, probe, and controlled-load behavior before registry registration. CLI and
dedicated-server profiles can retain direct `RenderNull` registration without
fetching or linking desktop GPU dependencies.

## Build Outputs

Build artifacts are placed under `build/<preset>/`:

```text
build/debug/
    bin/                     executables and test binaries
    lib/                     static and shared libraries
    tests/                   per-test CMake artifacts
    sdk/                     staged runtime data (shaders, templates)
    _deps/                   FetchContent sources
```

Executables run from `build/debug/bin/` with working directory set to the repo
root. Test fixtures load data from `tests/fixtures/` using paths relative to the
repo root.

## scripts/dev.py

`scripts/dev.py` is the canonical developer interface. It wraps CMake, test
runners, and static checks.

| Command | Purpose |
|---|---|
| `setup` | Install toolchain, configure debug preset, smoke test |
| `build` | Build the default profile (`editor`) for local development |
| `build --profile cli` | Build CLI targets only; default for headless CI jobs |
| `build --profile runtime-only` | Build runtime libraries without editor or GUI |
| `build --profile tests` | Configure with tests enabled and build test targets |
| `build --preset release` | Build a specific preset |
| `build --unity` | Build with unity build enabled |
| `test` | Configure tests if needed, then run the fast test lane |
| `test -- test_a test_b` | Configure tests if needed, then run specific test binaries |
| `test --all` | Configure tests if needed, then run the full test matrix |
| `test-game --project <path> --profile <name>` | Developer convenience wrapper around the public `horo-engine test --project <path> --profile <name>` game-project test command |
| `format` | Format changed or staged files |
| `format --check` | Verify formatting without changing files |
| `format --staged` | Format only staged files |
| `check` | Run format, architecture, header, vendor, and tests-profile fast tests |
| `configure --fresh` | Reconfigure the platform-default preset from scratch |
| `configure --fresh --preset <name>` | Reconfigure an explicit preset from scratch |
| `clean` | Remove build artifacts for the active preset |
| `clean --all` | Remove all build directories |

`scripts/dev.py` is the preferred way to invoke builds and tests. Direct `cmake`
and `ctest` commands are documented here for advanced use and CI.

`horo-engine test` is the public downstream game-test contract. `scripts/dev.py
test-game` exists for developers working inside this repository: it builds or
locates the local `horo-engine` executable and then delegates to the same public
command. Documentation for game projects should show `horo-engine test`; engine
developer workflow documentation may show the wrapper when local build selection
matters.

## Compiler And Linker Options

Common warning and standard settings are applied through interface libraries:

- `HoroEngine::CompileOptions` — warnings, C++20, debug flags
- `HoroEngine::SanitizerOptions` — ASan/UBSan (sanitizer preset only)
- `HoroEngine::CoverageOptions` — coverage instrumentation (coverage preset only)

Target `CMakeLists.txt` files link these interface libraries instead of
repeating compiler flags.

## Precompiled Headers

`HoroEngine::Foundation` provides a precompiled header (PCH) for commonly used
standard library headers. Targets can reuse it to reduce compile time:

```cmake
target_precompile_headers(MyTarget REUSE_FROM Foundation)
```

The Foundation PCH includes headers that appear in most translation units:

```cpp
// foundation/include/HoroEngine/Foundation/pch.h
#pragma once

#include <vector>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <map>
#include <set>
#include <functional>
#include <memory>
#include <optional>
#include <expected>
#include <filesystem>
#include <algorithm>
#include <ranges>
```

Rules:

- Only Foundation defines a project-wide PCH.
- Other targets may `REUSE_FROM Foundation` or define their own PCH for headers
  that dominate their module.
- `REUSE_FROM Foundation` is allowed only when the consuming target and
  Foundation use the same compiler options, flags, definitions, language
  standard, and relevant architecture settings. Otherwise the target defines
  its own PCH or disables PCH.
- PCH is controlled by `HORO_ENGINE_ENABLE_PCH` and is enabled by default for
  supported local `debug`, `release`, and profile builds.
- Compiler-cache CI jobs set `HORO_ENGINE_ENABLE_PCH=OFF`. The project does not
  enable ccache's relaxed PCH invalidation settings or claim sccache/MSVC PCH
  artifacts as part of the supported cache contract. See
  [Build Cache](./build-cache.md#what-ccachesccache-does-not-cache).
- PCH is disabled for `sanitizer` and `coverage` presets to avoid masking
  instrumentation issues.
- Cross-compilation uses a separate build tree and generates PCH artifacts with
  the target toolchain; host-built PCH artifacts are never shared with Android,
  iOS, or WebAssembly builds.
- Experimental cross-compilation presets keep PCH disabled until each
  toolchain has a CI job proving clean and incremental builds. Enabling PCH for
  a cross preset is an explicit, per-toolchain decision.

## Unity Build

Unity build (jumbo build) combines multiple translation units into a single
compile unit. It reduces header parse overhead and can significantly shorten
full rebuilds of large targets such as `HoroEditor`.

Unity build is **opt-in** because it can hide ODR issues and changes compile
error locations:

```bash
python3 scripts/dev.py build --unity
python3 scripts/dev.py build --unity --profile editor
```

CMake enables unity build per target through:

```cmake
set_target_properties(HoroEditor PROPERTIES UNITY_BUILD ON)
```

CI runs a normal build and a unity build in parallel to ensure both compile and
to catch ODR regressions early.

## Static Analysis

Sonar and Codacy provide the pull-request static-analysis gates. The repository
also keeps an optional `.clang-tidy` configuration for focused local analysis.
Its checks include:

- `cppcoreguidelines-*`
- `modernize-*`
- `performance-*`
- `readability-*`
- `bugprone-*`

Generate a compilation database and run clang-tidy directly when a focused
local investigation benefits from it:

```bash
cmake -S . -B build/tidy -G Ninja -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
clang-tidy -p build/tidy src/scene/model/Scene.cpp
```

## Architecture Dependency Check

CI validates that include and link dependencies follow the documented
hierarchy. The check uses the CMake generated graph and a forbidden-dependency
list in `ci/architecture-check.py`.

Run locally:

```bash
python3 scripts/dev.py architecture-check
```

## Public Header Check

Every public header must compile independently using only its owning target and
that target's declared public dependencies. `horo_add_public_header_consumer_targets`
generates one translation unit per registered header. The configure-time inventory
also rejects a new header until it has exactly one owner. This combination prevents
accidental reliance on the repository-wide source include tree.

## Install Targets

Horo Engine is primarily distributed as executables (`HoroEditor`,
`horo-engine`, `horopak`) and is not yet designed to be consumed as a library
through `find_package(HoroEngine)`. However, internal library targets can be
installed for advanced use cases such as CI artifact staging, packaging, and
future third-party integration.

Install rules are declared per target in the relevant `CMakeLists.txt`:

```cmake
include(GNUInstallDirs)

install(TARGETS Application
    EXPORT HoroEngineTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

install(DIRECTORY include/HoroEngine/Application
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/HoroEngine
)
```

`Application` is the real build target. `HoroEngine::Application` is an ALIAS
used by in-tree consumers and cannot be installed or exported directly. The
`NAMESPACE HoroEngine::` argument below gives the installed target its
namespaced downstream name.

The export set is collected in `cmake/HoroEngineTargets.cmake`:

```cmake
install(EXPORT HoroEngineTargets
    FILE HoroEngineTargets.cmake
    NAMESPACE HoroEngine::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/HoroEngine
)
```

A config file produced by `CMakePackageConfigHelpers` allows downstream projects
to consume installed targets:

```cmake
include(CMakePackageConfigHelpers)

configure_package_config_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/cmake/HoroEngineConfig.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/HoroEngineConfig.cmake
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/HoroEngine
)

install(FILES
    ${CMAKE_CURRENT_BINARY_DIR}/HoroEngineConfig.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/HoroEngine
)
```

This is considered advanced usage. The primary distribution path remains the
release executables and packaged assets.

### Public Game Test SDK Target

Downstream game tests link the public `HoroEngine::TestSdk` target. The target
contains the runtime-facing test driver contracts documented in
[Game Project Testing](./game-project-testing.md); it does not expose editor
internals, private ECS storage, renderer backend handles, or GUI types.

Generated game templates should wire test targets like this:

```cmake
add_executable(MyGameTests
    src/tests/test_player_controller.cpp
)

target_link_libraries(MyGameTests
    PRIVATE
        MyGame::Gameplay
        HoroEngine::TestSdk
)
```

`horo-engine test` discovers project test descriptors, builds or locates the
configured test harness when the selected profile requires it, executes the
tests, and writes the shared JSON/JUnit result schema. `scripts/dev.py test-game`
is only the in-repository wrapper around that public command.

### find_package Fallback

A future enhancement is to allow `FetchContent` declarations to fall back to
`find_package` when a system package is available. This is useful for Linux
distribution packagers but adds complexity and is not required for the engine's
primary development workflow.

When implemented, each dependency declaration will follow this pattern:

```cmake
find_package(SDL3 3.4 CONFIG QUIET)

if(SDL3_FOUND AND NOT TARGET SDL3::SDL3)
    message(FATAL_ERROR "SDL3 package was found but did not provide target 'SDL3::SDL3'")
endif()

if(DEFINED SDL3_VERSION AND NOT SDL3_VERSION VERSION_LESS 4.0)
    message(FATAL_ERROR "Unsupported SDL major version for SDL3 dependency: ${SDL3_VERSION}")
endif()

if(NOT TARGET SDL3::SDL3)
    message(STATUS
        "SDL3 config package not found or incompatible; using pinned FetchContent source"
    )
    FetchContent_Declare(
        SDL3
        GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
        GIT_TAG "${HORO_SDL3_REVISION}"
    )
    FetchContent_MakeAvailable(SDL3)
    horo_register_resolved_dependency(
        NAME SDL3
        KIND GIT
        EXPECTED_IDENTITY "${HORO_SDL3_REVISION}"
        SOURCE_DIR "${sdl3_SOURCE_DIR}"
    )
endif()
```

`QUIET` is intentional: an absent or incompatible system package must fall back
to the pinned source dependency. `REQUIRED` would terminate configuration
before that fallback can run. The explicit status message keeps the fallback
visible in configure logs. `CONFIG` is also intentional: module-only packages
are not consumed because project-owned or distribution-provided find modules
can expose inconsistent targets and incomplete version metadata. Config mode
performs the requested minimum version check when the package supplies version
metadata; project code also validates the expected imported target and any
stricter supported-version policy. Dependencies with inconsistent package
names, target names, or version variables are handled by a project-owned
wrapper rather than copying this block with ad hoc variations.

Until then, all dependencies are fetched through `FetchContent` with pinned
SHAs.

## Cross-Compilation

Cross-compilation is currently **experimental**. Android presets now implement
the bounded package qualification composition described below. Full engine
cross-compilation and the iOS/WebAssembly presets remain planned:

| Target | Toolchain | Preset |
|---|---|---|
| Android | Android NDK | `android-debug`, `android-release` |
| iOS | Xcode toolchain | `ios-debug`, `ios-release` |
| WebAssembly | Emscripten | `wasm-debug`, `wasm-release` |

The implemented Android toolchain lives in `cmake/toolchains/`; the remaining
files below describe the planned layout:

```text
cmake/toolchains/
    android-ndk.cmake
    ios-xcode.cmake
    wasm-emscripten.cmake
```

Direct qualification configure requires the pinned NDK, one declared ABI, and
the verified GameActivity extraction. The assembly script verifies these inputs
before invoking CMake:

```bash
export ANDROID_NDK_ROOT=/opt/android-ndk-28.2.13676358
export HORO_ANDROID_ABI=arm64-v8a
export HORO_GAME_ACTIVITY_ROOT=/opt/verified-game-activity
cmake --preset android-debug
```

Full engine cross-compilation will reuse the target hierarchy and build profiles
of host presets. The implemented packaging qualification instead selects a
private GameActivity composition and explicit runtime assets; it does not select
a CookTarget or silently instantiate engine backends.

### Cross-Platform Dependency Selection

For the planned full engine cross-compilation graph, each toolchain preset must
declare target capabilities as CMake cache variables.
Dependencies are selected from capabilities rather than scattered checks for
`ANDROID`, `EMSCRIPTEN`, or a preset name. The initial capability set includes:

- `HORO_TARGET_HAS_PLATFORM_MEDIA`
- `HORO_TARGET_HAS_NATIVE_AUDIO`
- `HORO_TARGET_HAS_DYNAMIC_LOADING`
- `HORO_TARGET_HAS_THREADS`
- `HORO_TARGET_BUILDS_HOST_TOOLS`

The planned `cmake/Dependencies.cmake` capability guards take this form:

```cmake
if(HORO_TARGET_HAS_PLATFORM_MEDIA)
    FetchContent_Declare(
        SDL3
        GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
        GIT_TAG "${HORO_SDL3_REVISION}"
    )
    FetchContent_MakeAvailable(SDL3)
    horo_register_resolved_dependency(
        NAME SDL3
        KIND GIT
        EXPECTED_IDENTITY "${HORO_SDL3_REVISION}"
        SOURCE_DIR "${sdl3_SOURCE_DIR}"
    )
endif()
```

The implemented Android qualification composition bypasses the desktop dependency
graph. Future full-engine Android and WebAssembly presets must not fetch desktop-only
dependencies merely because a host machine could build them. A target backend
must either select a dependency through a capability or provide its own
platform implementation. Unsupported capability combinations fail during
configure with a direct diagnostic.

Tools that execute during the build, such as code generators or asset
processors, are host tools. They are built in a separate native host-tools
build when cross-compiling and are imported into the target build by explicit
path. Target libraries fetched and compiled with the Android NDK, Emscripten, or
another cross toolchain are never executed on the host.

Capability values, build-profile inputs, and gated dependency declarations are
part of the shared dependency fingerprint. Two presets may share a FetchContent
cache only when they select the same dependency graph for the same target
platform.

Cross-compilation presets are not required for local development on the host
platform, but they keep the build system aligned with the multi-platform asset
pipeline documented in [Asset Pipeline](../runtime/asset-pipeline.md).

## Related Documents

- [Build Output UI Reference](../../../mock-studio/designs.md#architecture-runtime-build-output)

- [System Design](../foundation/system-design.md): module boundaries and ownership.
- [Gameplay Module](../extensions/gameplay-module.md): public game-module build and
  SDK dependency boundary.
- [Extension System](../extensions/plugin-system.md): external extension package and ABI build
  contract.
- [Build Cache](./build-cache.md): compiler and dependency caching.
- [Developer Environment](./developer-environment.md): local setup and IDE
  configuration.
- [Testing Architecture](./testing-architecture.md): how tests are organized.
- [Quality And CI](./quality-and-ci.md): CI gates and quality expectations.

### Implemented Android package qualification

The opt-in `android-debug` / `android-release` presets and
`HORO_ANDROID_PACKAGE_QUALIFICATION` provide the PLT-001.6 assembly qualification
composition. `android/toolchain-lock.json` owns the pinned API/tool tuple;
`android/package-profiles.json` owns admitted ABIs, native libraries, assets and
manifest capabilities. `scripts/project.py` performs preflight, explicit
composition, native closure validation, signing/alignment and portable package
inspection. This does not qualify an interactive runtime or renderer. See
[Android package qualification](../../guides/android-packages.md) for the actual
commands, migration boundary and hosted repeat-build evidence.
