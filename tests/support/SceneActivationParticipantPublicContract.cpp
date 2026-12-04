#include "Horo/Runtime/Scene/SceneActivationParticipant.h"

#include <type_traits>

namespace Horo::Runtime {
    class RuntimeSceneService;
    class SceneCommandBuffer;
    class SceneStructuralParticipant;
}  // namespace Horo::Runtime

namespace {
    using namespace Horo::Runtime;

    template <typename T>
    concept CompleteType = requires { sizeof(T); };

    static_assert(std::has_virtual_destructor_v<SceneActivationParticipant>);
    static_assert(CompleteType<SceneInitialPlacement>);
    static_assert(!CompleteType<RuntimeScene>);
    static_assert(!CompleteType<RuntimeSceneDefinition>);
    static_assert(!CompleteType<RuntimeSceneService>);
    static_assert(!CompleteType<SceneCommandBuffer>);
    static_assert(!CompleteType<SceneStructuralParticipant>);
}  // namespace
