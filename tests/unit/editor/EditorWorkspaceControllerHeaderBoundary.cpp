#include "editor/screens/workspace/EditorWorkspaceController.h"

namespace {
    template <typename T>
    concept CompleteType = requires { sizeof(T); };

    static_assert(!CompleteType<Horo::Editor::EditorWorkspaceViewModel>);
}  // namespace
