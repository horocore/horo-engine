#include "editor/renderer/xr/EditorXrSceneSourcePort.h"

#include <type_traits>

namespace Horo::Render {
    struct RenderStaticMeshInstance;
}

namespace {
    template <typename T>
    concept CompleteType = requires { sizeof(T); };

    static_assert(std::is_copy_constructible_v<Horo::Editor::EditorXrSceneSourcePort>);
    static_assert(!CompleteType<Horo::Editor::PreparedEditorXrGeometry>);
    static_assert(!CompleteType<Horo::Render::RenderStaticMeshInstance>);
}  // namespace
