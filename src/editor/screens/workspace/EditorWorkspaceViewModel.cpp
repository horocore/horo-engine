#include "EditorWorkspaceViewModel.h"

#include "Horo/Editor/NavigationDefinitionSnapshot.h"
#include "Horo/Editor/PhysicsInspectorTypes.h"
#include "editor/gameplay/EditorPlayInspection.h"
#include "editor/screens/workspace/ai/blackboard/BlackboardWorkspaceDocument.h"
#include "editor/screens/workspace/ai/decisions/DecisionGraphDocument.h"
#include "editor/screens/workspace/ai/decisions/panels/DecisionTaskPaletteTypes.h"
#include "editor/screens/workspace/ai/queries/EnvironmentQueryWorkspaceDocument.h"
#include "editor/screens/workspace/sequence/SequenceWorkspaceDocument.h"
#include "editor/screens/workspace/ui_canvas/UiCanvasWorkspaceDocument.h"
#include "editor/source_editor/HoroScriptAuthoringConfig.h"

namespace Horo::Editor {
    // Complete feature projections at their owner while keeping value-copy semantics for consumers.
    EditorWorkspaceViewModel::EditorWorkspaceViewModel() = default;
    EditorWorkspaceViewModel::~EditorWorkspaceViewModel() = default;
    EditorWorkspaceViewModel::EditorWorkspaceViewModel(const EditorWorkspaceViewModel &) = default;
    EditorWorkspaceViewModel::EditorWorkspaceViewModel(EditorWorkspaceViewModel &&) = default;
    EditorWorkspaceViewModel &EditorWorkspaceViewModel::operator=(const EditorWorkspaceViewModel &) = default;
    EditorWorkspaceViewModel &EditorWorkspaceViewModel::operator=(EditorWorkspaceViewModel &&) = default;
}  // namespace Horo::Editor
