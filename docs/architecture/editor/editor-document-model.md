# Editor Document Model Architecture

The implemented PCG source-session adapter, shared history/recovery owners and
public-header migration are documented in
[PCG graph document sessions](../../guides/pcg-document-session-migration.md).

## Purpose

This document defines editor document ownership, commands, history
transactions, dirty state, save, autosave, crash recovery, external file
changes, and conversion to runtime scenes.

## Core Decisions

- `SceneDocument` is the authoritative editable scene state.
- All undoable mutations execute through typed editor commands.
- History stores semantic transactions, not arbitrary memory snapshots.
- Document revision, saved revision, and runtime preview revision are distinct.
- Save is validated and atomic.
- Autosave writes recovery state; it does not redefine the user's saved file.
- Recovery is explicit and never silently overwrites the source document.
- GUI panels, tabs, modals, MCP handlers, and background workers do not mutate
  document storage directly.

## Ownership

Read-only source consumers can link `HoroEngine::EditorSourceSnapshots`
or the installed `HoroEditorCore::SourceSnapshots` target. Use
`SourceDocumentSnapshot.h` for immutable text and revision evidence,
`SourceEditingTypes.h` for positions, edit values and history state,
`SourceEditBatch.h` for atomic edit and review receipts,
`SourceSaveRequest.h` for exact revision and overwrite consent,
`SourceSaveResult.h` for durability and per-document outcomes, and
`SourceDocumentLimits.h` for the owner limits. `SourceDocumentErrors.h`
provides error descriptors. `SourceDocumentTypes.h` still exposes these
headers to existing callers. Use
`SourceFileOpenRequest.h` for open and close intents, and
`SourceLanguageRequest.h` for language correlation values. Sources that
construct a document service or file-open service include its owner header
directly. The existing `SourceDocuments` target exposes `SourceSnapshots`
to its consumers, including callers that read save receipts through the
existing `SourceDocumentService.h` include.

Lexical and language-result consumers link the owner-independent
`HoroEngine::EditorSourceInteraction` target and include `SourceEditingPlan.h`.
Command producers use `SourceEditingCommand.h` for the edit or replay value.
Projection consumers use `SourceEditingPublication.h` for the result.
The installed SDK exposes the same target as `HoroEditorCore::SourceInteraction`.
Callers that apply plans still use `SourceEditingCommands.h` with
`SourceDocuments`. Submission retains the document service as the sole
owner of editing and history publication.

`HoroEditorSourceWorkspaceProjectionInternal` maintains the source tab order,
snapshot leases and history values used by the Editor. Its focused tests build
with the `editor-source-interaction` profile. The workspace controller composes
the projection with the applied review and holds save results, review validation
and pending language requests in its private Source state.

The Source presentation has its own value inside the workspace model. A copied
model keeps its own tab order, history and language results and shares immutable
source leases. The focused presenter uses the current tab order, active identity
and Source value in the `editor-source-widget` profile.
Language actions carry a `SourceDocumentPublicationFence` for the exact
publication shown to the user. The controller resolves the current active source
and validates the fence before it updates the language results or submits work.
Only the admitted request retains a source lease for its reply.

`HoroEditorAnimationDocument` owns animation graph editing and its bounded
history. `HoroEditorBlackboardDocument` owns Blackboard schema editing and
source publication. They use the shared `HoroEditorSemanticHistory` header.
Existing Editor Services consumers receive these libraries through its public
link interface, and headless consumers can link the individual documents.
Consumers that carry only the Blackboard document fence or a validated reference
edit preview can include `BlackboardReferenceEdit.h` from the existing snapshot
types target. `BlackboardSchemaSnapshot.h` continues to provide both types.

`HoroEditorSceneDocument` owns authored scene edits, transactions, and undo
history. Its captured values travel through `SceneDocumentSnapshot.h`.
`HoroEditorSceneRuntimeConversion` consumes snapshots in the headless
`scene-source` build and derives the runtime definition revision from the
captured content state ID. World Streaming preview remains downstream of the
document. The document uses the procedural mesh validator directly for admission.

`HoroEditorRenderExtraction` reads detached snapshots and shares inherited
visibility rules with document edits through `HoroEditorSceneObjectEditorStateInternal`.
The live document borrow for XR geometry belongs to `HoroEditorXrSceneInternal`.
Play checks authored gameplay components through `HoroEditorSceneGameplayInspectionInternal`
using the frozen project registry and the captured object values.
The internal Play host header declares Scene service and definition borrows.
The host implementation owns Scene preparation and publication calls and
links the Scene service privately. EQS Navigation preview carries the supplied
definition and read view by reference and exposes the scored path results.
The host consumes Gameplay capability bindings, query tests and persistence
metadata through `HoroGameplaySceneContracts`. The Play session owns Behavior
execution and links `HoroGameplayRuntime`. The project gameplay registry owns
native module loading.

Hierarchy and prefab document intents carry stable placement identities from
`Horo/Prefab/PrefabObjectIdentity.h`. `HoroSceneAuthoring` stages the visibility
and lock values in `Horo/Scene/SceneObjectEditorState.h`. Existing
`HoroSceneSourceModel` consumers receive the header through SceneAuthoring.
`HoroEditorSceneObjectPresentationInternal` stages the detached workspace object
projection with the component values used by panels. For other authored
components, the projection captures only presence or counts at the same document
revision for inspection. Prefab row consumers borrow the pinned hierarchy
projection, and readers of the expanded placements include the complete prefab
source projection separately. `SceneSourceModel.h` remains the Scene authoring
contract for codecs, documents and runtime conversion.

The workspace command and view consume `PrefabDocumentCommands.h` for the
exact document fence and detached source edits. The document session publishes
`PrefabDocumentPresentation.h` for readers that need source or disk evidence.
The common model completes those snapshots in its implementation, keeping
its existing value-copy semantics and immutable source leases.
`PrefabApplyRecoveryState.h` supplies the recovery action and notice enums.
Only review and session code that reads comparison details includes
`PrefabReviewState.h`.

Behavior edit preparation takes detached authored values and produces detached
replacement candidates through `HoroEditorSceneEditPreparation`. The same
target owns transaction value types, typed rejection descriptors and canonical
content fingerprints. Only `SceneDocumentTransactions` admits and publishes
replacements into the active document and its history.

`HoroEditorPhysicsEditPreparation` prepares authored physics edits and projects
analytic colliders from detached scene values. It shares ancestor visibility
and lock resolution with the document through `HoroEditorSceneEditPreparation`.
The document transaction retains authority over publication and undo.

`HoroEditorNavigationEditPreparation` builds detached inspector replacements
and validates references across the authored navigation graph. Scene document
commands use the same validation when admitting a replacement or a new object.

```text
EditorWorkspaceController
  +-- Scene document state
  |     +-- SceneDocument
  |     +-- EditorHistory
  |     +-- Scene command executor and edit use cases
  +-- EditorSelectionModel
  +-- EditorViewportModel
  +-- EditorDataBus
  +-- DocumentSaveService
  +-- DocumentRecoveryService
```

The workspace controller owns the active document session. The Scene document
and its command collaborators share one private owner, keeping their addresses
stable for selection and XR borrowers. Tabs and panels receive command, query,
and subscription capabilities through their context.

One document session has a stable `DocumentSessionId`, a monotonic
`DocumentRevision`, and an immutable `DocumentStateId` for each committed
content state. Undo and redo create a new revision notification while restoring
the state ID of the semantic history entry they apply.

## Surface And Document Identity

Workspace routing uses separate identities for application surfaces and persistent
source documents. `SurfaceTypeId` names a registered surface type such as
`horo.viewport` or `horo.game`; it is not a document instance and must not be
used as a mutable tab handle. `DocumentKind` describes the document semantics,
while `SourceDocumentId` stores a validated project-relative path using `/`
separators. `DocumentOpenKey` combines those two persistent values.

Source identities use UTF-8. PCG open/save admission converts that spelling to a
native filesystem path explicitly; it does not use the Windows locale code page.
Asset source publication hashes the canonical relative UTF-8 spelling for its
writer lock, so Unicode source names retain the same identity on every host.

`DocumentInstanceId` is session-local and monotonic. `DocumentIdentity` combines
it with a `DocumentOpenKey` for the lifetime of one open instance. Opening an
existing key returns `FocusExisting` and the existing instance; it never creates
a second tab for the same source identity. Different source identities with the
same `DocumentKind` are independent and may be open concurrently. Workspace
serialization persists only `DocumentOpenKey`, never a session instance value;
restore allocates a fresh instance and therefore cannot resurrect a stale handle.

Surface lifecycle is explicit through `SurfaceCapability` flags. The built-in
Viewport surface is pinned and restorable but not closable. The Game surface is
conditional on the play-session state, closable, and restorable. These descriptors
capture existing behavior without making the identity layer own rendering,
play-session, or panel lifetime; those remain in the workspace/application host.

## Document Model

### Partitioned world metadata workspace (WST-009.2)

`PartitionedWorldWorkspace`, owned by `HoroEditorWorldWorkspace`, is the headless Editor
authority for a partitioned world's authored settings, stable layers, immutable
source-page/object metadata and separate transient open-page working set. It does
not replace `SceneDocument` or equate authoring pages with cooked cells. Typed
owner/generation/publication fences guard complete atomic metadata transactions;
changed pages additionally require their exact immutable revision successor.
Working-set changes never delete source metadata or mark it saved. Dirty-preserving
close/replacement/shutdown, cancellation and immutable reader lifetimes are explicit.
The workspace controller owns its partitioned world session behind a forward
declaration. Common screens use the fence and immutable lease from
`WorldDocumentTypes.h`. Metadata readers include `PartitionedWorldDocument.h`.
Readers that inspect a published working set add `PartitionedWorldSnapshot.h`.
Page readers include `SceneSourceModel.h` where they consume an object or prefab
span. World authoring, selection publication and persistence implementations
include `PartitionedWorldWorkspace.h` where they call the document owner.
World Bake borrows its optional host inputs during workspace construction.
Its private workspace state copies those inputs and owns the bake facade and
the current source reservation. The Prefab hierarchy likewise retains its
source captures and drop preview in private workspace state. Host composition
can include the capture callback contract separately from the captured payload.
Viewport projection and detached source geometry live in
`HoroEngine::EditorWorldSourceGeometry`. Geometry-only consumers include
`Horo/Editor/WorldSourceGeometry.h` and link that target. The workspace target
still exposes the existing geometry API to document consumers.
The viewport keeps drag previews in local tool state. Create and Edit
capture an immutable draft on submission. Remove, Undo and Redo carry the
document fence and source identity as needed. The world owner still applies
every authored edit and advances its history.
The `HoroEditorWorldSourceViewportInternal` target owns pointer gestures and
shape controls. The viewport panel passes the document fence, a source span
borrowed for the current draw, and the space reserved for the toolbar action.
The tool accepts these values and emits the same deferred command in the
product and in offscreen tests. The panel retains the world snapshot lease
for the duration of the draw.
The additive public contract, dependency direction, limits, integration obligations
and excluded UI/payload/persistence work are recorded in the
[partitioned-world document migration guide](../../guides/partitioned-world-document-migration.md).

### Editable Source Ownership (EDT-003.4)

Source document admission, editing, save and language session state build in
`HoroEngine::EditorSourceDocuments`. Proposal validation, review and application
planning build in `HoroEngine::EditorChangeProposals`, which consumes the source
document contract. The Editor host composes these capabilities through
`EditorServices`. Headless consumers can link them directly.

`SourceFileOpenService` owns `SourceDocumentService` in the workspace controller,
independently from the navigator, tab, or text widget. Embedded `DocumentKind::Source`
opens load validated text before returning an identity plus `SourceDocumentSnapshot`;
failed admission removes only a newly allocated routing identity. Equivalent paths
focus the existing edited session without rereading or replacing its local text.
UI Canvas and explicit external-editor routes remain separate and do not create text
sessions. A failed initial presentation closes its newly admitted clean source session;
failure to focus an existing session preserves it. Presentation detachment alone does
not close or discard authored state. An explicit source close joins document and routing
ownership and requires explicit permission to discard dirty text.

The workspace controller stores the opening service behind a forward declaration.
Its construction, destruction and source routes own the classifier and document
service headers. Other workspace features that share the document root read the
source owner's validated path. A rejected root retains the empty value from that owner.

The workspace controller keeps the active review transaction, audit history and
Build/Test validation together in its private Source Review session. The panel
reads typed status and submits an exact undo through the workspace command lane.

The owner exposes revision-fenced `SourceTextEdit` byte patches. It never lends mutable
buffers to widgets. Offsets cannot split a UTF-8 scalar or leading BOM; a complete
replacement is validated and reserved before publication. Current bytes and last
explicitly loaded disk-base bytes are immutable shared roots. Dirty compares their
exact bytes, so restoring the base clears dirty despite a newer notification revision.
Same-byte edits do not advance revision. Explicit reload establishes a new base revision;
save publication is owned by the revision-fenced EDT-003.5 service below. History,
recovery and widget-specific integration remain separate source-editor tickets; they
cannot mark an unpersisted buffer saved.

### Source presentation and keymaps

Pinned workspace surfaces (including Viewport) and source document tabs use the
same shared tab component, label font role, strip height, hover fill and active
underline. Viewport disables its close target; document tabs embed a padded
trailing close target and emit the existing typed
close request; dirty-close ownership is unchanged. Tab reordering remains a
workspace command, without per-tab move buttons. Source Save and the borderless
Undo/Redo/Find/Go-to-line icons share one toolbar row, using shared controls and
localized tooltips.

`BuildEditorInputActions` and `RegisteredEditorInputActions` define the inert
command registry. Runtime Input owns the binding representation, validation and
canonical physical keys (including Equal and Minus). Settings > Input projects
registered digital actions, records a complete chord, supports per-action reset,
and commits only a valid profile through Input's atomic profile persistence.
The editor-user authority is `.horo/input/editor.json` under the platform user
configuration home, following the Input architecture's project/global/project-user
topology. Settings retains a typed draft and committed global snapshot. The active
router supplies effective bindings to workspace and focused source interaction.
Input Mapping commits project-user overrides through `CommitBindingProfileChange`.
Settings changes reload the active project's layers before router activation.
Modals and unfocused source views cannot dispatch source shortcuts.

INP-001.6 migrates the former `input.bindingProfile` field in
`editor_settings.json`. When the canonical user file is absent, loading imports
that field. The next successful save establishes the prior valid profile in the
canonical file before retiring the embedded field, then atomically publishes the
candidate profile. Subsequent loads use the canonical file. Corruption there is
reported instead of reviving an older embedded value. New Settings writes omit
the embedded profile. Existing project files and action identities retain their
formats.

`EditorSettings` and its modal draft now carry the typed keymap value. Editor
Services, GUI, executable hosts and Settings consumers must be rebuilt together;
an already-running host cannot hot-reload this layout change. Equal and Minus
are appended physical-key identities, preserving earlier numeric IDs, while
Input snapshot consumers must rebuild for the larger key-state array. Existing
valid Settings JSON with or without the old embedded field remains readable.
The appended borrowed router in `EditorGuiContext` requires GUI/host/public-header
consumers to rebuild together. Aggregate initializers may omit it and retain the
Settings snapshot path used by isolated UI tests. Production composition supplies
the live host router. Extension shortcut caches observe that router's binding
revision, including project-user edits.

Cmd/Ctrl + Equal (with or without Shift), Minus and 0 adjust/reset view-local
font zoom. The persisted Settings code font size remains the base. Zoom and
selection do not change document bytes, revisions or dirty state. The private
Zep bridge forms half-open UTF-8 selections across complete captured pointer
gestures after current-frame glyph hit testing; it disables whitespace glyphs
by default. Newline plans consult the admitted lexical family for block
indentation, ignore string/comment delimiters, retain exact newline bytes and
publish through the canonical revision-fenced source planner. Lexical support
is not a language server or an alternate document/parser authority.

### Language Service Session (EDT-003.9)

The language session tracks the source owner’s immutable snapshots and the
requests sent for each revision. One ready connection serves several
documents. A new connection uses a fresh stamp and requires current
documents to be synchronized again. Closing a document or changing its
revision invalidates its requests, while responses for other documents
remain eligible. Source rekeys report the previous path for the adapter to
retire. Replies only carry read evidence and must be consumed once.

Editor Services owns this state. Transport adapters supply the process,
protocol, and request payloads. Workspace callers keep callback ownership
scoped to this session object and issue Stop when retiring a connection. A
failed or disconnected adapter has no authority over source editing.

The internal LSP adapter reads one bounded frame at a time from each transport
incarnation. Frame lengths count UTF-8 bytes. Missing or duplicate lengths,
oversized headers or bodies, and truncated streams fault the connection. JSON
envelope decoding independently rejects malformed, ambiguous, or deeply nested
messages before feature adapters inspect payloads.

Each connection owns its LSP handshake. Reserved wire IDs isolate initialization
and shutdown from document-request replies. The transport sends the initialized
notification before feature requests and sends exit after a successful shutdown
reply. A monotonic deadline bounds initialization, shutdown, and the final
process exit. The transport owner retires failed connections and gives a new
connection fresh handshake state.

The connection admits source work only after its initialized notification has
entered the transport queue. Malformed streams, transport refusal, expiry, and
shutdown retire the exact source session before further feature dispatch. The
transport only queues owned frames on the editor lane. Its process and callbacks
are owned by the host.

The connection queues document open, change, and close notifications using
the peer's negotiated synchronization mode. Incremental updates replace the
extent of the exact previously synchronized text using UTF-16 positions.
Rekeys close the previous URI before opening the new one. Frame preparation
validates the byte budget before changing the synchronized baseline.

Document requests are selected from the peer's declared capabilities and send
UTF-16 positions derived from the synchronized snapshot. The adapter retires
cancelled requests before queueing cancellation. A response is delivered once
with its original source lease and only while that exact revision is current.

The reply adapter translates protocol payloads into typed diagnostics, hover
text, completions, project navigation, symbols and inert source-edit
proposals. Position conversion uses the exact UTF-8 snapshot. Project-relative
navigation targets still pass through native source admission before opening.
Only current-document code-action edits with a matching version or a
request-bound unversioned change are offered as proposals; commands and file
operations carry no execution authority.

The connection advertises support for versioned diagnostic notifications.
Each accepted source update uses a connection-unique wire version, even when
the editor reopens a file at revision one. A publication must match the
project-relative URI, the wire version and the current snapshot. An empty
matching publication clears diagnostics. Publications without a usable
version do not replace current diagnostics.

The Platform runner exposes a worker-side raw stdin/stdout channel for
language processes. Protocol bytes and bounded stderr logs use separate paths.
Process-tree ownership stays with Platform, including when a queue refuses
additional output or a process stops reading its input.

The process adapter runs on an owned worker and moves bytes across bounded
queues. The editor polls a fixed amount of input without waiting for the process.
The worker posts termination only after its last output, allowing the owner to
consume a final message before retiring the session. Project switches cancel or
shut down the old connection and poll it to completion before releasing its
worker. Host teardown cancels and joins any remaining worker.

An explicit project language workspace selects providers from host-approved
descriptors. It admits one lazy worker per provider, shares it across matching
open sources, and retires closed documents before opening replacements.
Provider failure leaves other providers and source editing available. A restart
uses a new transport incarnation and an explicit host request. Executable paths
and arguments enter only through the host's configuration.

### C++ Language Adapter (EDT-003.10)

Clangd discovery and LSP sessions build in `HoroEditorLanguageToolsInternal`.
Their native process runner comes from `HoroEngine::PlatformProcess`.
The shared `HoroEngine::GameplayBuildRequest` target supplies the default
compilation database location used by Clangd and the gameplay build services.
Lua syntax and script API authoring build in `HoroEditorScriptAuthoringInternal`.
Its parser reads source bytes and immutable import schemas. The host obtains
admitted schemas from the live extension registry before submitting authoring work.
Lua and Clangd share result values and edit planning through
`HoroEditorLanguageResultInternal`. LSP projection owns the wire format and
adapts it to those values.

Clangd resolves an explicit host-installed executable or searches absolute
host-provided executable directories in order, excluding the project tree
from discovery. It consumes an explicitly selected compilation database,
the project's `compile_commands.json`, or the gameplay build database.
Gameplay CMake requests export compile commands on supporting generators.
The process receives the database directory as one argument. The adapter
keeps project-defined Clangd configuration disabled and does not enable
query-driver execution. Missing tools or metadata produce a typed availability
failure while the ordinary source editor remains usable.

The desktop host reads `HORO_CLANGD_EXECUTABLE` and
`HORO_CLANGD_COMPILE_COMMANDS` from its environment. Without an executable
override, it searches absolute entries in the inherited `PATH`. Each
project workspace owns its own provider. A successful gameplay build
retries initial admission if its compile database was missing. Diagnostics
are displayed only on the exact source publication that received them.
The C++ source toolbar requests symbol descriptions, definitions, references,
and completions for the active selection. Definitions and selected references
open embedded project sources and select the resolved UTF-16 range. Reference
results display project paths and positions for the requesting source selection.
The document symbol list jumps to a declaration in the current source revision.
Code actions use diagnostics from the selected range and the exact source
version. The editor previews current-document replacements and applies them
only after confirmation, as one undoable edit.
Completion acceptance applies the main and additional edits
as one revision-fenced undo step. Changes of source publication retire results.

### Horo Script Language Intelligence (EDT-003.11)

The active source is classified by the project source policy. The Lua 5.4
parser checks Horo Script text on a bounded background job. It opens no
libraries and returns only the exact source revision and typed diagnostics.
The workspace retires a pending check when its source or the host's API
revision changes. Diagnostic ranges use the original UTF-8 bytes, including
any BOM and newline spelling. The diagnostic picker selects that byte range.

Module API descriptions come from the current registered providers for an
authenticated importing module. A live project scope and the project and
context capability intersection bound the query. The host returns copied
declarations and an availability result for each declared alias. These
values carry no invocation authority. A fresh request after provider
replacement returns the current schema.
Direct `horo.import("alias").namespace.member` queries use that schema to
project typed source completion and hover. The quoted alias can be completed
without changing its quotes, and its hover identifies the registered namespace.
The engine-owned `horo` members use the same inert catalog as Lua runtime
registration and remain available to configured module sources when an import
is missing. Declared imports expose the availability flag and optional error
code even when their provider schema is absent. Completion uses an exact
replacement range. The lexer excludes comments and unrelated strings, and
the source lease fences later edits.
After a successful parse, the background check warns at the first unknown
namespace segment or member in each direct import with an available schema.
Unavailable schemas suppress those warnings. The check is lexical and does
not infer Lua-local values, aliases, dynamic indexing, or argument types.

At workspace open, the editor reads optional `.horo/script-language.json`.
Version 1 maps each project-relative Lua source to the package and module
that own its imports. For example:

```json
{
  "schemaVersion": 1,
  "bindings": [
    {"source": "scripts/demo.lua", "package": "example.pack", "module": "example.pack.runner"}
  ]
}
```

The source toolbar uses the current registered module to answer completion
and symbol information. Registry publication and withdrawal retire old
diagnostics, hover and completion during the next workspace update. Selection
rechecks the proposed edit against the current schema before applying it.
Reopen the workspace to read changes to
the binding file. The file selects metadata under the existing host
registration and grants no execution capabilities.

### Source Save Publication (EDT-003.5)

`SourceDocumentService::Save` captures one exact current revision on the owner thread.
It compares disk bytes with the immutable base; overwrite consent supplies the exact
external bytes the user approved and is rejected if those bytes change again. Save
is a bounded, explicit I/O operation outside draw/frame paths. A publication fence
rejects reentrant edit, reload, save, close and shutdown callbacks, so callbacks cannot
invalidate the captured record or clear a newer authored revision. Readers keep their
immutable leases throughout publication.

The host composes `DurableFileSystem`. Source saving exclusively creates the fixed
sibling `.horo-source.temporary` in an existing authorized parent, flushes contents
and captured destination mode before replacement, rechecks disk and cancellation,
then consumes `AtomicFileReplacementReceipt`. An uncommitted error preserves the
original destination, current revision and base. Only the temporary whose creation
receipt belongs to this operation is removed on rollback. A pre-existing temporary,
including an interruption artifact or symlink, is preserved and causes a closed
failure; recovery/removal is an explicit host/user operation after ownership inspection.
The sibling `.horo-source.lock` serializes cooperating writers. This protocol assumes
the authorized parent and registry are quiescent under host ownership; it does not
grant protection against arbitrary noncooperating processes replacing ancestors or
writing between the final comparison and native rename.

A native replacement followed by failed directory durability (or an exception after
the native receipt) returns `VisibleDurabilityUnconfirmed` with the filesystem cause
or a preallocated uncertainty diagnostic. The published snapshot keeps the previous
base and remains dirty even when bytes happen to match. It cannot be closed through
Save until the user explicitly reloads or saves with exact disk-byte consent. The
receipt never claims that the previous file survived a visible replacement. A durable
save advances the base/revision and clears dirty; BOM and newline bytes are unchanged.

`SourceFileOpenService::SaveAs` permits editable source classifications inside the
project. It stages registry retargeting before filesystem callbacks, rejects canonical
key collisions with another open instance, and publishes the new location only after
native visibility. Instance identity is preserved, including unconfirmed visible
outcomes; precommit failure preserves the old location and original file. The workspace
controller routes Save, Save As, Save All and explicit Save/Discard/Cancel close commands
to this owner and exposes typed outcomes to its presentation composition. Save All
captures dirty sessions in admission order, reserves every outcome before writing,
and returns every independently successful or failed item. Dirty-close Save requires
a durable receipt; Cancel retains ownership and Discard explicitly releases it.

Snapshots retain validated UTF-8 bytes without normalization, including UTF-8 BOM and
LF/CRLF/CR/mixed metadata. UTF-16/32, noncanonical UTF-8 and binary C0 controls other
than tab, newline, carriage return and form feed fail explicitly. Empty text is valid.
Limits default to 8 MiB per document, 64 owner sessions and 64 MiB of owner text/base
reservation including preparation overlap; requested limits cannot exceed those bounds.
Detached historical snapshots are charged and bounded by their consuming service, not
silently attributed to the source owner after release. Reader handoff is synchronized
by the host; readers touch only immutable roots and need no source-owner lock.

An explicit buffer batch accepts one patch per exact live document publication.
The owner stages every result and its history entry, then checks the current
disk bytes against the saved bases before publishing any new buffer. It returns
each document's outcome in request order. Group undo checks the receipt against
the same live publications and stages every reversal before publishing. Save,
external changes, and subsequent edits can retire that undo receipt. Batch edit
and undo leave disk files untouched.

Every service call and move stays on its creating thread. File loading/inspection/reload
are explicit bounded use cases, not draw-loop polling. Reads check cancellation every
4 KiB; text metadata inspection does likewise. Allocation, byte copying/comparison and
the existing Foundation UTF-8 scalar validator are bounded atomic steps over at most
8 MiB, fenced before publication. Failure, cancellation, close, owner destruction and
shutdown preserve already issued reader snapshots; moved-from owners/snapshots are inert.

`InspectDisk` never silently reloads local text or changes its disk base. Changed,
removed and unreadable observations are published once as revisioned metadata;
repeated identical dispositions do not advance revision. Removal returns typed
`SourceDocumentErrors::Removed` while the prior text remains queryable. `Reload` is
an explicit revision-fenced discard/reload decision. It rejects unreadable, cancelled,
stale or unsafe input without partial base/current replacement.

Disk access revalidates canonical project containment and exact source key, and bounded
reads compare byte count and modification time before/after loading. Retargeting the
stored path through an escaping symlink is rejected. These checks detect ordinary
external changes; they are **not** atomic native file-identity capabilities or a guarantee
against adversarial concurrent path substitution/same-metadata rewriting. No available
generic bounded native-identity read contract is introduced or implied by this ticket.

This is an in-memory C++ ownership/API addition, not a persistent project format.
Consumers rebuild against `HoroEditorServices`, use `SourceOpenResult::sourceSnapshot`
for read handoff and the workspace's typed source document capability for edits. Newly
opened navigation rollback uses `SourceFileOpenService::CloseDocument`, not registry-only
close. No frozen project-release contract or source-byte format is changed.

The document stores authoring state:

- stable scene object IDs and hierarchy
- typed component authoring values
- logical asset references
- primitive descriptors for built-in procedural meshes and shapes
- scene settings
- editor-authorable metadata

Primitive descriptors reference the `PrimitiveCatalog` and store parameters such
as radius, height, and tessellation rather than imported asset IDs. See
[Built-In Scene Primitives](../runtime/built-in-scene-primitives.md).

It does not store:

- ImGui widget state
- selected objects
- panel layout
- open modals
- runtime ECS handles
- physics body pointers
- renderer backend handles

Workspace presentation state belongs to [Project Model](./project-model.md).

After committed document changes that remove or invalidate selected objects,
the workspace controller reconciles `EditorSelectionModel` against the new
`SceneDocument` state and publishes a selection change if needed.

## Queries And Mutation

Read APIs expose immutable views or snapshots:

```cpp
class SceneDocumentQueries {
public:
    DocumentRevision Revision() const noexcept;
    SceneObjectView Find(SceneObjectId id) const;
    SceneDocumentSnapshot Snapshot() const;
};
```

Mutation is internal to the command executor and document services. Returning a
mutable object reference to arbitrary UI code is forbidden.

## Command Contract

```cpp
class EditorCommand {
public:
    virtual Result<void> Validate(const EditorCommandContext&) const = 0;
    virtual Result<CommandDelta> Apply(EditorCommandContext&) = 0;
    virtual Result<void> Revert(EditorCommandContext&, const CommandDelta&) = 0;
    virtual CommandMetadata Metadata() const = 0;
};
```

A command:

- validates before committing mutation
- owns enough typed data to undo its committed change
- has deterministic apply and revert behavior
- identifies affected objects and change category
- does not draw UI or publish success before commit
- does not launch untracked asynchronous work

Command application is all-or-nothing. If `Apply()` fails mid-execution, the executor restores the pre-command state through the command delta, transaction journal, or staged mutation mechanism; it must not rely on arbitrary whole-memory snapshots as the normal history representation. Failed commands do not increment document revision and do not publish document-change notifications.

Commands should prefer staged mutation or a transaction journal when failure
can occur before a complete undo delta is available.

Commands that require external engine operations coordinate through an
application use case and commit document changes only after the required result
is available.

## Transactions

History transactions group commands into one user-visible undo step:

```cpp
class EditorTransaction {
public:
    Result<void> Execute(std::unique_ptr<EditorCommand> command);
    Result<HistoryEntry> Commit();
    void Rollback();
};
```

Examples:

- one transform drag with many preview updates
- multi-object property edit
- asset drop that creates several scene objects
- hierarchy reparenting with transform preservation
- creating a prefab from the selected object and replacing it with a prefab instance reference

Only a committed transaction increments the authoritative document revision and
publishes one coherent change notification.

### Prefab Override Transactions

[ADR-093](../../adr/093-prefab-override-property-identity-and-delta-operations.md)
requires prefab override assign/add/remove/move, revert, source rebase, conflict/
orphan resolution and apply-to-prefab to enter through typed Editor commands or a
multi-document application use case. Inspector widgets, file watchers and
serializers never mutate override maps or `.prefab` files directly.

Commands pin the document session/revision, source prefab revision and component
schema registry revision, build a complete canonical override/rebase candidate and
then commit override records, conflicts/orphans, dirty state and one history entry
atomically. Failure/cancellation preserves the old set. Undo/redo owns exact semantic
deltas including losslessly preserved opaque records.

Apply-to-prefab prepares source edits, affected instance rebase candidates,
permissions/source-control and durable publication before removing instance records.
An external publication with uncertain/partial outcome receives an explicit
reconciliation record; the editor cannot claim in-memory rollback undid an already
published source file.

[ADR-094](../../adr/094-prefab-nested-composition-and-variant-inheritance.md)
extends the same transaction boundary to nested-placement and single-parent variant
resolution. The application pins one Asset Registry snapshot, validates the
combined `NestedPlacement`/`VariantParent` graph, resolves affected assets in
deterministic dependency order and prepares every ADR-093 rebase before commit.
The visible document and viewport receive one complete candidate; a cycle, missing
revision, conflict, cancellation or stale async completion leaves the prior graph,
projection, dirty state and history unchanged.

The editor exposes concrete, variant, nested-placement and scene-instance layers
separately through bounded provenance. A variant has exactly one immediate parent.
Inspector and graph controls cannot add a second parent, run construction scripts,
edit the flattened projection or mutate dependants from a file-watcher callback.
They submit typed commands against stable `AssetId`, source revision and persisted
placement `LocalObjectId` scope.

[ADR-096](../../adr/096-prefab-external-reference-and-binding-slot-contract.md)
makes create-from-selection a reference-boundary audit inside the same transaction.
Known internal references are remapped to new stable prefab-local IDs, assets retain
typed `AssetId` identity, and every target outside the selection is reported with
its owning object/component/property and target classification. The user explicitly
includes the target, exposes a required/optional typed slot, or cancels. Unknown
opaque reference semantics block publication.

The command prepares the prefab source, replacement instance, local-ID remap, slot
declarations, instance binding set, history and selection reconciliation together.
It never silently nulls, copies, reparents or captures an external scene object.
Failure, cancellation or stale document/source revision leaves every document,
file, dirty state, history and selection unchanged. External Bindings, Overrides
and Initialization remain separate Inspector models and command schemas.

Intermediate transaction state is not observable by tabs or panels until the
transaction commits, unless the transaction is explicitly marked as a preview
transaction.

Prefab creation reads behavior registrations through the metadata registry and
uses the built-in prefab component codec with the authored Scene transaction
port. Thumbnail generation uses the same component codec with the asset
preview contract and CPU primitive geometry. Neither feature requires a live
Scene, gameplay execution or a renderer backend.

## Prefab Document Sessions And Stages

`PrefabDocumentSession` owns the sole editable `PrefabDocument` for one shared
`DocumentIdentityRegistry` open key of kind `Prefab`. The persistent key is the
canonical project-relative source path; the sidecar/registry AssetId remains the
asset authority. Workspace incarnation plus instance and monotonic command
revision fence all edits. Canonical source digest, accepted on-disk byte identity,
saved-state digest, recovery capture revision and successful preview generation
are separate values. Undo/redo stores bounded semantic name/transform deltas,
never runtime entities or full-document history snapshots.

The workspace routes durable source edits and persistence through typed commands,
`ProjectMutationCoordinator`, `PublishAssetSource` and `DocumentRecoveryService`.
Host source capture and isolated-stage factories are grouped in the private
`EditorWorkspacePrefabServices` dependency value (`sources`, `stageFactory`); callers
migrate the former individual dependency fields together. Session factories retain
a private construction key, and command admission borrows immutable fences.
A native replacement whose directory durability cannot be confirmed keeps the
source dirty and requires reconciliation. External changes reject saves; malformed
reload and rejected dirty close retain the complete source/history/stage. Recovery
acceptance requires the exact inspected record and unchanged source base. An explicit
discard-candidate command can remove a foreign or obsolete record while preserving
current source edits and history; exact-record comparison prevents a stale UI command
from deleting a newer candidate. Autosave then publishes a new owned recovery record.

The authoring stage replaces the captured resolver root with the current immutable
in-memory source, then uses canonical resolution, identity remapping, built-in
component projection and prefab subtree expansion to construct an isolated runtime
scene. It never changes the Scene document or starts gameplay callbacks. The
reserved `0x4000000000000000` runtime identity namespace is separate from ordinary
scene previews and Play; a workspace advances identities for each attempt. Stage resources and
renderer extraction leases retire on edit, switch, reload, close and shutdown.
Retained immutable source snapshots remain readable. Source widgets retain bounded
transient name buffers per publication rather than copying/resizing strings on every
draw. Scene hierarchy/inspector controls are inactive while the isolated source stage
is focused; navigation, document switching and workspace layout remain available.
Failed required component or
asset preparation produces an explicit unavailable preview, preserving source and
recovery rather than publishing a partial hierarchy. The application explicitly
injects the same project/native/committed-asset composition used by Scene through
`EditorProjectPrefabStageFactory`. The workspace binds it to the authorized project
and supplies an `EditorPrefabStageFactory` to the document. The document owns only
the stage's preparation and read-only view contract. The product adapter owns
Scene startup, cancellation and shutdown. Bounded owner-lane ticks advance pending
asset preparation; preview revision advances only after complete
Scene activation. Cancellation and host shutdown retire prepared and resident
resources. No behavior runtime or fixed update is started. Unknown portable project
components remain typed opaque runtime payloads. An omitted factory admits only
assetless test compositions; it cannot invent asset leases or select a backend.

Migration: `.prefab` now routes through `SourceFileOpenService` as a typed authored
document rather than generic text/external fallback. Existing text source save-as
cannot target it. `DocumentKind::Prefab` appends the stable `prefab` wire spelling;
existing kind values and open keys retain their meanings. The shared source public
consumer and document-identity round-trip coverage protect this additive change.
The session header is a non-installed exact-header internal contract, staged by
`HoroPrefabDocumentSessionInternal`. Workspace presentation includes
`PrefabDocumentPresentation.h` for detached snapshots and edit intents.
The Prefab stage implementation owns the concrete Play scene host dependency.
Workspace controller code shares the detached `PrefabApplyRecovery.h` evidence.
Code that opens or edits a Prefab includes the session or transaction contract
at the point of use.
The pure hierarchy/model target stays independent of the stage host.
The workspace publishes one immutable Prefab schema snapshot for navigation,
content previews and paired source changes. Worker requests retain that
snapshot until they settle. The revision fence controls whether a completed
preview can publish after a schema refresh.


## UI Canvas Persistence

Canvas authoring targets are grouped under `src/editor/ui/`. The document
target owns commands and persistence, while inspector resources, drafts and
preview build independently. Canvas and PCG documents share
`HoroEditorDocumentRecovery` with scene documents.

The UI Canvas document owner keeps its typed Runtime UI snapshot and history.
Canonical save holds the project writer and source publication lease, uses the
accepted byte fingerprint, and marks the document saved only after a durable
replacement. The workspace shares Save All and the revision-fenced
Save/Discard/Cancel close modal with other source documents.

Canvas checkpoints use the shared recovery store and the same authored codec.
The editor submits one detached periodic checkpoint at a time to the shared I/O
lane and polls results without waiting. Explicit saving, close and workspace
shutdown settle accepted work before changing persistence authority.
Opening a document offers the cached candidate for explicit restoration or
discard. Restoration verifies both the accepted canonical bytes and the exact
recovery record and opens the result as a dirty edit. Graceful workspace
shutdown checkpoints dirty canvases before retiring their owners. Recovery
storage limits and source conflicts leave the canonical document untouched.

## Preview Edits

The build-only `HoroEditorViewportStateInternal` target owns live viewport
state and its event publication. It shares camera, transform preview and light
preview values with the document. The viewport and document apply the same
authored light validation.

Viewport navigation and picking surface inputs use the value headers staged by
`HoroEditorViewportCameraInternal`. The workspace command uses those inputs
directly. The owning draw snapshot carries only the light preview value, and
the extraction interface also consumes transform overrides.

The workspace binds its live Scene document and canonical mesh caches to
`HoroEditorWorkspaceViewportPublicationInternal` for the workspace lifetime.
That owner also retains the Scene and isolated Prefab draw snapshots. XR
composition borrows the weak `EditorXrSceneSourcePort`; the fence closes before
the underlying cache or document owners retire. The workspace controller still
selects the active draw publication and advances viewport interaction revisions.

Continuous tools may maintain preview state during an interaction. Preview state
is either:

- local presentation state rendered without document mutation
- a document transaction with reversible intermediate values and one final
  history entry

Preview mutations may update an `interaction_preview_revision`, but they do not update
the authoritative document revision or dirty state until the transaction commits.
Subscribers that need live preview updates observe preview notifications and
query the current preview overlay/state.

Cancelling the gesture restores the exact pre-transaction state and publishes
the appropriate final revision notification.

## History

```cpp
struct HistoryEntry {
    HistoryEntryId id;
    CommandLabel label;
    DocumentStateId beforeState;
    DocumentStateId afterState;
    std::vector<CommittedCommand> commands;
};
```

History has bounded item and memory budgets. Evicting old entries never changes
the current document.

Preparing a history candidate and its owned semantic deltas may allocate, and
allocation failure must unwind before publication. Checked Windows STL iterator
bookkeeping must be prepared through fallible construction rather than hidden
inside a `noexcept` container move or default constructor. Animation document
roots construct directly in shared storage and swap completed source text;
reserved delta storage is filled in place. These cold authoring operations keep
existing immutable captures, source bytes and history unchanged on failure.

Committed history entries own immutable command deltas required for undo/redo.
Command objects must not depend on external mutable UI state or live pointers after commit.

`Undo` and `Redo`:

- execute only on the editor owner thread
- use the same validation and notification path as normal commits
- fail safely if an external dependency required by the operation is no longer
  available
- clear redo history after a new committed edit

Save is not an undoable document command.

## Revision And Dirty State

The document tracks:

```text
current_revision             monotonic committed-state notification sequence
current_state_id             identity of the currently visible authored state
saved_revision               revision captured by the last successful save
saved_state_id               identity written by the last successful save
autosaved_revision
runtime_preview_revision
interaction_preview_revision
```

The document is dirty when `current_state_id != saved_state_id`.

Undoing back to the saved state restores its `DocumentStateId` and clears dirty
status even though the monotonic `DocumentRevision` advances and history still
contains entries. Saving updates `saved_revision` and `saved_state_id` only
after the atomic file replacement succeeds.

## Save

Save flow:

1. capture an immutable snapshot and target revision
2. validate the snapshot
3. serialize deterministically
4. write a sibling temporary file
5. flush according to durability policy
6. atomically replace the destination
7. verify required metadata
8. mark the target revision saved if it is still current

Atomic replacement uses the platform-appropriate primitive and durability policy.
On POSIX-like systems, the destination directory is flushed when required by the
selected durability policy. On Windows, replacement preserves expected file
metadata according to the document format policy.

If edits occur while serialization is prepared, the successful save applies to
its captured revision. The document remains dirty relative to newer edits.

Failed save preserves the original file and returns structured diagnostics.

## Save As

`Save As` validates project boundaries, extension, identity rules, reference
updates, and destination conflicts. It commits the document's new location only
after the destination is durable. Editable Source documents are the explicit exception:
if the tracked native replacement becomes visible but durability confirmation fails,
EDT-003.5 retargets the source instance to that visible destination and returns
`VisibleDurabilityUnconfirmed`; it retains the old base and dirty state. Keeping the
old location after native visibility would misrepresent the file this owner published.
Exact-byte overwrite consent or explicit reload is required before recovery clears
that state. Precommit failure never retargets the source instance.

Changing location is coordinated by the workspace controller and project model;
tabs do not update path state independently.

After successful `Save As`, the active document location and project `settings.defaultScene` are updated, and `saved_revision` is set to the saved target revision if that revision is still current. If a workspace scene has no active file path, `Save` opens the `Save As` flow to establish its first durable location. `Save Copy As` does not change the project default scene.
`Save Copy As` writes a separate copy without changing the active document
identity or saved revision.

## Autosave

Autosave is enabled by typed user/project policy and triggers from:

- elapsed dirty duration
- edit-count threshold
- focus or lifecycle checkpoints where safe

Autosave captures an immutable revision and writes a recovery document under the
user state or project recovery area. It does not overwrite the canonical scene
file and does not change `saved_revision`.

Autosave is coalesced, bounded, and does not run concurrently for the same
document. Repeated failures use backoff and surface one actionable status rather
than a notification flood.

Recovery storage has a retention policy bounded by document count, session
count, total storage, and record age. Clean shutdown removes obsolete recovery
records only after verifying that the canonical file contains the intended
document state or the user has explicitly discarded the recovered changes.

## Recovery

Scene saving, comparison, and recovery are compiled in
`HoroEngine::EditorScenePersistence`. Headless consumers can link this target
directly. `HoroEngine::EditorServices` exposes it to existing Editor consumers.

The private `HoroEditorSceneFileWatchInternal` target owns background file
inspection and exact-byte fingerprints. It uses the same bounded reads and path
checks as the Scene codec through `HoroSceneSourceFilesInternal`. The workspace
keeps the accepted fingerprint and approval receipt in the passive
`ScenePersistenceValues.h` contract. The files that coordinate saving, recovery,
or external changes include the respective service headers.

Recovery records contain:

- engine and document format version
- project, document, and session identity
- canonical document path
- saved revision and recovered revision
- timestamp and clean-shutdown marker relation
- checksum and safe recovery metadata

On startup after an unclean session, the editor compares recovery state with the
canonical file and offers:

- inspect recovered version
- restore into the active document
- save recovered content to a new file
- discard recovery state

Recovery loading treats recovered data as untrusted input and validates it using
the same document validation path as normal scene loading.

Restoration creates a new dirty editor session. It never silently overwrites the
canonical file.

## External File Changes

The document service tracks the file identity or content hash last read/written.
When the canonical file changes externally:

- clean document: offer or perform policy-approved reload
- dirty document: offer compare, keep local, reload external, or save local as
- active save: detect conflict before replacement

For a conflicted Decision graph, **Discard Draft and Reload from Disk** stages
the registered source and its layout before replacing the open document. A
failed read or decode leaves the draft and its history intact. An accepted
replacement starts a new revision with an empty undo and redo history.

**Merge Disk Changes into Draft** compares the accepted revision, the draft
and the current disk files. It combines independent graph and layout edits and
reconciles placements by node ID. Behavior Tree edits merge by stable node and
edge identity when the Tree and Decision metadata match and the combined
topology validates. Utility edits merge canonical options and score bindings
by their stable identities. Overlapping records, incompatible topology or
conflicting placements leave the draft and both disk files available. A
successful merge adopts the disk revision as the new save base and starts a
new undo history.

**Keep Local Draft for Next Save** accepts the current disk identities as the
save base and keeps the local graph and layout in memory. A later explicit save
still checks each file it replaces against that base.

Environment Query drafts use the same explicit reload action. The editor
keeps the draft and its history until the registered external query and its
metadata stage successfully as an editable replacement.
Query merge combines independent display, result-contract and stage changes.
The staged result must pass the Query descriptor registry and authoring
validation. Keeping the local draft accepts the current registered source and
metadata as the next save's base.
Moving adjacent point Query tests updates their authored execution order in
one history entry. Stage IDs and properties remain bound to the same tests.

Query autosave captures the authored Query into the shared AI document recovery
queue. Each checkpoint records the accepted source bytes and metadata digest.
Restoring requires both identities to match current disk state and starts a
dirty draft with an empty history. Explicit discard removes only the reviewed
checkpoint, and a durable save clears only the checkpoint owned by or accepted
by the draft.

Blackboard autosave uses the same queue. The checkpoint contains the authored
source and the highest issued key ID. Restore checks the accepted source bytes
and preserves every durable key descriptor and the key allocator boundary.
A restored draft establishes a new history boundary. An explicit reload can
discard the open draft after the registered external schema is validated.
Blackboard merge reconciles independent rows by stable key and resolves a
presentation-order change when it comes from one version. Merging or keeping
the draft preserves every durable key in the accepted disk schema. Both
actions advance the save base and clear the undo and redo history. They leave
source and identity metadata on disk until an explicit save.

Decision graph autosave sends immutable graph and layout snapshots to the
shared background recovery writer. The checkpoint records both accepted
disk identities and never writes the registered source or layout. A
successful save or an explicit discard removes only the workspace's own
matching checkpoint.

Decision canvas commands use the placement and revision types independently
of sidecar storage. `HoroEditorDecisionGraphModelInternal` projects the
canvas and validates in-memory placement changes. The separate
`HoroEditorDecisionLayoutStorageInternal` reads, encodes and merges sidecar
data for the Decision document and save journal.

The workspace command owns detached Blackboard, Decision and Environment Query
authoring requests through its AI field. The request owner allocates when a
producer emits an explicit authoring action and copies the request values when
the containing command is copied. Ordinary frames and preview or Play
navigation commands use the inline fields and leave the authoring owner empty.

Reopening a registered Decision graph offers to restore or discard its
checkpoint. Restore validates the current graph and layout identities and
loads a dirty draft only when they match the accepted base. A newer disk
revision leaves both the canonical files and the recovery copy available.

By default, external reload starts a new history branch, clears redo history, and prevents undo across the reload boundary. It is never injected as a hidden command. Rebase is allowed only through an explicit policy that rebuilds valid semantic history entries.

## Navigation Definition And Scene Intent

[ADR-110](../../adr/110-navigation-editor-surface-and-command-ownership.md)
applies this document contract to a persistent `NavigationDefinitionDocument`
rooted at the definition `AssetId`. It owns only profiles, areas, build/tile and
scope policy with its own session/revision/history/dirty/save/recovery state.
`SceneDocument` separately owns definition references, sources, modifiers, links
and dynamic-obstacle intent through typed Scene commands.

Starting a navigation bake is an application use case, not a document command.
ADR-106 publication neither advances history nor clears dirty state, and undo does
not delete cooked artifacts. A deliberate cross-document edit requires a staged
multi-document transaction; UI surfaces cannot write either document directly.

The Editor's native bake adapter lives in
`apps/HoroEditor/composition/navigation/`. The Editor and headless bake tests
link its shared target. The adapter composes the native bake service and
project I/O behind the workspace access contract.
The workspace and viewport targets live under `src/editor/navigation/`.
The viewport reads the authored Scene evidence in
`Horo/Application/NavigationSceneBakeSource.h` and neutral cooked tiles. It
builds independently of native bake composition and GUI rendering.

The project settings binding and staged catalog/reference implementation are
specified in [Navigation project settings](../../guides/navigation-project-settings.md).
Project policy never duplicates the definition catalog. Destructive review lists
unsupported prefab owners and disables confirmation rather than assuming an
empty reference set. Per-file durable saves and the in-memory multi-document
transaction have deliberately separate guarantees.

## Gameplay AI Asset Documents

[ADR-111](../../adr/111-gameplay-ai-document-panel-and-runtime-debug-ownership.md)
defines separate document routes for blackboard schemas, behavior-tree/state-
machine/utility graphs and EQS templates. Each keeps its own asset-rooted session,
revision, semantic history, dirty/save/recovery/conflict state and subsystem
validator. Shared graph widgets emit commands but own no semantic storage.

Cross-schema/reference edits use the staged multi-document transaction contract.
The task palette projects roles, capabilities and source origin from the
admitted provider catalog. Family-specific authoring restrictions disable the
affected rows with a reason. The catalog supplies inert data for the inspector,
while shared editor controls and validated document commands own any edit.
An open palette selection is scoped to the exact ordered visible provider rows.
Saved schema or filter changes that alter those rows require opening the picker
again before selecting a provider.
Compilation is revision-correlated derived work and does not clear dirty state.
Live PIE blackboards, nodes, tasks and query results never enter document history;
importing reviewed runtime data requires a separate typed editor command.

The Files creation dialog can start a Behavior Tree with a query Task. An
explicit review captures its saved query and Blackboard and lists the writable
keys compatible with the registered Task and query result. Creation rechecks
those sources and the selected Task generation through the shared authored
asset publisher. The dialog draws the detached review without reading project
files or running query providers.

The `BlackboardSchemaDocument` authoring model pairs ordered source rows with the
immutable schema validated by `BlackboardSchema::Capture`. Display edits retain
the same runtime projection and stable key IDs. A command creates an exact
semantic history entry only after the candidate validates. Changing or deleting
a key from the opened durable source requires a reference-resolution transaction.
Collection defaults retain their element type and order. The shared key form
can author an empty collection explicitly, including for a required key. It
can append, replace and remove Boolean, numeric and world-coordinate items
within the key's declared capacity. An edited item commits only after its full
typed input validates. Removing the last item leaves an explicit empty default.
The model opens the registered `core.blackboard_schema` source and encodes its
validated revision for the shared source writer. The authoring envelope retains
labels and row order. Legacy semantic-only assets open with unlabeled rows in
stable key order. Cooking publishes the same semantic schema bytes. Durable
source publication belongs to the application document host.

The intrinsic State Machine document route admits typed state and transition
edits against the unique compatible saved Blackboard schema. The canonical
Decision compiler runs before the workspace publishes an edit or history
replay. Adding a state from a running source commits the new state and its
incoming transition as one edit. Removing a non-initial leaf includes its
incident transitions and must leave the remaining graph reachable. The
workspace uses bounded history and compares canonical source
digests for dirtiness. Save rechecks the registered source and sidecar under the
owning Project and source leases before replacing the source. The shared close
modal fences Save and Discard to the presented document revision. Gameplay
provider actions and calls remain inspectable until their editing and
validation authority is available.

The Behavior Tree document route edits the supported Root, Sequence, Selector
and installed Task topology. Wrapping, unwrapping, attaching a Task, sibling
reordering and leaf removal publish a complete captured candidate. The same
history and source lifecycle revalidate each candidate against the current
project provider generation and saved Blackboard schema. Provider factories
remain inactive. Other Behavior Tree shapes keep their inspectable source
without entering this authoring path.

The Utility document route edits options, option policy, and ordered scalar
considerations. New options bind one exact installed Task. New and changed
scores use a typed key from the exact saved Blackboard displayed by the
editor. The workspace derives the root scoring bindings from those scores
without modifying option provider bindings or stronger authored root
contracts. Compiler admission validates the whole candidate before history or
publication. The source cannot lose its final option or its final score per
option through these commands.

Decision document tabs project canonical graph nodes, pins and edges into a
shared visual snapshot. The private imgui-node-editor adapter owns canvas
navigation and selection for each open revision. Selected authored nodes and
links drive their family controls. State Machine link gestures submit normal
revision-fenced document commands. Connecting an existing Behavior Tree branch
input to another supported composite output moves the branch through the same
history. The edit retains the branch and edge identities and keeps the relative
order of existing siblings. The controller checks both parents' child limits
and validates the complete tree before committing the new connection. A node
placement drag or explicitly accepted automatic layout records bounded logical
positions by stable node identity in the same document history. The canonical
.meta sidecar binds placement to both the Asset Registry and graph identities. It has its own accepted file
identity and publication receipt under the Project mutation lease. Saving
placement alone leaves runtime source bytes untouched. Each durable receipt
advances its own saved baseline, so a failed second write keeps its changes
pending. Canvas pan and zoom are session presentation state. Locate Selected
Node routes the current authored selection and document revision to the native
viewport, so operators can reach distant nodes at a usable zoom.

The canvas inherits the supported source ceilings of 1,024 Behavior Tree
nodes, 4,096 authored pins, 256 State Machine states, 512 transitions and 64
Utility options. Placement adds at most 1,024 finite logical coordinates. The
viewport regression uses a connected 1,024-node tree with 4,096 pins and
1,023 edges, and checks that selections can reach widely separated canvas
positions at narrow and wide sizes.

A supported Behavior Tree subtree is a typed call on an intrinsic Subplan
leaf. The selected composite can append that leaf, and the selected leaf can
replace its target. A separately reviewed saved tree binds the exact source,
document revision, registry publication and native provider catalog. The
workspace captures the registered reachable tree closure through the canonical
source decoder. The same Decision compiler checks cycles, dependency bounds,
Blackboard compatibility and providers before authoring, replay and save
publication. The source retains the reviewed graph identity and exact graph
schema version. Cross-family and legacy calls remain inspectable.
Problems can open a matching node in the registered saved subtree or a key in
the shared saved Blackboard. Each action stays bound to its exact report row
and document revision. A subtree document with an unsaved draft or a different
source revision keeps its current state and the caller remains focused.

The workspace usage review submits one bounded Project-owned read of the exact
durable schema bytes and registered Decision and Environment Query sources. The
application holds the project mutation lease through source verification, uses
the same typed source decode and lowering as cooking, and records registry,
canonical source and observed provider evidence. The owner thread detaches the
loaded native gameplay image's declared Decision requirements through its
existing metadata admission. The usage scan relies on copied declarations and
never starts a provider. A closed opening, newer document revision, replaced
registry or different native declaration owner cannot publish an older worker
result. Revalidating the captured bytes for publication requires a live mutation
lease for the exact canonical project root. The review also
reports direct saved Scene and concrete Prefab controller bindings through the
existing typed codecs and exact source registrations. These rows identify
schema associations. Decision requirements and authored query result bindings
identify individual keys. The review resolves each query result binding by its
query identity and result contract against the saved sources in the same
capture. Malformed sources and missing, ambiguous or incompatible bindings
leave explicit gaps. Unsupported component owners, unresolved placements,
variants and overrides also limit coverage. Workspace confirmation explicitly
covers the registered project sources. External SDK Perception bindings remain
outside that scope and require their owner's review. The workspace can validate
a proposed typed change or removal against the current schema and display its
candidate together with the reference review.
For a proposed key removal, the workspace lists compatible destinations from the
current schema. An explicit choice stages bounded Decision source candidates for
authored requirements, query outputs, state guards and Utility considerations.
Each candidate retains the original source and sidecar digests. Provider declarations
and opaque properties require their owning provider to resolve the reference.
The explicit replacement review also overlays the proposed schema and prepared
sources in memory, then runs the cooker checks for affected roots, callers and
their query targets. The review records successful admission and a weak provider
generation stamp, or a typed validation gap. The workspace owner retains the
revocable generation while the matching review or transaction is current.

Applying the reviewed change requires each affected Decision source to have a
clean, editable workspace opening. The controller rechecks the source witnesses
and project mutation lease, reserves every participant's typed root and history,
then publishes them together on the owner lane. Undo and redo coordinate the
exact group before durable saving begins. The schema tab's explicit **Save
reviewed changes** action writes Decision sources first. They already accept
the replacement under the old schema, so a write prefix leaves a valid project
and can be retried. The schema is published only after a fresh review proves that
the removed key is unused or a retained key remains compatible. It revalidates
that evidence with the save lease held.
Successful save retires the coordinated history boundary. Independent Save,
reload and close cannot split an applied group.

### Decision diagnostics during Play

The Editor admits cooked Decision execution for an explicitly selected project
Scene. Start the Editor with the committed cook target and the registered asset
identities for that Scene and its initial controllers:

```text
HoroEditor --project <root> --cooked-root <committed-target-root> --cook-target <target>
           --play-ai-scene <scene-asset-id> --play-ai-decision <controller-id> <decision-asset-id>
```

Repeat `--play-ai-decision` for each controller used by that Scene. Play verifies
the authored projection against the selected committed Scene and pins the current
project's Decision provider generation. This path supports flat Behavior Trees
in the initial Scene. Mounted Worlds, child Scenes, Prefab grants, and query tasks
require additional owners. Preview keeps its own Scene and does not execute the
selected Play plan.

Decision evaluation and intent dispatch precede Gameplay in each verified fixed
attempt. Paused frames do not advance the Play-local sequence. Stop retires the
Scene and its provider pins. An aborted attempt that already advanced Decision
execution also retires Play, since the provider callbacks cannot be replayed as
the same tick.

The Game panel shows the latest committed scheduler diagnostic for its current
Play Scene. It uses the typed error code, phase, and tick. Task provider errors
carry the cooked graph and node identities and preserve the tree's normal
failure and fallback behavior. Selecting the original
object requires the same Scene and entity generations and the unchanged authored
document. If any of those identities is stale or unavailable, the diagnostic
remains readable and explains why selection is unavailable.

## Cinematic Sequence Asset Documents

[ADR-121](../../adr/121-cinematic-editor-document-and-authoring-context.md)
defines each sequence asset as a first-class persistent `SequenceDocument` rooted at
its stable `AssetId`. `EditorWorkspaceController` and the document tab host own its
session, route, typed command/history, dirty, save/autosave/recovery/conflict and
derived compile/preview revisions through this document contract. The Create Sequence
modal is only a transient asset-creation workflow; it opens the persistent tab after
atomic publication and owns no hidden document or undo stack.

An optional generation-checked `SequenceAuthoringContext` attaches the sequence
session to an immutable SceneDocument binding-resolution snapshot. It enables scene
picking, property enumeration, recording and preview but owns no authored content.
The sequence remains editable without a scene. Rename/reorder preserve stable object
bindings; wrong scene, deletion, component/schema change, reload or scene replacement
publish derived typed stale states without clearing or name-retargeting the authored
identity. Repair is an explicit undoable Sequence command.

Sequence edits and scene edits remain in their owning documents. An intentional
two-document action uses the staged multi-document application transaction; UI cannot
run two direct mutations or maintain a third history. Scrub/play state, live handles,
authority leases and viewport state belong to a disposable preview/session projection
and never enter document storage. Save, autosave, recovery, external conflict, Save
As/Copy As, close guards and stale worker-result rejection use the shared policies
above unchanged.

## VFX Effect Asset Documents

[ADR-129](../../adr/129-vfx-editor-document-live-preview-and-module-authoring.md)
defines each effect asset as a persistent `VfxEffectDocument` rooted at stable asset
and source revision. Document services own session/revision, typed commands/history,
dirty/save/autosave/recovery/conflict and derived compile/preview state; the panel host
owns the tab route and presentation lifecycle. Existing particle-system assets migrate
through the effect source schema rather than remaining a second document class.

Stack and graph are independent source kinds with distinct command/layout models but
one catalog, semantic compiler and ADR-126 `CompiledVfxEffectDescriptor` target. A
deferred/unavailable graph UI preserves source or exposes read-only inspection; it
does not flatten or save the graph as a stack. Compiler and preview success never
advance saved revision or clear dirty state.

Effect-spawned/reusable decals are authored within the effect document. Scene-placed
decal components remain SceneDocument state. Projection manipulation uses transient
preview overlays and one typed command to the owning document; intentional cross-
document edits use the staged multi-document transaction and never a third history.

Live preview compiles one immutable document snapshot with the ordinary VFX cooker and
activates the resulting descriptor through normal `VfxWorld`, CPU/GPU/Null, extraction
and Renderer services in an isolated preview host. Preview controls, particles, leases,
diagnostics and fixture inputs are disposable generation-fenced state. They do not
mutate documents or publish into live gameplay/Audio/event authorities. Close/project
teardown cancels derived work and retires resources through normal runtime boundaries.

## Terrain And Foliage Authoring Documents

[ADR-142](../../adr/142-terrain-foliage-document-tool-undo-and-preview-ownership.md)
specializes this contract for asset-rooted terrain datasets. Their dataset-local
foliage placement source is part of the same document, while reusable foliage-type
definitions remain separate referenced asset documents. Document services own
canonical height/weight/hole/spline/placement state,
revision, typed commands, bounded history, dirty/save/recovery/conflict and derived
preview revisions. Toolbars, viewport tools, palettes and overlays own presentation and
input only; runtime and cooked tiles are never editable document storage.

Each `TerrainEditOperation` preflights an exact canonical closure of affected tile/patch
rectangles, including seams, aprons and placement dependencies. One atomic history
record stores lossless bounded `before` and `after` values. Whole-heightfield/dataset
copies per edit, partial tile commits and undo by rerunning a brush, noise or scatter
algorithm are prohibited. A continuous gesture may show a disposable revision-fenced
overlay but commits at most one history transaction.

Heavy work uses immutable snapshots and document-owned cancellable task groups; only
the document owner may revalidate and commit a matching completion. Source save, editor
autosave/recovery, transient preview cook, published Asset cook and Runtime Save/
Persistent World foliage deltas remain independent. High-fidelity preview activates
ordinary Terrain runtime contracts in an isolated generation-fenced session and never
mutates the document or a live gameplay world.

## Fracture Asset Documents

[ADR-148](../../adr/148-fracture-document-generator-undo-and-preview-ownership.md)
specializes this contract for fracture assets. One persistent `FractureAssetDocument`
owns the unsaved working recipe/source/graph intent, revision, typed operations, bounded
semantic history, dirty/saved identity, recovery/conflict and derived generator/cook/
preview status. Assets remains the durable source and cooked-generation publication
authority. Panels, tree/graph views, inspectors and viewport tools own no source or
history.

Import and procedural generation capture one immutable exact-revision input snapshot
and produce a reserved detached candidate in a document-owned task group. Completion
returns to the owner and changes no document state. An explicit accept operation applies
the candidate's authored semantic patch atomically and records exact before/after values
or immutable source-section checkpoints. Undo/redo never reruns a generator or retains
production cooked meshes, Physics shapes/bodies or GPU resources.

High-fidelity preview cooks a captured source/candidate in a transient non-published
namespace and activates normal DFR/RuntimeScene/Physics/Render contracts in an isolated
`FracturePreviewSession`. Its world, bodies, events and resources cannot enter production
PhysicsWorld, DestructionWorld, streaming, persistence, replication or Assets current-
generation state. Save, production cook and preview each advance only their own typed
revision/status.

## PCG Graph Documents

[ADR-155](../../adr/155-pcg-graph-document-preview-bake-and-undo-ownership.md)
specializes this contract for PCG graph assets. One persistent `PCGGraphDocument` owns
the unsaved working source, monotonic revision, typed commands, bounded semantic
history, dirty/saved identity, validation and save/recovery/conflict state. Workspace,
graph canvas, palette, inspector, diagnostics and preview panels own presentation state
only and cannot mutate graph or Scene storage.

Validation, cook, preview and bake capture exact immutable document/catalog/dependency
revisions and return detached candidates to the document/workflow owner. Stale
completions cannot update current diagnostics or output. Undo/redo applies exact source
or target semantic patches and never reruns the graph.

Preview uses the ordinary transient PCG cook and runtime evaluator inside an isolated
`PCGPreviewSession`; it cannot publish source, production Scene, streaming, save or
network state. Bake is a separate explicit aggregate target-owner transaction whose
receipt records the exact graph revision. Graph saved/dirty and bake current/stale are
independent state dimensions, and provenance-aware bake undo cannot remove hand-authored
or adopted content.

The preview session can retain one immutable transient compiled plan. Reuse
requires the same document session, asset, source object, semantic state digest,
graph generation, document catalog revision and executable catalog publication.
The worker checks the canonical plan digest before reuse. Spatial data, exposed
inputs, evaluation limits and provenance are evaluated afresh. A different plan
is charged alongside the prior plan during replacement. Only an accepted
overlay installs a new plan. Cancellation and failure cannot replace the last
accepted plan. Shutdown drops the session lease. No preview plan is written
to the project or the Assets cook cache.

`HoroEditorPCGWorkspaceModelInternal` builds canvas validation, edit
preparation and palette composition with the PCG source document target.
Shared command routing uses `PCGEditorRequest.h` for the canvas intent and its
document fence. An explicit property apply carries an immutable draft. The
workspace view retains detached graph projections and an immutable catalog
shared with the preview adapter. PCG presenters include `PCGWorkspaceTypes.h`
for the complete projections. Canvas edit and catalog call sites include
`PCGWorkspace.h`. Workspace leave consent captures each graph's session, source
revision and catalog revision.
Use `Horo/Editor/PCGDocumentTypes.h` for detached snapshots, drafts and
commands. Document owners include `Horo/Editor/PCGGraphDocument.h` for the
source lifecycle and durable save operations.
The session service and the scene bake contract can declare their API without
including the document owner. Callers that construct or access that owner
include `Horo/Editor/PCGGraphDocument.h` directly. Preview clients include
`Horo/Editor/PCGPreviewOverlay.h` to inspect results and
`Horo/Foundation/JobSystem.h` when composing a scheduler.
The model carries `PCGPreviewSnapshot` as presentation data. The workspace host
configures `PCGCpuEvaluationLimits` before starting a preview. PCG workspace
state holds the document service, recovery schedule, preview inputs and preview
sessions. The preview adapter owns session creation, cancellation and
retirement. Overlay rendering reads `PCGPreviewOverlay` and its source fence
through a separate header.
`HoroPCGWorkspaceModelTests` checks the model without the Editor GUI.

Views that display recovery candidates use `Horo/Editor/DocumentRecoveryRecord.h`.
`HoroEngine::EditorDocumentRecoveryRecord` provides the detached envelope
without the disk writer. Code that inspects or publishes recovery storage uses
`Horo/Editor/DocumentRecoveryService.h` and `HoroEngine::EditorDocumentRecovery`.

## Runtime Conversion

The document converts to `RuntimeSceneDefinition` through an editor service.
Conversion:

- reads a stable document snapshot
- validates runtime-required fields
- resolves logical asset references
- emits structured diagnostics
- never gives runtime systems mutable document access

[ADR-087](../../adr/087-scene-to-physics-ownership-and-conversion.md) limits this
editor service to mapping explicit authored rigid-body, collider, trigger and
constraint components into typed Horo payloads with stable object/component/slot
IDs and source evidence. It does not infer bodies from hierarchy/render meshes,
choose native shapes/filters or allocate Physics objects. The Physics-owned plan
builder performs semantic conversion for editor, packaged and headless paths, and
the aggregate scene candidate owns activation/rollback.

Play and preview sessions record the document revision from which they were
built.

Runtime preview validity is keyed by the document revision and the identities
and revisions of resolved asset dependencies used during conversion. Runtime
preview caches are invalidated when `current_revision` differs from
`runtime_preview_revision` or any recorded dependency identity or revision no
longer matches.

## Data Bus

After commit, the document publishes:

```cpp
struct SceneDocumentChangedEvent {
    DocumentRevision revision;
    DocumentChangeKind kind;
    bool dirty;
    AffectedObjectSummary affected;
};
```

The event is bounded. Subscribers query document authorities for full state.
Only the document/history owner publishes committed document-change events.

`AffectedObjectSummary` is advisory for efficient UI invalidation. Subscribers
must tolerate incomplete summaries and query `SceneDocument` for authoritative
state.

## Threading

Document mutation and history execute on the editor owner thread. Workers may
validate, serialize, diff, or convert immutable snapshots.

Worker completion verifies document session and revision before committing save,
autosave, recovery, or preview results.

## Testing

Required tests cover:

- command apply/revert symmetry
- transaction rollback and one-entry grouping
- dirty state across save, undo, and redo
- bounded history eviction
- save with concurrent later edits
- interrupted and failed atomic writes
- autosave coalescing and backoff
- recovery retention bounds and clean-shutdown cleanup
- recovery after unclean shutdown
- external file conflict behavior
- stale worker result rejection
- document-to-runtime conversion isolation
- command failure after partial apply restores pre-command state
- preview transaction cancel restores exact pre-interaction document state
- delete object reconciles invalid selection
- Save As updates active document location only after durable write
- Save Copy As does not update active document location
- external reload while autosave/save worker is pending
- runtime preview invalidation when dependent asset identities or revisions
  change
- recovery file with stale/unsupported document format version
- bounded AffectedObjectSummary does not break subscriber correctness
- prefab override apply/revert/rebase/conflict resolution has command symmetry,
  one-entry history and no direct Inspector/file-watcher mutation
- apply-to-prefab failure or uncertain external publication preserves instance
  intent and reports reconciliation state
- sequence asset create/open/close uses a persistent document tab and shared command,
  dirty, save, autosave, recovery and external-conflict ownership without a parallel
  sequencer stack or serializer state
- sequence authoring context covers no/wrong/replaced scene, stable rename/reorder,
  missing object/component, schema mismatch, explicit repair and stale preview/
  binding/compile results without mutating authored identity
- VFX effect create/open/close uses one persistent document tab and shared command,
  dirty, save, autosave, recovery and external-conflict ownership without a particle-
  or decal-specific undo/serializer path
- stack/graph source kinds preserve independent commands/layout while compiling through
  one semantic target; unavailable graph UI never converts or mutates its source
- VFX preview compiles an immutable document revision and executes normal runtime
  services; stale derived work, tab/project teardown and decal-gizmo cancel/commit
  cannot mutate either VfxEffectDocument or SceneDocument unexpectedly
- terrain/foliage tools produce canonical bounded affected tile/patch closures and one
  exact before/after history entry per gesture without whole-heightfield copies
- terrain/foliage apply, undo and redo are symmetric without reading current tool state
  or rerunning brush/noise/scatter algorithms
- stale/cancelled terrain edit and preview completions cannot mutate document, dirty,
  history, cook or live runtime state across edit, reload, close or project shutdown
- terrain source save, autosave/recovery, preview cook, published cook and Runtime Save
  foliage persistence advance independently
- fracture editor surfaces share one typed document operation path and cannot directly
  mutate source, dirty state, history or artifact publication
- fracture generation candidates are detached, bounded and revision-fenced; completion
  alone cannot commit, dirty, save or publish them
- fracture undo/redo restores exact authored patches/checkpoints without rerunning the
  generator or storing production derived/native products
- fracture preview uses an isolated normal runtime composition and cannot mutate
  production Physics, Destruction, streaming, persistence or replication state

## Related Documents

- [Editor Data Bus](./editor-data-bus.md)
- [Editor Panel Host](./editor-panel-host.md)
- [Editor Modal Host](./editor-modal-host.md)
- [Project Model](./project-model.md)
- [Built-In Scene Primitives](../runtime/built-in-scene-primitives.md)
- [Scene Runtime](../runtime/scene-runtime.md)
- [Asset Pipeline](../runtime/asset-pipeline.md)
- [Prefab Architecture](../runtime/prefab-architecture.md)
- [Save Game And Persistence](../runtime/save-game-and-persistence.md)
- [Cinematic Sequencer](../runtime/cinematic-sequencer-architecture.md)
- [VFX And Particles](../runtime/vfx-and-particles-architecture.md)
- [Terrain And Foliage](../runtime/terrain-and-foliage-architecture.md)

### Manual partitioned-page residency

`PartitionedWorldWorkspace` extends its metadata authority with actual immutable
SceneDocument payloads, explicit manual load/unload/pins, and page-scoped selection.
Load admits exact source revisions after Scene decoding and document validation;
loaded metadata/content successors commit atomically. Metadata-only edits cannot
invalidate loaded pages. Dirty, selected or pinned pages cannot be silently
unloaded, and runtime eviction has no access to this owner. The controller composes
the owner and its selection adapter; the ordinary leave guard includes its dirty
state and requires exact revision-fenced discard consent. Reader leases survive
owner teardown. See the [migration contract](../../guides/partitioned-world-document-migration.md#manual-page-residency-and-selection-horo-1635)
for capacity, lifecycle, consumer migration and validation requirements.

### Partitioned-world selected object inspection

`PartitionedWorldWorkspace` owns transient page-scoped object selection alongside
its immutable source root. Selection and source currentness use one exact
`WorldDocumentFence`; removal prunes selection atomically and replacement clears
it. `InspectSelectedObjects` returns a bounded immutable bounds/coverage/override
explanation using WorldStreaming's source assignment and spanning kernels. It
neither loads pages nor mutates runtime demand. Presentation retains the result
lease and queries only after an owner revision changes. See the
[world document migration guide](../../guides/partitioned-world-document-migration.md#object-assignment-and-bounds-inspection-wst-0095)
for diagnostics, budgets, lifecycle and consumer migration.

## World Composition projection

The registered persistent `WorldCompositionTab` is a presentation surface over the
controller's canonical `PartitionedWorldWorkspace`, never another source or
selection authority. Project-relative `.horoworld` source admission is an explicit
bounded command-phase operation through the Platform read capability and the
existing Open/Replace dirty/revision guards. `Browse` derives bounded cell coverage
through `HoroEditorWorldBrowserInternal` using the ordinary spatial-assignment
kernel in `HoroWorldPartitionModel`. The pure query returns complete cell and
layer rows from metadata and the working set. The workspace checks the requested
fence and attaches the exact retained source lease. Search/status/layer filters change
presentation only. Authoring working-set, loaded payload, cooked availability and
runtime residency remain independent. See the partitioned-world document migration
guide for schema, ownership, rejection and lifecycle details.

### World Composition offline bake

The persistent World Composition tab submits typed revision-fenced bake/validation
commands to the controller-owned `WorldBakeApplication`. Actual immutable page
content and root-bound source capture feed the canonical Scene conversion, cell
cooker, HOROCELL encoder and `ValidateWorldBuild` pipeline. Operations and Build
Output project their shared bounded stores; panel lifetime never owns the job.
Fresh successful bake output is retained independently from source dirty state,
runtime activation and Assets release publication. The complete source, identity,
cancellation, publication and migration contract is in the
[world bake workflow guide](../../guides/world-bake-workflow.md).

### Workspace source authority composition

Workspace source capture and the open-document code-query adapter have separate
targets under `src/editor/document/`. Capture uses the project read and registry
contracts. The code-query adapter layers open-document snapshots on the
application query contract.

The executable host supplies `WorkspaceReadSourceFactory` for project opening.
Its capture returns one fresh workspace identity and retained registry/world
read capabilities bound to that identity at generation one. The factory outlives
its screen-host registration; captured readers outlive any controller work that
uses them. `CaptureWorkspaceReadSources` rejects missing factories, relative
roots and incomplete pairs before a controller is published. Host capture errors
retain their typed identity. GUI code consumes these interfaces and never selects
a native reader as a fallback. Concrete native creation belongs in application
or test composition roots.

### Source idle autosave

The source document owner also owns opt-in idle-save timers. A new revision resets
its idle delay. A due update admits at most one save with the current exact
revision and no disk-overwrite approval. It uses the ordinary source Save contract,
including disk-base comparison, durable receipt and dirty/conflict retention.
Failed or uncertain writes back off for at least 30 seconds. Closing the document
removes its timer; disabling the preference resets pending work. Unchanged idle
updates perform no I/O or source-byte scans. The current save transition executes
synchronously on the owner lane, outside GUI drawing; future background saving
must retain the same revision and publication contract.
