# Asset browser pane

[AssetBrowserPane.cpp](AssetBrowserPane.cpp) assembles the browser and
[AssetBrowserToolbar.cpp](AssetBrowserToolbar.cpp) draws navigation and filtering controls.
The [grid](grid/README.md) handles the cards and interaction state. The [command helpers](commands/README.md)
handle actions and dialogs using admitted workspace operations.

The Dock profile builds the grid geometry and the Content Browser's immutable
entry filtering and sorting. The full workspace handles directory loading,
thumbnail uploads, and commands that can change the project.
