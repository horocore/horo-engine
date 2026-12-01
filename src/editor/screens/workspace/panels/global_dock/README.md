# Global dock

[GlobalDockPanel.cpp](GlobalDockPanel.cpp) owns registration, active-pane
selection, layout, and attach/detach. Its target builds in the isolated
`editor-dock` profile.
[GlobalDockBuiltInPanes.h](GlobalDockBuiltInPanes.h) defines the standard
workspace pane order and its typed navigation entry points. The host only
registers and selects panes by stable ID.
[GlobalDockPaneChrome.cpp](GlobalDockPaneChrome.cpp) implements the shared frame and controls.
Look under [panes](panes/README.md) for tool-specific presentation and action handling.
Pane implementations link `HoroEditorGuiContext` for drawing and declare their
own service and command contracts. The workspace composition supplies those
capabilities at attachment.
