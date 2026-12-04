# Physics inspector

[InspectorPanelPhysics.cpp](InspectorPanelPhysics.cpp) binds the current selection
and document fence, draws collider contributor selection, and routes requests
through the panel's Physics session. The [editing helpers](editing/README.md)
draw the panel-owned draft and emit Apply or Cancel after contributor selection.
