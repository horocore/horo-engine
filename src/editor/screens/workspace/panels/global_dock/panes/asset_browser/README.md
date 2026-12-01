# Asset browser pane

[AssetBrowserPane.cpp](AssetBrowserPane.cpp) assembles the browser and
[AssetBrowserToolbar.cpp](AssetBrowserToolbar.cpp) draws navigation and filtering controls.
The [grid](grid/README.md) handles the cards and interaction state. The [command helpers](commands/README.md)
handle actions and dialogs using admitted workspace operations.

The Dock profile builds the grid geometry, card renderer, and Content Browser's
immutable entry filtering and sorting. The card renderer borrows the active
renderer only through its UI texture capability. The full workspace supplies
asset icon choices, loads directories, and handles commands that change the project.
