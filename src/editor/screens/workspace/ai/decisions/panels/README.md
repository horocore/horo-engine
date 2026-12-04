# Decision authoring panels

[DecisionGraphAuthoringView](DecisionGraphAuthoringView.h) draws the Behavior Tree controls
and the editable task properties for Behavior Tree, State Machine and Utility graphs. Its
drafts belong to the view. It reads the current authored tree, installed choices and saved
review evidence, then returns an edit for the displayed document revision.

The [workspace graph view](../graph/README.md) coordinates the canvas selection and routes
those edits to the document owner. The owner resolves the saved subtree closure through
[DecisionTreeSubtreeCatalog.cpp](DecisionTreeSubtreeCatalog.cpp).
