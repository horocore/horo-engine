#include "editor/screens/workspace/EditorWorkspaceViewModel.h"

namespace Horo::Editor {
    class ActivityBarLayout;
}

namespace {
    template <typename T>
    concept CompleteType = requires { sizeof(T); };

    static_assert(!CompleteType<Horo::Editor::ActivityBarLayout>);
    static_assert(!CompleteType<Horo::Editor::WorkspaceDockLayoutState>);
    static_assert(!CompleteType<Horo::Editor::WorkspaceLayout>);
    static_assert(!CompleteType<Horo::Editor::WorkspacePanelPresentation>);
}
