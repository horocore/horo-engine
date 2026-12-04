# Prefab editing

[Workspace commands](workspace/README.md) route prefab tools from the editor.
[Document sessions](document/README.md) own prefab source state and preview stages, while
[hierarchy adapters](hierarchy/README.md) translate local object identities for the panel.
[Asset operations](assets/README.md) cover creation, previews, and apply transactions.

`HoroPrefabDocumentSessionInternal` builds the document, persistence, layers
and preview-stage owner. The workspace edit fence and edit values are staged by
`HoroEditorPrefabDocumentCommandsInternal`. The mounted Prefab document
draws its own source controls and borrows the workspace viewport for its stage.
`HoroEditorPrefabCreationInternal` builds selection
capture and durable asset publication. Tests for these capabilities link the
owning target directly.

`HoroEditorPrefabApplyInternal` owns apply transactions.
`HoroEditorPrefabAssetPreviewInternal` owns thumbnail data and its provider.
