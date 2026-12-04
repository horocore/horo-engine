# Viewport panel

[ViewportPanel.cpp](ViewportPanel.cpp) adapts the workspace projection to renderer, overlay,
and gesture inputs for one draw. Its interaction target arbitrates capture, navigation, and
object or collider gizmos, returning the selected gesture for the panel to dispatch.
The `editor-viewport-interaction` profile exercises collider selection, commit intents
and cancellation with routed input before the workspace admits an authored edit.
Its suite runs through
`python scripts/dev.py test --module editor-viewport-interaction --suite HoroEditorViewportInteractionTests`.
`HoroEditorViewportPresentationInternal` draws the toolbar, compass, status row, placeholder,
and the borrowed scene review. The in-viewport controls and review return detached actions
that the panel routes to the workspace. It also submits the current framebuffer
extent, grid and selected-light requests through the mounted viewport surface and
draws the ready image. Its offscreen suite runs through
`python scripts/dev.py test --module editor-viewport-presentation --suite HoroEditorViewportPresentationTests`.
The [source tools](sources/README.md) handle terrain and world source authoring. The streaming
overlay draws borrowed evidence for the current world binding.
`HoroEditorViewportPlayCaptionsInternal` draws desktop Play captions using the runtime caption timeline,
configuration, and locale. Its offscreen tests run in the `editor-ui-canvas` profile.
The [viewport workspace](../../viewport/README.md) owns scene command routing.
