# Gameplay Module Architecture

## Purpose

This document is the overview for project-owned gameplay module architecture. It defines the high-level boundaries and points to focused companion documents for module loading, behavior authoring, runtime integration, and verification.

Use **gameplay module** for project-owned code and descriptors built with a game
project. Use **extension package** for installable packages handled by the
[Extension System](./plugin-system.md). Gameplay modules may expose runtime
descriptors, but they are not marketplace extension packages and do not use the
long-term extension C ABI.

## Core Decisions

- Native C++ game code is a project-owned module built against the public Horo SDK targets.
- The editor experience supports object-attached behavior authoring: write behavior code, build or reload it, then attach it to a scene object through the editor without manual engine integration.
- Script-authored and visual-authored behaviors are first-class authoring goals and use the same behavior descriptor, lifecycle, capability, and scene mutation boundary as native C++ behaviors.
- Gameplay systems use scene/runtime APIs and cannot depend on editor, GUI, MCP, or concrete renderer backends.
- Registration is declarative and complete before a runtime scene becomes active.
- Gameplay state lives in runtime scenes or game-owned services, not process globals.
- Native code hot reload is optional development behavior and never a shipping requirement.
- Authored behavior values, component schemas, and game asset types are
  available through `HoroEngine::GameplayAuthoringModel`. Scene and prefab
  tools can use their validators independently of gameplay module registration,
  replication, and runtime services. `HoroEngine::GameplayApi` also exposes the
  same headers and symbols to existing SDK consumers.
- A project may publish one primary native gameplay module. The
  [Gameplay Module Composition Policy](./gameplay-module-composition-policy.md)
  defines how reusable libraries, packaged capabilities, and scripts fit around it.

Host-created native shadow copies retain at most 64 UTF-8 bytes of the source
stem without splitting a code point, replace prior `.horo_reload_` suffixes,
append a unique generation suffix, and keep the source library extension. Copying a prior shadow or rollback generation must
not accumulate its inherited filename suffixes. Logical artifact paths remain
the identity exposed to callers; native I/O spelling is prepared at the file and
loader boundaries, including owned cleanup before an image is opened.

Imported source libraries do not create another project module. The application
selects a `Packages::GameplaySourceLibrary` from a sealed installed graph after
explicit approval of that exact artifact for native compilation. It supplies the
selections in an immutable `GameplaySourceLibrarySet`, retained through
`GameplayBuildRequest::sourceLibraries`. The build checks the actual
portable request and canonical lock before child admission and again around
publication; retained bytes cannot substitute a different package/version or
dependency graph. Restore/install is availability evidence, never compilation
approval.

The SDK's primary `horo_add_gameplay_module` call consumes the application's data-only
library manifest, compiles the selected C++ sources into the primary module, and
includes their annotations in the same generated descriptor bundle. Source file
order and import fingerprints are canonical. The configured input manifest must
contain every imported source before the compiler may run. Each preparation has a
fresh receipt, so a stale configure/source list cannot certify a later build.
No package CMake,
configure hook or executable is run to import source libraries. `NO_MANIFEST`
auxiliary targets do not automatically consume project imports.

Source libraries use the current project's C++20 SDK/toolchain and ordinary C++
namespaces. Authors own globally unique behavior/component IDs and qualified
symbols; conflicting registrations or duplicate external definitions fail through
the existing generator, registries and linker. A contribution's root is its
private include root, so public includes should use a unique library prefix under
that root. Selected sources must be `.cpp`, `.cc` or `.cxx`; prebuilt binaries are
not accepted as sources or linked through this path. Native prebuilt gameplay
packages continue through explicit `PackageLifecycleService` selection and
`GameplayPackageModuleHost`, with exact platform/SDK fingerprint, independent trust,
capability admission and retirement ownership.

Imported source bytes live under the project's private build cache, keyed by their
archive and source-selection fingerprint. Reuse checks the complete inventory and
all file hashes; unknown, redirected, missing or changed files fail before configure.
The original project sources and authored scene data are never overwritten.
Selection retains immutable archives through builds and cache cleanup. Cancelling
preparation removes its unpublished candidate; existing cache entries and the last
successful module publication survive failure. Limits are 64 libraries, 4096 files
and 64 MiB per request, additionally 256 files/64 MiB per contribution.

This additive host API changes `GameplayBuildRequest`'s C++ layout. Host callers
must rebuild against the same headers and explicitly restore/install/select any
source libraries before building; callers without imports retain their existing
request behavior. Gameplay module ABI exports are unchanged. Header ownership is
`HoroPackageSecurity` for source selection and `HoroGameplayBuild` for application
orchestration. The request forward-declares its optional immutable owner, so hosts
without imports need no package headers. The build privately depends on
PackageSecurity and the non-installed package staging interface.

## Document Map

- [Current Gameplay Module Contract Audit](./gameplay-module-contract-audit.md):
  implementation snapshot covering the exact SDK ABI, generated bundle, build
  and publication artifacts, ownership, editor reload, persistence, platform
  behavior, evidence gaps, and focused follow-up ownership.
- [Gameplay Module Boundary](./gameplay-module-boundary.md): native module ABI, ownership, registration, capability context, services, hot reload, and diagnostics.
- [Gameplay Behavior Authoring](./gameplay-behavior-authoring.md): editor/IDE workflow, build integration, object-attached behaviors, scripted behaviors, visual scripting, and iteration-speed goals.
- [Gameplay Runtime Integration](./gameplay-runtime-integration.md): game-owned asset types, input actions, runtime systems, scene/play lifecycle, component persistence, and deferred runtime extension points.
- [Gameplay Module Verification](./gameplay-module-verification.md): required contract and regression coverage.
- [Game Project Testing](../delivery/game-project-testing.md): downstream game-owned unit, play-mode, content, visual, and packaged-player tests.

## Boundary Summary

Gameplay modules expose descriptors and runtime behavior through public SDK contracts. They do not get unrestricted access to application internals, editor state, renderer backend objects, global service lookup, or platform APIs. Editor tooling and build tooling may generate descriptors from project assets or annotated native code, but runtime activation consumes validated descriptors through the same registries.

Object-attached behaviors follow generated descriptor discovery rather than one
manual C++ registration entry per behavior:

```text
src/gameplay/DoorControllerBehavior.cpp
  -> NativeBehaviorScanner
  -> generated BehaviorDescriptor
  -> BehaviorRegistry

assets/scripts/DoorController.horo_script
assets/scripts/DoorController.horo_script.meta
  -> ScriptBehaviorScanner
  -> generated BehaviorDescriptor
  -> BehaviorRegistry
```

Native/static non-behavior descriptors that cannot be discovered from project
assets use the native module registration path described in
[Gameplay Module Boundary](./gameplay-module-boundary.md). Object-attached
behaviors do not use manual project registration.

## Related Documents

- [Gameplay Integration Config UI Reference](../../../mock-studio/designs.md#architecture-extensions-module-config): game libraries, package contributions, services, script runtime, and verification panel.

- [System Design](../foundation/system-design.md)
- [Scene Runtime](../runtime/scene-runtime.md)
- [Runtime Lifecycle](../runtime/runtime-lifecycle.md)
- [Asset Pipeline](../runtime/asset-pipeline.md)
- [Input Architecture](../runtime/input-architecture.md)
- [Runtime Debug Console And Development Overlays](../runtime/debug-console-and-overlays.md)
- [Build System](../delivery/build-system.md)
- [Developer Environment](../delivery/developer-environment.md)
- [Game Project Testing](../delivery/game-project-testing.md)
- [Platform Abstraction](../foundation/platform-abstraction.md)
- [Ownership And Resource Lifetime](../foundation/ownership-and-resource-lifetime.md)
- [Observability Performance](../observability/observability-performance.md)
- [Editor Document Model](../editor/editor-document-model.md)
- [Extension System](./plugin-system.md)
