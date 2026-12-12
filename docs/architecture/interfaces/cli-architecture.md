# CLI Architecture

## Purpose

This document defines command discovery, parsing, application use-case
integration, output, exit codes, progress, cancellation, configuration,
executable composition, adapter equivalence, and testing for the `horo-engine`
and `horopak` command-line hosts.

Normative decision: [ADR-019: CLI Host, Command Ownership, Adapter Equivalence and horopak Boundary Decision](../../adr/019-cli-host-command-ownership-adapter-equivalence-and-horopak-boundary.md).

## Core Decisions

- `HoroEngine::CliHost` owns option parsing, command registry, help formatting,
  execution dispatch, structured presentation, and exit-code mapping.
- CLI commands are host presentation adapters over shared application use cases
  via `ICliCommandAdapter`.
- Parsing, execution, and presentation are separate stages.
- Every command declares human and machine-readable output contracts.
- Machine-readable stdout never contains logs, progress decoration, or prompts.
- Exit codes represent stable categories.
- Long-running commands expose cancellation and progress without requiring GUI.
- Interactive prompting is explicit and disabled in non-interactive mode.
- Headless execution runs without window, ImGui, or GPU dependencies unless the
  command explicitly declares them.
- CLI registry, in-game Debug Console (`DBG-001`), and AI agent MCP tools (`MCP-001`)
  maintain distinct registries with explicit delegation seams (`console exec`, `mcp serve`).
- `horopak` is strictly limited to asset cooking, archive packing, verification, and
  extraction, and cannot instantiate the engine GUI or rendering pipeline.

## Executable Composition and Responsibilities

### Live Editor authoring

On Windows, the MCP Commands panel can enable a local terminal session
for the current project. Copy its session ID and pass it explicitly to
`horo-engine workspace scene --session <id> --output json`. The result contains
the current unsaved revision, dirty state and a bounded page of authored
transforms. Continue with the returned revision and `nextOffset` in
`--arguments`. A stale scene or a closed session fails without opening the
project on disk. Reads continue while the panel is hidden. Return to the panel
to view and decide a pending proposal.

`horo-engine workspace propose --session <id> --arguments <json>` accepts
the existing `scene.propose_edits` arguments, including the exact revision
returned by the read. The MCP Commands panel approves the request on
the Editor lane. The resulting viewport review still requires the operator's
Apply action and uses the normal Scene undo transaction. An operation result
is the staged review ID. The JSON CLI envelope carries the bounded Editor
response as a JSON string in `result.result`.

The transport is a local message pipe restricted to the Editor's Windows user.
It is published only while the operator-enabled MCP Commands session is
active. The terminal cannot approve a request or save the document through
this route.

`HoroWorkspaceLiveCliInternal` admits the workspace family with its own two-command
registry and workspace transport error mappings. The native entry routes this
family before preparing the product command catalog. Product help still lists
both workspace descriptors. The selected adapter sends one request to the
live Editor, which retains project ownership.
`HoroNativeCliInvocationInternal` supplies shared argument and output admission,
standard terminal error mappings, deadlines and native interruption.
The adapter sends and receives serialized packets through
`WorkspaceLiveClientProtocol.h`. The codec and the Editor-side protocol retain
the typed JSON model. The `host-protocols` build profile compiles the same adapter,
codec, native invocation and pipe used by both products.
`HoroWorkspaceLiveCliTests` exercises the production workspace entry in that
profile, including terminal error envelopes and a Windows pipe round trip.

`HoroCliCommandRegistryTests` compiles the same dispatcher cases in the full
product and the `host-protocols` profile. The cases inject a process runner
through `HoroEngine::PlatformProcessContract`. The test executable links the
contract and the CLI library, with a configure-time check of its link closure.

Horo Engine partitions command-line and automation tasks across three dedicated
composition roots:

```text
┌─────────────────────────────────────────────────────────────────────────────┐
│                                 Horo Engine                                 │
├───────────────────────────┬───────────────────────────┬─────────────────────┤
│        horo-engine        │        HoroEditor         │       horopak       │
│                           │                           │                     │
│ - Headless host & CLI     │ - Graphical Editor IDE    │ - Standalone pack   │
│ - Project / Asset / Test  │ - ImGui screen host       │   and cook utility  │
│ - Headless MCP server     │ - Viewport rendering      │ - Archive format    │
│ - Zero GUI / GPU default  │ - Embedded MCP server     │ - Zero GUI/Renderer │
└───────────────────────────┴───────────────────────────┴─────────────────────┘
```

### 1. `horo-engine` (Primary Host & Terminal CLI)

- **Binary**: `apps/horo-engine`
- **Ownership**: The primary terminal executable, batch automation host, test runner,
  and headless MCP server.
- **Dependencies**: Links `HoroEngine::Application`, `HoroEngine::CliHost`,
  `HoroEngine::Platform`, `HoroEngine::Foundation`, `HostObservability`, and domain
  service libraries (`HoroEngine::Assets`, `HoroEngine::Testing`,
  `HoroEngine::ProjectMigrations`).
- **Invariants**:
  - Compiles and runs in headless environments (CI runners, containers, servers)
    without display servers (X11, Wayland, Cocoa) or GPU hardware contexts.
  - Does NOT link `HoroEngine::Gui`, ImGui, or concrete viewport renderers
    (`HoroEngine::EditorViewportOpenGL`, `HoroEngine::EditorViewportMetal`).
  - Commands requiring GPU acceleration (e.g. GPU baking) declare explicit
    capabilities and select null/headless backends when run without display hardware.

### 2. `HoroEditor` (Graphical IDE & Embedded MCP Host)

- **Binary**: `apps/HoroEditor`
- **Ownership**: The graphical authoring environment, document workspace, docked
  panel host, and live viewport render extractor.
- **Dependencies**: Links `HoroEngine::Gui`, `HoroEngine::EditorServices`,
  `HoroEngine::EditorRenderExtraction`, `HoroEngine::RenderFrontend`,
  `HoroEngine::Runtime`, concrete render viewports (`OpenGL` / `Metal`), and
  `HoroEngine::Mcp`.
- **Invariants**:
  - Owns window creation, OS presentation loops, ImGui frame rendering, and
    viewport picking.
  - Can host `McpServer` over stdio or local HTTP/SSE while the editor runs,
    dispatching agent tool calls directly to the main editor thread.

### 3. `horopak` (Specialized Asset Packaging & Cook Utility)

- **Binary**: `apps/horopak`
- **Ownership**: Standalone, lightweight CLI utility for `.horo` asset pak creation,
  table of contents (TOC) inspection, integrity verification, compression, encryption,
  and extraction.
- **Dependencies**: Links `HoroEngine::CliHost`, `HoroEngine::CliApi`,
  `HoroEngine::Archive` (pak format, SHA-256/CRC32 verification, AES-128-CTR crypto),
  `HoroEngine::Foundation`, `HoroEngine::Platform`, and minimal asset compilation
  adapters. **`CliHost` is the sole argv parser for `horopak`; no second CLI
  implementation exists.**
- **Invariants**:
  - Strictly forbidden from linking `HoroEngine::Gui`, `HoroEngine::RenderFrontend`,
    `HoroEngine::RenderApi`, `HoroEngine::RuntimeScene`, `HoroEngine::GameplayRuntime`,
    `HoroEngine::Physics`, `HoroEngine::Audio`, or `HoroEngine::Networking`.
  - Cannot instantiate full scene pipelines or launch game runtime loops.
  - A bounded cold-start and memory budget suitable for high-throughput
    containerized asset packaging. Concrete thresholds require a release-build
    benchmark on each supported host profile.

## Host Model and Execution Pipeline

```text
argv / environment / stdin
          │
          ▼
┌──────────────────┐
│  CliOptionParser │ ──> Syntax diagnostics (Exit Code 2)
└─────────┬────────┘
          │ Typed Request
          ▼
┌──────────────────┐
│ CliCommandRegistry│ <── Validated Descriptors from built-in & domain modules
└─────────┬────────┘
          │ Resolved Descriptor & Adapter
          ▼
┌──────────────────┐
│  CliDispatcher   │ ──> Binds CliExecutionContext (CancellationToken, InvocationId, ICliProgressSink)
└─────────┬────────┘
          │ Dispatches request
          ▼
┌──────────────────┐
│ICliCommandAdapter│ ──> Calls Application Services / Domain Use Cases
└─────────┬────────┘
          │ Typed Result
          ▼
┌──────────────────┐
│CliOutputPresenter│ ──> Formats stdout (Pure Human/JSON/JSONL) & stderr (Logs/Progress)
└─────────┬────────┘
          │
          ▼
     OS Exit Code (0, 2..8, 10)
```

The CLI does not invoke GUI code or synthesize editor widget actions.

## Command Registry

Every CLI command is declared through a validated `CliCommandDescriptor`:

```cpp
struct CliCommandDescriptor {
    CommandPath path;
    std::string summary;
    OptionSchema options;
    CapabilitySet capabilities;
    OutputSchema output;
    InteractivePolicy interactive;
    HostAvailability hosts;
    ContractVersion contractVersion;
    SideEffectPolicy sideEffects;
    CancellationPolicy cancellation;
    TimeoutPolicy timeout;
    StdinPolicy stdinPolicy;
};
```

Command paths form a hierarchy:

```text
horo-engine project create
horo-engine project validate
horo-engine project restore
horo-engine scene validate
horo-engine asset import
horo-engine asset cook
horo-engine package restore
horo-engine package verify
horo-engine package cache list
horo-engine package cache clean
horo-engine save inspect
horo-engine save import
horo-engine save export
horo-engine save migrate
horo-engine save load
horo-engine save delete
horo-engine save resolve-conflict
horo-engine build
horo-engine release
horo-engine test
horo-engine console exec
horo-engine mcp serve
horopak inspect
horopak verify
```

Duplicate command paths and option names are startup errors. Help is generated
from the typed registry.

### Registry Activation Contract

`HoroEngine::CliHost` exposes the public descriptor and registry contracts under
`Horo/Cli/`. `CliCommandRegistry::Create` is the sole admission point for both
built-in and approved contributed descriptors. The composition root supplies an
active host, its granted capability set, the newest descriptor contract it
understands, and explicit metadata limits. Admission is atomic and inert: a
failure publishes no partial inventory and invokes no adapter or lifecycle code.

The current compatibility rule accepts the same contract major and descriptor
minor versions no newer than the host. Patch releases remain compatible within
an accepted minor. The registry rejects malformed or duplicate paths and options,
inconsistent option/output schemas, ungranted capabilities, and descriptors that
do not name the active host. These failures retain distinct stable `horo.cli`
error identities so composition diagnostics never depend on message text.

Accepted descriptors are copied, canonicalized, and sorted by hierarchical path.
`Commands`, `Find`, `Discover`, `DiscoverNextSegments`, and `GenerateHelp` read only that immutable
accepted collection; there is no handwritten help or completion inventory.
Options, enum alternatives, and capability requirements are also sorted so the
same contribution set produces byte-identical LF-delimited help and discovery
order on every supported platform. Registry construction and discovery remain
inert: parsing is an explicit invocation step, while dispatch, output presentation,
and adapter execution remain separate later stages.

### Save Command Boundary

Save commands are application adapters under
[ADR-116](../../adr/116-save-data-threat-model-and-trust-policy.md), not direct
filesystem or codec utilities. `inspect`, `import`, `export`, `migrate`, `load`,
`delete` and conflict resolution use distinct capabilities and host confirmation
policy. A command receives a typed save address or an explicitly admitted external
file handle; archive bytes cannot choose their destination root, trust policy or
credential binding.

Inspection applies fixed framing/parser/work budgets and returns bounded allowlisted
metadata plus safe diagnostics. It grants no load, migration or publication authority.
Raw participant export is development-only, requires a separate capability and a
validated output root, and is absent from shipping profiles unless the product
explicitly admits it. `horopak` never parses or mutates runtime `.horosave` files.

### External save inspection

The native headless host grants `horo.save.inspect` on an explicitly selected
directory of exported copies. The following commands accept `--output=json`,
`--output=jsonl` and human output.

```sh
horo-engine save list --archive-root "$copies" --output=json
horo-engine save inspect --archive-root "$copies" --slot "$slot" --output=json
horo-engine save validate --archive-root "$copies" --slot "$slot" --generation "$generation" --output=json
horo-engine save diagnostics --archive-root "$copies" --slot "$slot" --output=json
```

Use an absolute directory and canonical lowercase UUIDs. List returns `count`
and `slot0` through `slotN` in UUID order for immediate regular files named
`<slot UUID>.horosave`. These are unverified candidates. Discovery fails instead
of truncating above 128 candidates, 4,096 entries or 1 MiB of inventory names.
All single-copy commands accept the optional exact `--generation` fence, require
the selected slot in the archive header and read at most 16 MiB per file through
the retained directory authority. The aggregate decoded budget is 64 MiB.

Inspect checks framing, archive integrity and directory metadata. Diagnostics
returns only numeric counts, versions and signature presence so scripts can
redirect the JSON result into a support report. Validate additionally checks
all decoded chunk hashes. Signed copies require a separately composed trusted
verifier before chunk validation. Inspection never establishes authenticity,
product-specific compatibility, participant semantics or authority to load.
The external-copy profile has no live catalog, migration, deletion or write
authority. Existing runtime slot directories and hidden generations remain
outside this workflow.

To inspect participant and record references, request 1–32 entries per page.
When `hasMore` is true, use `nextOffset` and `archiveHash` from the result.
A replaced copy fails the hash check even if it reused the same generation.

```sh
horo-engine save inspect --archive-root "$copies" --slot "$slot" --page-size 16 --output=json
horo-engine save inspect --archive-root "$copies" --slot "$slot" --page-size 16 --offset "$nextOffset" --archive-hash "$archiveHash" --output=json
```

`pageEntryCount` bounds the `entry0`, `entry1`, … field groups in canonical
directory order. `ParticipantIndex` and `RecordIndex` are zero-based positions in
the manifest and that participant's record list. Other fields show schema
version, required status, codec ID and declared stored and decoded byte counts.
Only a verified archive content hash is shown. No game-defined names, record
identifiers, payload previews or unverified per-record digests are exposed.
Framing, integrity or directory failure returns a typed error without a page.

`InspectSaveArchivePage` borrows a reader-admitted archive and copies only the
requested scalar rows. A new CLI invocation still reads one bounded external
file into its own immutable snapshot before admission. It never allocates the
decoded payload to inspect metadata.

Exit 2 indicates invalid arguments, 3 malformed or mismatched archive data,
4 an unavailable reader or verifier, 5 a storage read failure, 6 unsafe access,
7 cancellation and 8 a deadline. Use the structured error code for details.

## Command Contributions & Adapter Equivalence

CLI commands are contributed through validated command descriptors and typed
command adapters (`ICliCommandAdapter`). Built-in modules, first-party tools,
and approved extension packages may contribute commands only through the
host-owned command registry.

```cpp
namespace Horo::Cli {

    /**
     * @brief Presentation-independent progress/event sink exposed to adapters.
     *
     * `CliOutputPresenter` implements this interface and converts events to the
     * active output mode (progress bar for human, JSONL record for jsonl).
     * Adapters must not write stdout or stderr directly.
     */
    class ICliProgressSink {
    public:
        virtual ~ICliProgressSink() = default;
        virtual void Report(const CliProgressEvent& event) = 0;
    };

    /**
     * @brief Invocation-scoped context provided to a CLI command adapter during execution.
     *
     * Adapters receive their domain-service dependencies by constructor injection at
     * registration time. This context carries only the values scoped to a single
     * command invocation: cancellation, identity, and progress reporting.
     */
    struct CliExecutionContext {
        const CancellationToken& cancellation;
        InvocationId             invocationId;
        ICliProgressSink&        progress;
        // ApplicationServices, JobSystem, ConfigurationSnapshot, and output writers
        // are not exposed here. Domain services are injected via the adapter constructor.
    };

    /**
     * @brief Interface implemented by domain modules to contribute CLI behavior.
     */
    class ICliCommandAdapter {
    public:
        virtual ~ICliCommandAdapter() = default;

        [[nodiscard]] virtual const CliCommandDescriptor& GetDescriptor() const noexcept = 0;

        [[nodiscard]] virtual Result<CliCommandResult> Execute(
            const CliCommandRequest& request,
            CliExecutionContext&     context) = 0;
    };

}  // namespace Horo::Cli
```

**Constructor injection** is the only approved mechanism for adapters to access domain
services:

```cpp
// Correct: domain services injected at construction, not discovered at invoke time.
class AssetCookCliAdapter final : public ICliCommandAdapter {
public:
    explicit AssetCookCliAdapter(IAssetCooker& cooker);

    Result<CliCommandResult> Execute(
        const CliCommandRequest& request,
        CliExecutionContext&     context) override;

private:
    IAssetCooker& m_cooker; // injected, not fetched from ApplicationServices
};
```

### Adapter Equivalence Contract

GUI, CLI, and MCP adapters must call the same application use cases for the same
business operation. Differences are limited to:

- input parsing and validation envelope
- presentation format
- transport/protocol error envelope
- interactive prompting policy
- progress delivery mechanism

Domain modules (`AssetCooker`, `ProjectService`, `TestRunner`, `ReleasePipeline`)
own use-case logic, transactions, and state invariants. They must never place
business logic, scene mutation paths, asset import logic, or build algorithms
inside CLI handlers.

[ADR-106](../../adr/106-navigation-bake-ownership-transaction-and-cache.md)
applies this equivalence contract to `horo-engine navigation bake`. The CLI
descriptor parses a project-contained definition/scope, grounded profile set,
target/profile and output mode, then invokes the application-owned
`NavigationBakeService`. It may join/observe an existing identical operation or
wait through the CLI host's bounded operation pump; it never calls a provider
builder, chooses a workspace path, writes a cache/generation, owns a lock or
implements supersession/recovery. Text, JSON and JSONL are presentations of the
same operation terminal result used by GUI, MCP and release cook.

## Separation of Concerns: CLI, Debug Console, and MCP

CLI commands, Runtime Debug Console commands (`DBG-001`), and MCP tools (`MCP-001`)
address different interaction paradigms and maintain distinct registries:

```text
                  ┌──────────────────────────────────────────────┐
                  │            Shared Domain Services            │
                  │  (AssetCooker, ProjectService, TestRunner,   │
                  │   ReleasePipeline, DebugConsoleService)      │
                  └──────▲────────────────▲──────────────▲───────┘
                         │                │              │
                         │                │              │
          ┌──────────────┴──────┐  ┌──────┴──────┐  ┌────┴─────────────┐
          │ ICliCommandAdapter  │  │ IDebugCmd   │  │ McpToolAdapter   │
          └──────────────▲──────┘  └──────▲──────┘  └────▲─────────────┘
                         │                │              │
     ┌───────────────────┴──────┐  ┌──────┴──────┐  ┌────┴─────────────┐
     │   CliCommandRegistry     │  │ DebugConsole│  │ McpController    │
     │   (HoroEngine::CliHost)  │  │ (Runtime)   │  │ (HoroEngine::Mcp)│
     └───────────────────▲──────┘  └──────▲──────┘  └────▲─────────────┘
                         │                │              │
                    Terminal argv    In-Game Console   AI JSON-RPC
```

1. **CLI Registry (`CliCommandRegistry`)**:
   - Shell argument syntax (`--flag`, positional arguments, `--` termination).
   - Stdin streaming policies, human vs JSON/JSONL output formatting, and OS exit codes.
2. **Debug Console (`DebugConsole`)**:
   - In-game console syntax, cvar read/write, autocomplete, in-game terminal overlay,
     game pause/step integration, product-profile gating (shipping vs dev).
3. **MCP (`McpController`)**:
   - JSON-RPC 2.0 protocol over stdio/SSE with JSON Schema parameter definitions,
     structured tool responses, and LLM context payloads.

### Delegation Seams

- **Debug Console Delegation**:
  The CLI does not duplicate runtime console commands. `horo-engine console exec "<cmd>"`
  (or `--exec-console="<cmd>"`) delegates execution to `DebugConsoleService` /
  `IDebugConsoleHost` on an initialized headless or connected instance, respecting
  console permissions and product profiles.
- **Headless MCP Serve**:
  `horo-engine mcp serve` initializes the headless `McpServer` over stdio or SSE.
  The CLI ensures strict stream isolation: JSON-RPC communication on `stdout` is
  isolated from engine diagnostic logging (routed to `stderr`).

## Parsing

Parsing produces a typed request or a list of diagnostics. It does not start
application work.

Rules:

- unknown options fail
- missing required values fail
- enum and numeric ranges validate before execution
- `--` terminates option parsing
- response/config files require an explicit supported format
- paths are normalized by the platform adapter
- credentials are never accepted in positional arguments
- external save inputs are untrusted and use the same bounded application admission
  pipeline as GUI/MCP; a canonical save-directory path does not skip verification

Common options such as project, output format, logging, and non-interactive mode
use one shared descriptor inventory. The current shared names are `--project`
(`-p`), `--output` (`-o`), `--log-level`, `--non-interactive` and `--timeout-ms`; command
registration rejects any local long-name or short-name collision with that inventory.

`CliOptionParser` performs a bounded, allocation-visible pre-dispatch pass. It
resolves the longest registered command path, accepts long and single-character
short options, produces typed values for flags, strings, integers, finite
floating-point numbers, closed enums, and platform-normalized paths, then binds
ordered typed positionals. Grouped short options are deliberately unsupported.
Unknown commands, malformed values, duplicates of non-repeatable options, missing
required values, conflicting schemas, and extra positionals produce bounded
structured diagnostics without including argument contents.

## Configuration

CLI options participate in the precedence defined by
[Configuration System](../foundation/configuration-system.md). Explicit command options
override environment and persisted configuration only for keys the command is
allowed to control.

The parser never reads environment variables or persisted files. The composition
root supplies an immutable `ConfigurationSnapshot` already resolved by the
configuration system. Invocation values win over that snapshot; when invocation
input is absent, only a descriptor-declared configuration key is consulted, and
the exact `ConfigurationSource` provenance is retained. Descriptor defaults are
the final fallback. A type-incompatible resolved value fails parsing rather than
being coerced or silently ignored.

The effective safe configuration and its provenance may be shown with a
diagnostic command. Secret values are never printed.

## Output Modes

Canonical modes:

- `human`: concise text and terminal-aware progress
- `json`: one valid JSON result document
- `jsonl`: streaming records for commands that declare a streaming schema

In structured modes:

- stdout contains only schema-valid command output
- logs and diagnostics intended for humans use stderr
- colors and terminal control sequences are disabled
- field names and enum values are versioned contracts
- partial failure is represented structurally

Commands do not silently change schema based on TTY presence. TTY detection may
change presentation only in human mode.

### Output Mode Contract

| Mode | `stdout` | Progress / events |
|:---|:---|:---|
| `human` | Final human-readable payload | TTY: live progress bar on `stderr`. Non-TTY: rate-limited phase updates on `stderr`. |
| `json` | **Single** final JSON envelope only. Never emits partial or streaming records. | Not emitted on `stdout`. Optional human-readable progress on `stderr`; machine consumers must ignore `stderr`. |
| `jsonl` | One JSON object per line: zero or more progress/event records, then one terminal result record. | Events appear on `stdout` as JSONL; no ANSI sequences. |

`--output=json` on a long-running operation (e.g. `horo-engine asset cook --output=json`)
yields **one** envelope at completion. Machine consumers that need incremental progress must
use `--output=jsonl`.

### Output Ownership

Final result and streaming progress have distinct owners. `CliOutputPresenter` is
the only component that writes to `stdout` or `stderr`:

```text
Final payload:
  adapter -> CliCommandResult -> CliOutputPresenter -> stdout

Streaming progress/events:
  adapter -> ICliProgressSink -> CliOutputPresenter -> stdout (jsonl) or stderr (human)
```

Adapters never write `stdout` or `stderr` directly. `ICliOutputWriter` is not
part of the adapter contract.

## Structured Output Envelope

Structured output modes use a stable top-level envelope unless a command
explicitly declares a different streaming schema.

```json
{
  "schemaVersion": 1,
  "command": "project.validate",
  "invocationId": "cli-...",
  "status": "succeeded",
  "result": {},
  "diagnostics": [],
  "error": null,
  "metadata": {
    "durationMs": 123,
    "projectId": "..."
  }
}
```

Rules:

- `schemaVersion`, `command`, `invocationId`, and `status` are always present.
- `result` is command-specific and follows the command's declared output schema.
- `error` uses the canonical Horo serialized error shape.
- `diagnostics` contain safe, structured diagnostics.
- Human logs, progress decorations, prompts, and ANSI control sequences never
  appear in structured stdout.
- New optional fields may be added only under a versioned compatibility policy.
- Commands that return JSONL streams declare a per-record schema and emit the
  same envelope as the final summary record unless they choose a declared
  streaming schema.

### Version-One Presenter Compatibility

`CliOutputPresenter` is the invocation-confined stream owner over `CliTerminalResult`.
It owns copied command metadata and the immutable `ErrorTranslator`; borrowed output
and diagnostic streams outlive it. It is neither copyable nor movable. Completion
is idempotent and emits one result document (JSON) or one terminal `type: result`,
`recordVersion: 1` record (JSONL). Every terminal envelope includes `exitCode` and
`outputSchema: {id, version}` alongside the required fields above. The descriptor's
schema ID/version identifies the flat typed result fields; strings, integers,
numbers and booleans retain their JSON types. Failure has `result: null` and the
unchanged canonical safe error payload.

JSONL admits only its terminal record and, when `CliOutputSchema::progressRecords`
is true, `type: progress`, `recordVersion: 1` records containing `schemaVersion`,
command, invocation ID, phase, completion and message. Undeclared progress is
rejected before writing. Single-document JSON suppresses progress. Terminal
identity, records, and schema do not depend on TTY detection.

A completed batch can retain successful result fields and typed per-item errors in
`CliCommandResult::partialFailures`. Its terminal status is `partial_failure`, with
ordered `partialFailures: [{item, error}]`; the first failed item's shared mapping
determines the exit category. No failure is flattened into a result string.

Readers ignore unknown optional fields within a supported schema/record version.
Adding an optional field preserves version one; removing required fields, changing
their meaning/type, or adding a new record kind requires a new declared version.
Required command-result changes increment the descriptor's output schema version.
The new optional progress declaration defaults to false; existing descriptors keep
their terminal-only contract. Public CLI consumers rebuild for the additive C++
metadata/result layout, with no persisted numeric enum identities introduced.

Normal failures use the shared exact `ErrorTranslator` categories 2/3/4/5/6/7/8/10;
pre-initialization or unexpected process-host failure uses exit 1 and the registered
`cli.host_failure` identity. An unmapped original error is retained, including its
cause and diagnostics, in `CliPresentationOutcome::rejectedError` for owned host
diagnostics; it is never assigned a fabricated application identity or disclosed
using an unvalidated fallback message. The public envelope fails closed with the
safe host-failure payload. Fatal OS signals retain native termination semantics.

The production `horo-engine` host now runs `host inspect`, `host help`,
`observability smoke` and `diagnostics bundle --output-path <absolute.zip>` through
accepted metadata and typed dispatch. Legacy first-argument flags normalize into
those same paths at the app boundary; unknown flags now produce usage failures. Before command admission, those failures
use the versioned `horo.cli.invocation` schema and `cli.invocation` envelope command
rather than claiming that an unexecuted command completed. Each production command
uses a distinct output schema identity for its declared typed field shape.
`--run-network-product` retains its separate existing product-launch contract.
Diagnostic bundle error metadata is exposed by inert
`Diagnostics::DiagnosticBundleErrorDomain()` in its existing Foundation header;
the caller builds the registry and exact mapping table explicitly. Returned
static descriptor pointers are borrowed through registry construction, which
copies all metadata. Creating metadata activates no services and registers nothing.

## Progress

Long-running operations expose progress from the authoritative job store.

Human TTY mode may render a live progress line. Non-TTY human mode emits
rate-limited phase updates. Structured streaming mode emits declared progress
records only when requested.

Progress is bounded and never delays the operation because a consumer is slow.
The host polls `CliProgressProjection` for one correlated operation or job and
coalesces pending updates in `CliProgressMailbox`. A presentation loop drains the
mailbox at its own pace and applies `CliProgressCadence` for human TTY or non-TTY
output. `CliProgressPresenter` writes those coalesced updates on the presentation
thread: human updates go to stderr, JSON mode suppresses them, and JSONL updates
are encoded as progress records on stdout. Adapters may report bounded events
through the mailbox; they do not write to the output streams.
`CliProgressProjection` reads the authoritative operation
record first and uses the job record only before that operation is observed.

## Cancellation And Signals

### Signal Ownership Chain

```text
OS SIGINT / SIGTERM
   -> Platform signal bridge (HoroEngine::Platform)
   -> CancellationSource.cancel()
   -> CancellationToken
   -> adapter / domain use case
```

- **`HoroEngine::Platform`** owns signal registration and the typed bridge. Domain
  operations and adapters never install OS signal handlers.
- **`CliHost`** owns orchestration: it subscribes to the process `CancellationSource`,
  aborts in-flight dispatch, and maps cooperative cancellation to exit code `7`.
- Domain operations observe `CancellationToken` and stop at safe checkpoints.

### Cancellation Semantics

The first interrupt requests cooperative cancellation. A second interrupt within
a configured period may request forced host termination after emergency
diagnostics.

Cancellation:

- propagates to the command's task group
- terminates owned subprocesses through platform policy
- preserves transactional file guarantees
- returns the cancellation exit category

The CLI does not leave background jobs running after process exit.
The host creates one `CliInvocationStopController` per invocation, forwarding
platform interrupt events and host shutdown to it. Its first interrupt cancels
cooperatively; a repeated interrupt supplies a separate forced-termination token.
The dispatcher passes both tokens and the remaining descriptor deadline into
`CliExecutionContext`. A process-capable adapter receives `IExternalProcessRunner`
at the application composition boundary, caps its request timeout to
`RemainingTimeout()`, and passes `Cancellation()` and `ForceCancellation()` to
the runner. The platform runner owns termination and pipe draining. An adapter's
successful result or unrelated failure remains authoritative if cancellation
arrives late;
only an acknowledged cancellation is mapped to timeout when the deadline fired.

## Input Sources

Commands that read from stdin must declare an explicit `StdinPolicy` in their
descriptor.

Supported policies:

- `None`: stdin is ignored and never blocks command execution.
- `JsonDocument`: stdin contains one bounded JSON document.
- `JsonLines`: stdin contains bounded streaming JSONL records.
- `BinaryStream`: stdin contains binary input and requires a declared size or
  bounded streaming policy.

The current parser captures an explicitly selected payload once, enforces the
host byte limit before dispatch, validates complete JSON documents or every
non-empty JSONL record, and enforces a JSONL record-count limit. Binary mode is
opaque but remains byte-bounded. Malformed structured input produces a typed
parse failure with a `stdin` diagnostic location.

Commands must not accidentally block on stdin. In non-interactive mode, a
command may read stdin only when its descriptor declares it and the user selected
the matching input option. A command that declares `StdinPolicy::None` keeps
stdin unopened; it never calls the injected reader. A missing reader, an
unselected mode, or a selected mode that differs from the descriptor fails before
dispatch instead of probing ambient stdin.

## Interactive Input

Commands declare whether they may prompt. `--non-interactive` is supported by
all commands and is implied when no suitable terminal is available unless an
explicit input channel exists.

Prompts:

- are written to the terminal, not machine stdout
- provide deterministic alternatives through options
- never echo secrets
- fail with an actionable error when required input is unavailable

A required prompt can be replaced by its declared option only when the current
invocation explicitly supplies a value. Defaults and configured values cannot
authorize a non-interactive invocation. The non-interactive switch only disables
interaction and cannot serve as a prompt alternative.

Release credentials use credential providers or protected input channels, not
ordinary command arguments.

## Exit Codes

Stable categories:

| Code | Category | Description |
|:---:|:---|:---|
| `0` | **Success** | Command completed successfully. |
| `1` | **Host Failure** | Uncaught host-level exception or pre-initialization runtime failure. |
| `2` | **Usage Error** | CLI syntax error, unknown flag, missing required argument, or invalid option value. |
| `3` | **Input Validation Failure** | Target project, file path, scene, or input payload failed domain validation. |
| `4` | **Capability Unavailable** | Required engine capability, host environment, or dependency is missing. |
| `5` | **Operation Failed** | The requested domain operation encountered a functional error (e.g. compilation error, build failure). |
| `6` | **Security / Permission Error** | Access denied, untrusted script execution, or unauthorized cvar/command execution. |
| `7` | **Cancelled / Interrupted** | Operation was cancelled cooperatively via `SIGINT`/`SIGTERM` or cancellation token. |
| `8` | **Timeout** | Operation exceeded its declared execution timeout. |
| `10` | **Internal Invariant Failure** | Engine bug or unexpected internal invariant violation detected in-process. Not a crash mapping — `SIGSEGV`, `SIGABRT`, and other fatal signals keep OS-native termination semantics and are not rewritten into `10`. |

Code `1` is reserved for legacy or host-adapter failures that occur before the
Horo error mapping layer is available, such as an uncaught host exception or a
failure to initialize the CLI runtime. Normal engine failures use the stable
categories listed above so scripts can distinguish generic process failure from
Horo's typed error domains.

Detailed failure identity remains in the structured Horo error code. Shell
scripts should not infer domain details from prose.

The registry-backed reference implementation is
`Horo::Hosts::TranslateCliError`, with exact composition-root mappings in
`ErrorTranslator`. It emits schema version 1, a numeric `exitCode` and the shared
canonical `error` payload. Mapping and disclosure rules, including the Python
exception categories, are specified by
[Host Translation](../foundation/error-and-diagnostics.md#host-translation).

## CLI And Data Bus

Commands call use cases directly and receive typed results. They may subscribe
to process-level job or lifecycle notifications to refresh queries, but do not
publish command requests through `EngineDataBus`.

One-shot commands stop subscriptions before application services shut down.

### Capability-Scoped Dispatch Contract

`CliDispatcher` owns accepted adapters and binds one `CliExecutionContext` per
validated request. Activation is atomic: an adapter descriptor must exactly
match the accepted registry descriptor, its constructor-bound capability list
must exactly match the descriptor requirements, and every requirement must be
present in the host grant set. Host availability and side-effect authority are
also checked before an adapter can observe the request.

The execution context exposes only the immutable configuration snapshot,
cooperative cancellation/deadline observation, exact declared capability
identities, bounded progress reporting, and invocation correlation. It does not
expose `ApplicationServices`, a mutable engine object, `JobSystem`, an output
writer, or a capability lookup returning service objects. Concrete adapters
receive narrow application use-case interfaces through constructor injection;
GUI and MCP adapters call those same interfaces.

Invocation, operation, job, and application-approved safe project identities
are copied into the terminal envelope on both success and failure. Progress and
typed result fields have explicit count and byte bounds. An adapter invocation
is a structured one-shot scope: it releases subscriptions and joins or cancels
all child work before returning. The composition root destroys the dispatcher,
and therefore its owned adapters, before the injected application services.

## Observability

CLI logs use stderr and the common structured schema. Each command establishes
operation context containing command path, invocation ID, project ID when safe,
and job ID.

Arguments are redacted before logging. Diagnostic bundles may include the safe
effective command configuration but not credentials or arbitrary environment
variables.
Log admission and bundle export share key classification. Camel case and common
separators are equivalent for API key and private key fields, including nested
diagnostic records.

The parser rejects ordinary argv values for any option marked `sensitive`.
This closes the previous path that retained such values in a typed request.
Production commands declare no sensitive argv options. Credential-consuming
adapters must migrate to protected provider inputs when CFG-001.6 supplies the
Configuration reference contract. Sensitive positionals, defaults and ordinary
configuration bindings remain rejected at registry admission.

Diagnostic export requires an invocation-owned output destination. The CLI
calls Foundation's `ValidateDiagnosticBundleDestination` before reporting
collection progress. HostObservability repeats that check before collecting
summaries, and the existing producer checks again before filesystem mutation.
An occupied output or temporary output is an invalid request. Callers retry
with a fresh destination or resolve their owned staging artifact. This
additive API preserves the existing Foundation header ownership and export
allowlist. It performs no destination reservation against concurrent changes.

An explicit `--timeout-ms` is a positive integer of at most one day and must
also fit the command's declared maximum. Rejection occurs before stdin capture
or host activation. A timeout policy with zero default and nonzero maximum
supports opt-in deadlines. Omitting the option preserves that command's
default. This extends the previously rejected opt-in policy state without
changing existing disabled or finite-default policies.
Contributions with a local `timeout-ms` option migrate to the shared option
and `CliTimeoutPolicy`; registration rejects the reserved-name collision.
No in-tree contribution used that local name before this addition.

The native host starts its stop controller before startup and passes the same
absolute deadline through `CliInvocationStopController::Deadline` into
dispatch. Configuration, project acquisition and adapters cannot restart that
deadline. An earlier descriptor deadline can further restrict it. Startup
timeout retains its original diagnostic cause and uses the timeout category.
MCP stdio retains exclusive protocol stdout during timeout and shutdown.

During synchronous native dispatch, an owned progress worker samples the
existing one-slot mailbox. Application ownership remains on the calling lane.
Only that worker accesses the presenter until it joins, then the calling
lane emits the terminal result. Human cadence and mailbox bounds remain in
effect. Output failure requests cooperative stop and is returned after join.
All borrowed owners outlive the worker, including during exception unwinding.

## Migration from Legacy Ad-Hoc Parsing

The migration path removes legacy ad-hoc parsing in `apps/horo-engine/main.cpp`
without maintaining competing sources of truth:

1. **Foundation**: Implement `HoroEngine::CliHost` with `CliCommandDescriptor`,
   `CliCommandRegistry`, and `CliOptionParser`. The descriptor, registry, typed
   parsing, configuration provenance, explicit input policies, and parser-level
   interactive admission portions are complete. Executable composition still
   uses the legacy entry point until the dispatch and presentation stages exist.
2. **Dispatch & Adapters**: `CliDispatcher`, `CliExecutionContext`, typed terminal
   correlation, and the constructor-injected application adapter seam are implemented.
   Migrate built-in commands (`--emit-observability-smoke`, `--diagnostic-bundle`)
   into typed `ICliCommandAdapter` registrations:
   `CommandPath{{"observability","smoke"}}`, `CommandPath{{"diagnostics","bundle"}}`.
   User-facing syntax: `horo-engine observability smoke`, `horo-engine diagnostics bundle`.
3. **Structured Streams & MCP Serve**: Implement JSON/JSONL output presenters,
   cancellation hooks, and headless `horo-engine mcp serve` composition.
4. **Host Switchover**: Replace `apps/horo-engine/main.cpp` entry point with
   `Horo::Cli::CliHost::Run(argc, argv)` and delete legacy `ParseOptions`.

## Testing

Required tests cover:

- registry uniqueness, conflict rejection, and generated help
- parser success, enum/range validation, and diagnostic failures
- option/configuration precedence and provenance
- stdout purity in JSON and JSONL modes (zero logs or control sequences)
- stable exit-code mapping across all 10 categories
- TTY and non-TTY progress behavior
- cancellation, signals, and subprocess termination
- non-interactive prompt failure and fallback
- redaction of arguments and credentials in logs and diagnostics
- headless commands executing without GUI or renderer targets
- equivalence of GUI, CLI, and MCP use-case results
- save inspect/import/export/migrate/load/delete/resolve-conflict capability
  separation, bounded hostile input, shipping-profile denial and raw-state/path/
  credential redaction
- `horopak` isolation (absence of GUI/RenderApi linkage)

## Related Documents

- [ADR-019: CLI Host, Command Ownership, Adapter Equivalence and horopak Boundary Decision](../../adr/019-cli-host-command-ownership-adapter-equivalence-and-horopak-boundary.md)
- [ADR-004: CLI / Core / GUI Boundary](../../adr/004-cli-core-gui-boundary.md)
- [System Design](../foundation/system-design.md)
- [Error And Diagnostics](../foundation/error-and-diagnostics.md)
- [Configuration System](../foundation/configuration-system.md)
- [Concurrency And Job System](../foundation/concurrency-and-jobs.md)
- [Save Game And Persistence](../runtime/save-game-and-persistence.md)
- [ADR-116: Save Data Threat Model and Trust Policy](../../adr/116-save-data-threat-model-and-trust-policy.md)
- [MCP Architecture](./mcp-architecture.md)
- [Runtime Debug Console And Development Overlays](../runtime/debug-console-and-overlays.md)
- [Application Security](../security/application-security.md)

The Windows executable boundary receives UTF-16 through `wmain` and owns its UTF-8
argument storage through synchronous dispatch, including the existing network host
route. MSVC/clang-cl select the wide console entry; MinGW uses a target-local
`-municode` link option. No global code-page state changes. Conversion failures
retain the canonical `cli.parse_failed` identity and use the selected machine
envelope with usage exit 2 before invoking application operations.

## Production Headless MCP Composition

`horo-engine mcp serve` is an admitted CLI command requiring the host's explicit
`horo.mcp.serve` capability. Parsing and inert registry validation precede
application startup. The executable links the MCP controller/session/registry
owners without GUI, window, ImGui, or interactive renderer targets. The existing
headless application services remain constructor-owned; optional capabilities
are never discovered or silently substituted during dispatch.

The command reserves stdout exclusively for `McpLocalTransport` response frames.
CLI syntax failures, startup errors, progress and the final terminal result use
stderr, including when `--output=json` or `--output=jsonl` selects diagnostic
presentation. The shared logger already emits human console records to stderr.
MCP protocol errors retain their JSON framing and use the namespaced producer
identities described in the migration below. The CLI translator registers their
actual metadata. Unmapped service failures retain fail-closed presentation;
mapped CLI cancellation and syntax errors keep their declared exit categories.
The executable does not implement MCP methods, authorization, schema validation,
operation identity, cancellation notifications or framing. The application
composition publishes `observability.smoke` over the same application operation
called by the terminal smoke command. Its declared capability is explicitly
granted to this local session, its owner is Build, and its application
observability lease survives controller drainage. Future tool packs must be
explicitly admitted and injected through the same MCP registry.

The admitted CLI invocation composes one OS-entropy-backed authorization policy
for the registry, controller and sessions. It authenticates its exact projectless
caller, capability set and registry revision using a one-use credential kept
entirely in host memory. Protocol arguments cannot grant identity or capability.
The principal expires after 24 hours; restarting the service authenticates a new
invocation. Authentication does not approve mutation: this noninteractive host
has no local exact-request approval channel, so `observability.smoke` calls return
`mcp.approval_required`. The explicit terminal `observability smoke` command remains
available. Query tools and discovery retain the usual authenticated MCP behavior.

The process owns a bounded stdio polling loop and binds Runtime, Background and
Build owner contexts. Editor context remains unavailable in this composition.
EOF drops incomplete input and disconnects the local session. SIGINT/SIGTERM on
POSIX and console interrupt events on Windows request cancellation through the
host loop. Output uses a finite five-second write budget; a broken output pipe
fails explicitly. Native descriptor flags and signal handlers are restored after
service shutdown. Windows protocol input must be a redirected pipe or file.

Teardown closes transport admission, cancels/drains sessions, then drains the MCP
controller before application extensions, save telemetry, modules and host
observability disappear. Owners are retained through synchronous drainage and
MCP's callback leases retain asynchronous application adapters on a reported
finite drain timeout. No shutdown path destroys callback-owned application state.

## Navigation bake adapter

`HoroCliNavigationAdapters` depends only on CliHost and NavigationBakeAutomation.
Its inert `navigation bake` descriptor declares the exact horo.navigation.bake
capability and canonical human/JSON/JSONL output. Full-project, selected-surface
and validate-only commands invoke the shared NavigationBakeApplication. An exact
canonical definition UUID and Scene-UUID:surface-ID selection are validated before
host acquisition; the host must return the owner bound to that exact definition
and admitted project. No provider or project is discovered by the adapter.

CliExecutionContext now exposes its exact optional AbsoluteDeadline as an owned
steady-clock value. Adapters retaining application work copy that value instead
of rebuilding an absolute deadline from rounded RemainingTimeout. The existing
remaining-duration API remains suitable for synchronous subprocess caps. This is
an additive contract; existing callers retain their behavior and binary consumers
rebuild. Cancellation/presentation failure requests cancellation and observes the
accepted operation through terminal drainage before returning.

### Native navigation error identity migration

The headless navigation host registers actual scheduler, Math, project read,
project compatibility, Scene source and native filesystem metadata before
presenting operation failures. Producer targets own these inert contributions;
hosts do not include private implementation headers or derive descriptors from
messages. Error category selection remains explicit host policy.

The Platform project-read domain stays `horo.platform.project_read`. Its eight
previously unqualified codes (`invalid`, `unsafe_path`, `read_failed`, `capacity`,
`stale`, `unavailable`, `cancelled`, `deadline`) now use the `project_read.` prefix.
This makes the existing identities admissible to the strict error registry,
without weakening canonical namespace validation. Internal consumers compare the
existing typed descriptors and require no call-site migration. Clients matching
serialized error-code strings must add this prefix; no persisted project or
artifact format changes and no parallel legacy aliases are introduced.

The same canonicalization adds `mcp.` to the existing 26 MCP error-code tokens
and `security.` to the existing 13 Security tokens. Their error domains,
severities, authorization policy, and JSON framing are unchanged. Typed descriptor
consumers remain source-compatible; clients matching serialized `error.data.code`
or Security failure code strings must use the prefixed codes. Integration and
Security boundary tests assert the updated wire identities. These are producer
identity fixes required for strict registration of original failures and retained
causes; the host does not invent replacement metadata or discard causes.

### Native navigation composition

The terminal executable explicitly links CliNavigationAdapters,
McpNavigationAdapters and the RecastDetour provider peer. Shared command and tool
adapters remain backend-neutral; only the executable's NavigationCliHost selects
the native builder, project read capability, fixed cache/output namespaces,
scheduler, source authority and entropy. The provider target's existing omitted
implementation returns a typed unsupported result when Recast is disabled;
there is no silent backend fallback. This is a forward host composition edge,
not a dependency from shared feature code into a native provider.

The invocation retains its exact absolute deadline. MCP receives only a bound
project identity/generation and owner pump. Shutdown revokes admission and drains
accepted application work before its scheduler, store and source authority die.

Ordinary synchronous CLI commands own a private native interrupt lease. A
lock-free signal counter is relayed to the existing CliInvocationStopController
outside native handlers, including repeated-interrupt escalation. The tooling
relay joins after application owners drain and before prior native handlers are
restored. MCP stdio retains its existing exclusive signal ownership; two native
bridges are never installed for the same invocation.

Native package and navigation composition use one ProjectProtocolIdentity helper.
It retains the complete SHA-256 root digest while rendering the digest separator
as an underscore, so the opaque project token satisfies MCP authority grammar.
The raw canonical root is never disclosed. The host canonicalizes capability
order before issuing credentials, retaining exact admission matching.
