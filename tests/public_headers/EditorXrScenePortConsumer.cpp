#include "EditorSimulatorSceneSource.h"
#include "editor/renderer/xr/EditorXrSceneGeometry.h"
#include "editor/renderer/xr/EditorXrTrackingRoot.h"

#if __has_include("Horo/Runtime/Scene/RuntimeScene.h") || __has_include("Horo/Runtime/Scene/RuntimeSceneDefinition.h") ||                  \
                                                                        __has_include("Horo/Gameplay/SerializedComponent.h")
#error "The XR Scene ports expose live Scene, definition, or gameplay payload headers."
#endif

namespace Horo::Gameplay {
    struct SerializedComponent;
}

namespace Horo::Runtime {
    class RuntimeScene;
}

namespace {
    template <typename T>
    concept CompleteType = requires { sizeof(T); };

    static_assert(!CompleteType<Horo::Runtime::RuntimeScene>);
    static_assert(!CompleteType<Horo::Runtime::RuntimeSceneView>);
    static_assert(!CompleteType<Horo::Runtime::RuntimeSceneDefinition>);
    static_assert(!CompleteType<Horo::Gameplay::SerializedComponent>);
}  // namespace
