# Editor shared-control metadata

The editor's `GuiScreenHost` owns a bounded observation capture bound explicitly
to its actual ImGui context. Shared controls submit role, resolved name, typed
value and current framework state immediately after their real item. The first
coverage includes buttons, activity/icon buttons, checkboxes, toggles, text
inputs, text links, theme chips, side dock tabs, and dropdown fields/rows.
Side dock tabs expose their localized names, selected state and keyboard focus.
Document tabs expose the displayed caption, including literal hashes and the
dirty marker, as their name. The workspace supplies only the file name for a
source tab. The separate path tooltip and internal ID stay out of captured text.
A closable tab also exposes an independent button named by its localized close
tooltip. Keyboard focus can move between these items while the selected state
stays on the active tab.
The contrast panel names its source, theme pair and text category selectors.
Each color control exposes a swatch button and a separate text field with the
same localized name. Tab to the swatch and press Enter to open the picker.
The draft text stays redacted, including when it contains an invalid color.
The picker internals are outside this shared-control observation.
Settings sliders publish the localized row label and the current integer value.
Tab moves between controls. Left and Right step from the minimum and can reach
both bounds. Invalid ranges and nonpositive steps disable the control. Hidden
IDs retain their original interaction identity across locale changes.

## Finding direct widget calls

The Python CI lane runs `tests/python/test_editor_control_metadata.py`.
Use `python3 -m pytest -q -s tests/python/test_editor_control_metadata.py`
to list direct ImGui control calls in editor screen and modal sources.
The check reports increases per file and widget type against the recorded
inventory. Review each reported line and use a shared control that emits
metadata. Remove inventory entries as legacy controls migrate.

This source check skips comments and literals. It cannot resolve C++ aliases,
macro expansion, conditional compilation or a same-count replacement within
one file. Some custom hit surfaces use invisible buttons. Inspect their
semantics in context before classifying a call as a missing accessible name.

This implements the design system's baseline metadata seam. These observations
are distinct from a Runtime UI accessibility snapshot: they have no Runtime UI
node identity, audience, focus graph, presentation receipt or native action grant.
Runtime UI retains those authorities. The platform bridge's capability is
unchanged; this capture does not establish native screen-reader support.

## Ownership and lifecycle

The editor host owns the capture. The shared design system implements it. The non-installed
`HoroEditorControlMetadataInternal` interface exposes only its narrow header to
GUI implementation and regression tests, with an explicit Runtime UI schema
dependency. No repository-wide include path or new installed header is added.

One capture may bind each framework context. Binding neither reads nor replaces
foreign `ImGuiIO::UserData`. Actual lifecycle hooks start and finish frame
attempts, and context shutdown revokes the context borrow. Owner destruction
removes only its own hooks. Explicit rebinding retires the previous context's
observations; shutdown does not permit host drawing to recreate the binding.
All operations run on the existing GUI owner thread, including context teardown.
There are no worker callbacks or independent mutable widget/focus values.

Built-in GUI live compilation resolves the observation/lifecycle symbols to their
original host addresses. Mutable capture storage stays with the host. Changes to
its private layout, the GUI host object layout or shared headers require a host
rebuild/restart under the existing GUI live-development contract.

## Bounded observations and privacy

Cold setup reserves two stores, each with at most 2,048 controls and 128 KiB of
copied text. Each field is limited to 4,096 bytes. Context-hook lookup has a fixed
64-hook admission ceiling. Identity duplicate detection uses a reserved table.
Successful registration copies into those stores without growing containers.

The complete attempt is published at the framework's actual end-of-frame hook.
Capacity, duplicate source identity and invalid-fact failures expose empty control
and text spans with an explicit status. The next frame may recover. Source IDs
remain actual window/item observations and cannot authorize native callbacks.

Framework label identity suffixes are excluded from names. Resolved tooltip and
content text preserves literal hash characters. Missing visible names are counted;
hidden widget IDs and text-input placeholders are not substituted as names.
A label consisting only of common spacing, directional controls or variation
selectors counts as missing. Malformed UTF-8 labels and exposed text invalidate
the entire attempt. Resolved labels are copied before return. Free-text inputs are redacted, and the
capture enforces redaction even if a caller supplies a text value. Scalar inspector
rows expose their numeric model values without reading the editable text buffer.
The semantic integer is signed 64-bit. Larger unsigned values use the exact decimal
digits of the model value with user-content provenance to avoid rounding.
Vector rows append the visible axis to the property name. Each axis is a separate
field. An axis displaying a mixed selection omits the numeric value.
Framework focus and disablement override conflicting supplied state bits.

Frame views are synchronous borrows, valid until the next completed frame or
capture retirement. An asynchronous consumer must use the existing Runtime UI
publication/copying boundary. Persistent QA recording, its explicit opt-in,
semantic publication, native dispatch and a review panel remain separate work.

## Migration and verification

`GuiScreenHost` gains a private owned member, changing its C++ object layout.
Rebuild the editor, all C++ consumers of that host header and built-in GUI live
modules; restart the development host. Component props, the versioned Runtime UI
semantic schema and the gameplay module C ABI are unchanged. Public-header
ownership remains with the existing `HoroGui` owner.

Both buffer-backed and string-backed `InputTextControl` fields accept a
resolved label before the stable ID. Pass the same localized label used by
the surrounding row. Keep it independent of the editable storage. The
original overloads still use framework label syntax, and all overloads omit
editable content and placeholder text from metadata.

The original slider signature remains available. A new overload accepts
the resolved label followed by the stable ID. Code that takes the function
address should select its signature explicitly. Rebuild consumers of
`EditorUiComponents.h` and restart the editor for the shared controls.

`HoroEditorUiComponentsRenderTests` exercises the actual shared widgets and
frame hooks, including names, typed values, redaction, focus, keyboard
navigation, allocation probes, context isolation, capacity and recovery.
The tests run without a display and do not establish native speech delivery.
