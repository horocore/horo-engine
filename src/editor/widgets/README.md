# Editor Widgets

Editor Widgets owns reusable ImGui controls and their visual presentation.

| Directory | Responsibility |
| --- | --- |
| `controls/` | Shared controls and label layout |
| `accessibility/` | Metadata recorded by controls for accessibility inspection |
| `icons/` | Shared vector icons |
| `theme/` | Theme palettes, presets, and ImGui style |
| `timeline/` | Sequence timeline rendering and interaction |

`Targets.cmake` defines the same `HoroEditorDesignSystem` and
`HoroEditorSequenceTimeline` libraries for the Editor and the standalone build.
Public headers live in `include/Horo/Editor/`. The timeline reads the headless
timeline model from [Editor Core](../core/README.md). The graphical host owns
window and renderer setup.

```bash
python scripts/dev.py build --module editor-widgets
python scripts/dev.py test --module editor-widgets
```
