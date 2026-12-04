# Editor Core

Editor Core owns headless authoring state. It applies typed document commands,
keeps undo history, manages source documents, and prepares reviewed edits.

| Directory          | Responsibility                                                 |
|--------------------|----------------------------------------------------------------|
| `animation/`      | Animation documents and cinematic property diagnostics          |
| `document/`        | Scene state, validation, undo/redo, save and recovery          |
| `navigation/`      | Editing the authored navigation definition                     |
| `project_model/`   | Project edit guard, scene value helpers and document errors    |
| `source_document/` | Opening, editing, recovering and saving source files           |
| `proposals/`       | Reviewing and staging changes before document publication      |
| `sequence/`        | Authored sequences and timeline data projection                |
| `workspace/`       | Workspace identities, commands, and event routing             |

The graphical host composes these libraries with the UI, viewport renderer
and Play runtime. Shared scene formats and engine data models stay with their
owning modules. External consumers use the public headers under `include/Horo/`.

Build these libraries with `python scripts/dev.py build --module editor-core`.
The equivalent CMake profile uses `HORO_EDITOR_CORE_ONLY=ON` and the
`HoroEditorCore` target. See the [build guide](../../../docs/architecture/delivery/build-system.md)
for testing and SDK installation.
