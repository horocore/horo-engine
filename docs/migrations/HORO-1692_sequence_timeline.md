# Sequence timeline authoring

HORO-1692 / #1733 / [CIN-005.2] introduces `.hsequence` as an explicit default
source-opener policy for the existing versioned `SequenceAsset` JSON format.
There was no previously defined sequence suffix to migrate. Projects may override
the policy's `sequenceExtensions` without changing asset identity or schema.

`DocumentKind::Sequence` is appended to the public identity enum and persists as
`sequence`. `SequenceDocument.h` belongs to `HoroEditorServices`; the shared
timeline control belongs to `HoroGui` and consumes that declared dependency.
The public-header consumer includes the document contract.
`SequenceDocument::Open` borrows its identity by const reference for admission,
then copies it into the returned owned document; existing callers need no changes.

Asset activation admits the canonical project-contained source through
`SourceFileOpenService`, validates its bounded schema, and opens a persistent
`WorkspacePanelHost` document tab. The tab host is the single focus authority; `ClearDocumentFocus()` transfers
presentation back to native workspace panels without closing documents. The
workspace owns an immutable source lease
and exact SHA-256 revision. Equivalent paths focus the same session; equal asset
IDs reuse it only for the same revision. If the source changes, the workspace keeps the draft open and offers reload.
Invalid sources do not leave ghost tabs.

## Project cook

The project cooker processes registered `core.sequence` assets using the
Standard profile. It checks each embedded asset ID against its sidecar, resolves
typed dependencies in the pinned input snapshot and validates nested playback
before cache reuse. Each artifact contains canonical sequence JSON. The host
retains the previous generation if a reference is missing, cyclic or mistyped.
Media assets still require a producer for the selected target.

## Edit and record

1. In a writable Assets folder, choose **Create Sequence** from the background
   menu and enter a name without the extension. The new tab starts with ten
   seconds at 24 fps. The project registers the source and its identity
   sidecar together. Duplicate issues fresh asset and sequence identities
   while retaining the existing track data. To edit an existing take, open
   its `.hsequence` asset. Zoom and scroll, then select a lane.
   Arrow keys move by whole frames. Home and End reach the boundaries.
2. Add a property track or select an existing scalar channel. Use the value
   input and Set key. Drag a key to another frame or move it numerically.
   A collision leaves both keys in place. The curve plot and timeline share
   the selection. Choose Constant, Linear, Cubic Bézier or Hermite spline
   on the left key to set interpolation for the next segment. For a Hermite
   segment, set a negative incoming frame offset on the right key first,
   then a positive outgoing offset on the left key. Tangent values are
   relative to the corresponding key. Bézier handles cannot cross in time.
   The editor and playback use the same curve sampler. Invalid handle edits
   leave the previous curve and undo history intact.
3. Arm recording on one tab. Commit a local transform from the inspector or
   viewport, or edit a light. The editor records translation, quaternion,
   scale and light intensity against the authored object ID. A preview drag
   writes nothing until committed. Returning to a native panel keeps the
   recording armed. Arming a second tab or starting play ends the first take.
   Disarm to finish the undo group. Compact preview disables recording and
   advanced interpolation controls. Updating an existing value in Compact
   or recording over a key preserves its interpolation and tangent handles.
4. Scrub with recording off. Solo and mute filter the sampled channels
   without altering source bytes. Camera cuts use the scene camera object ID.
   Enable camera preview explicitly to give the timeline viewport authority.
5. Save the tab or use Save All. Autosave uses the workspace interval and
   tracked replacement at the original source path. A changed disk digest
   blocks replacement. Reload adopts the external revision as the save point.
   Undo restores the previous draft against that revision.

A history retains at most 32 snapshots within 32 MiB. A transaction that
cannot retain both sides fails before publication. Legacy lanes with a
nonzero count and no explicit key data remain read-only. No synthetic key
positions or channel targets are inferred.

## Package and replay

Pass the exact authored bytes, asset ID, target, cache digest and resolved
dependency snapshot to `CookSequenceMember`. The graph check rejects cycles,
out-of-tier depth and unresolved references. Include the returned member in
the normal chunk plan and archive. Use `LoadSequenceMember` on a mounted
provider and retain the immutable asset while using borrowed curves.
For nested playback, use `LoadSequenceGraph` with the selected tier and
host-resolved media. The loader fetches each reachable sequence once, counts
its stored envelope against the aggregate budget (64 MiB by default), and
returns the owned sources and an occurrence-specific plan together.

`SampleSequenceObject` applies local channels against an unmodified scene
pose. `BuildSequenceCameraPlan` uses one tick per frame. `SampleClips`
provides absolute media positions for one source. Use `CompositeClipPlan`
for nested playback. Its slots follow depth-first authored order. Two uses
of the same child have separate parent slots and independent clocks.
Inactive slots clear their sample on every seek. The expanded graph must
fit the tier track limit and 65,536 windows. The host prepares audio lanes and
animation action slots before calling the media adapters. Audio continues
to use the scheduling boundary described in
[the sequencer architecture](../architecture/runtime/cinematic-sequencer-architecture.md)
under #525, #537 and #607.

On a discontinuity, submit Scrub or Seek with a new producer generation.
Wait for the hold acknowledgement before calling `PrerollSequenceAudio`.
Wait for the preroll acknowledgement before submitting Play with the next
occurrence. Audio fades the last held sample to zero, repositions the
resident voice while silent and ramps the new samples in. The callback
uses the prepared voice ramp length. A duplicate occurrence is stale.
The reverse-seek regression checks both ramps against the output PCM at
48 kHz with an eight-frame ramp, double pitch and a change of polarity.

## Qualification and remaining coverage

From a configured Linux x86-64 desktop test build, run
`cmake -P <source>/tests/cmake/RunCrossModuleQualification.cmake`.
CTest writes `cross-module-results.xml` in the build directory.

The controller tests exercise real viewport and inspector
commands, dirty projections and file replacement. Camera integration tests
edit and mount an archive in memory and compare seeks with editor preview.
The separate `HoroSequenceReplay` test starts an author process that creates
the asset, records a transform channel and light intensity, previews the
take, saves the source and cooks `assets.horo`. After the author exits,
a runtime-only executable reads the package from a separate working
directory. It resolves a 48 fps parent and its recorded 24 fps child.
The loader must fail when the byte budget is one byte short and succeed
at the exact combined envelope size.

Both processes now report 47 samples. The test visits all 21 parent
frames forward and backward, then seeks to parent frames 0, 10, 20, 6
and 0. Each row gives the parent frame, child frame, translation X,
intensity and selected camera X. The child frame and translation equal the
parent frame divided by two and rounded down. Intensity remains 3. The
author sets cuts on child frames 0, 5 and 10. The camera service must
publish X = 10 on parent frames 0–9, X = 20 on frames 10–19 and X = 10
on frame 20. Both directions include the final one-frame cut. The runtime
samples the mounted graph in the runtime camera domain. The preview
uses the recorded source in the editor preview domain.
Linux x86-64 GCC 14 Release builds with the GUI enabled and disabled
each matched all 47 samples on the headless target.

### Desktop replay evidence

At `dc0a82a95`, the following Debug reports contain the preview and
mounted archive transcripts in `build/ci/ctest.xml`. Each process produced
the expected five columns for all 47 samples in `HoroSequenceReplay`.
The same reports passed the combined event traversal, saved media windows,
graph depth and cycle rejection, and nested dialogue ramp tests.

| Host | CTest report | Preview | Mounted runtime |
| --- | --- | --- | --- |
| Linux GCC | [Linux artifact](https://github.com/horocore/horo-engine/actions/runs/50447645445/artifacts/17299470346) | 47/47 | 47/47 |
| Windows MSVC | [Windows artifact](https://github.com/horocore/horo-engine/actions/runs/50447645445/artifacts/17297926480) | 47/47 | 47/47 |
| macOS Clang | [macOS artifact](https://github.com/horocore/horo-engine/actions/runs/50447645445/artifacts/17303741940) | 47/47 | 47/47 |

Run `ctest -R '^HoroSequenceReplay$' -V` to capture both transcripts.
These checks exercise headless authoring and package playback. They compare
the selected camera position before rendering. The camera integration
work in #1706 covers rendered output on native backends.

- Editor preview (#1736) applies light intensity tracks as one set keyed by
  object identity. Solo isolates one lane and closing the document restores
  the authored values. Duplicate and missing light targets reject the set.
- Cinematic tools (#1735) capture the built-in channels above. Custom scalar
  inspectors must supply their resolved binding to `RecordScalar`.
- Editor persistence (#1738) updates the tracked source on autosave. The
  in-memory undo history is session-local.
- The editor workflow in #1708 tracks interactive qualification separately
  from the two-process package test in #1740.

### Composite track and keyboard regressions

On Linux x86-64, run `HoroCinematicRuntimeTests "[composite]"` to replay
the event and nested media fixture. The 24 fps parent spans frames 0 to
10. Every position is evaluated twice from each end in a non-monotonic
order. Audio and animation must both resolve to twice the parent frame.
The event handler must remain silent before commit, then report exactly
the keys crossed in traversal order, including a key at the destination.
The Linux run passed 916 assertions. Device audio continuity is tested
separately by `HoroAudioEditorPreviewTests "[cinematic]"`.

In the editor timeline, Enter or Space selects the focused lane at the
current frame. Tab reaches the value and interpolation controls and the
set, move and delete actions. The keyboard regression exercises these
requests without moving the playhead or starting a pointer drag.
English and Turkish layout tests exercise 100%, 150% and 200% UI scale.
