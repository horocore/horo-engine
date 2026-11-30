# Asset browser grid

[AssetBrowserGrid.cpp](AssetBrowserGrid.cpp) lays out the browser entries and
[AssetBrowserCards.cpp](AssetBrowserCards.cpp) draws the individual cards.
[AssetBrowserBrowseState.h](AssetBrowserBrowseState.h) owns filtering, selection,
and scroll-to-selection requests. Its tests run in the standalone `editor-dock` profile.
[AssetBrowserInteractionSession.h](AssetBrowserInteractionSession.h) owns popup
state and translates asset actions into workspace commands.
Browse commands and dialogs live in [commands](../commands/README.md).
