# Workspace hierarchy

[HierarchyPanel.cpp](HierarchyPanel.cpp) adapts the workspace frame and routes Hierarchy intents to the workspace.
[HierarchyPanelView.cpp](HierarchyPanelView.cpp) draws the rows, owns transient input, and emits those intents.
[HierarchyEditSession.h](HierarchyEditSession.h) projects borrowed scene rows and selection in the headless projection target.
The [prefab helpers](prefab/README.md) project source-owned rows and carry the exact publication through context actions and drag and drop.
