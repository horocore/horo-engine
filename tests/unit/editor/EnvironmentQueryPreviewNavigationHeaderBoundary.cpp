#include "editor/screens/workspace/ai/queries/preview/EnvironmentQueryPreviewNavigation.h"

#include <type_traits>

namespace Horo::Runtime {
    class RuntimeScene;
    class RuntimeSceneService;
    class SceneCommandBuffer;
}  // namespace Horo::Runtime

namespace {
    template <typename T>
    concept CompleteType = requires { sizeof(T); };

    static_assert(std::is_default_constructible_v<Horo::Editor::EnvironmentQueryPreviewNavigation>);
    static_assert(!CompleteType<Horo::Runtime::RuntimeScene>);
    static_assert(!CompleteType<Horo::Runtime::RuntimeSceneDefinition>);
    static_assert(!CompleteType<Horo::Runtime::RuntimeSceneService>);
    static_assert(!CompleteType<Horo::Runtime::RuntimeSceneView>);
    static_assert(!CompleteType<Horo::Runtime::SceneCommandBuffer>);
}  // namespace
