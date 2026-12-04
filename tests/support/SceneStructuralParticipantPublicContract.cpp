#include "Horo/Runtime/Scene/SceneStructuralParticipant.h"

#include <type_traits>

namespace Horo::Runtime {
    class RuntimeSceneService;
    class SceneActivationParticipant;
    class SceneCommandBuffer;
}  // namespace Horo::Runtime

namespace {
    using namespace Horo::Runtime;

    template <typename T>
    concept CompleteType = requires { sizeof(T); };

    static_assert(std::has_virtual_destructor_v<SceneStructuralParticipant>);
    static_assert(CompleteType<SceneStructuralHierarchyView>);
    static_assert(CompleteType<RuntimeEntityView>);
    static_assert(!CompleteType<RuntimeScene>);
    static_assert(!CompleteType<RuntimeSceneDefinition>);
    static_assert(!CompleteType<RuntimeSceneService>);
    static_assert(!CompleteType<SceneActivationParticipant>);
    static_assert(!CompleteType<SceneCommandBuffer>);
}  // namespace
