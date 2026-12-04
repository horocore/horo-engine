# Editor XR tools

Owns the editor simulator panel, its controls and status, and the adapter that supplies Scene data to the simulator. The [application XR host](../../../apps/HoroEditor/composition/xr/) owns Play session setup. The [XR runtime](../../runtime/xr/README.md) owns tracking and frame execution.

| If you are changing | Start here |
| --- | --- |
| Pose, movement and hand controls | [Simulator controls view](EditorXRSimulatorControlsView.cpp) |
| Workspace mount and Play command routing | [Simulator panel adapter](EditorXRSimulatorPanel.cpp) |
| Displayed status, controls and capture | [Simulator panel view](EditorXRSimulatorPanelView.cpp), [simulator model](EditorXRSimulatorModel.cpp) |
| Scene data supplied to a simulator session | [Simulator Scene source](EditorSimulatorSceneSource.cpp) |
| End-to-end simulator workflows | [Simulator workflow tests](../../../tests/integration/xr/XRSimulatorWorkflowTests.cpp) |

Use the editor design system and localization for panel changes. Keep headset-specific capabilities and native handles in the [OpenXR adapter](../../runtime/xr/openxr/README.md).

The `editor-xr-simulator` profile builds the panel, control view, and
backend-neutral simulator without the workspace or a native XR backend.
`HoroEditorXRSimulatorPanelTests` covers mounted Play actions and the simulator's
step result in an offscreen ImGui context. `HoroEditorXRSimulatorControlsTests`
covers control drafts, and `HoroXRSimulatorTests` covers the simulator runtime.
