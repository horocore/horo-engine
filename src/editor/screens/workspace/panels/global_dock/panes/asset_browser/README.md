# Asset browser pane

[AssetBrowserPane.cpp](AssetBrowserPane.cpp) assembles the browser from borrowed
directory and dialog views. [GlobalDockWorkspaceView.cpp](../../../../docking/GlobalDockWorkspaceView.cpp)
projects the workspace frame and routes typed requests. The pane owns selection
and preview textures through attachment, draw, and detachment.
[AssetBrowserToolbar.cpp](AssetBrowserToolbar.cpp) draws navigation and filtering controls.
The [grid](grid/README.md) handles the cards and interaction state. The [command helpers](commands/README.md)
handle actions and dialogs using admitted workspace operations.

The Dock profile builds and tests the pane, including grid geometry, card
rendering, and immutable entry filtering and sorting. The card renderer
borrows the active renderer through its UI texture capability. The full workspace
supplies asset icon choices, loads directories, and handles project mutations.
