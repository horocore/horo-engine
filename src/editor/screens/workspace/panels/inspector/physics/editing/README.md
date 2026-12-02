# Physics inspector editing

[PhysicsInspectorSession.h](PhysicsInspectorSession.h) retains typed drafts and lossless
input text across frames. [PhysicsInspectorFrame.cpp](PhysicsInspectorFrame.cpp)
draws the mounted body, collider and constraint cards and resolves Apply or
Cancel. It borrows the current draft and project choices for the draw. The
panel prepares the fenced gesture through the session. Canonical changes and
history belong to the attached host.
