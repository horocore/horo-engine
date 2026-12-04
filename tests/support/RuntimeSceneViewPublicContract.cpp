#include "Horo/Runtime/Scene/RuntimeSceneView.h"

#include <type_traits>

namespace Horo::Assets {
    class AssetPayloadCache;
}

namespace Horo::Runtime {
    class RuntimeSceneDefinition;
    class RuntimeSceneService;
    class SceneCommandBuffer;
}  // namespace Horo::Runtime

namespace {
    using namespace Horo::Runtime;

    template <typename T>
    concept CompleteType = requires { sizeof(T); };

    static_assert(std::is_copy_constructible_v<RuntimeSceneView>);
    static_assert(std::is_copy_constructible_v<RuntimeEntityView>);
    static_assert(CompleteType<RuntimeGroupAssetLease>);
    static_assert(!CompleteType<Horo::Assets::AssetPayloadCache>);
    static_assert(!CompleteType<RuntimeComponentSet>);
    static_assert(!CompleteType<RuntimeScene>);
    static_assert(!CompleteType<RuntimeSceneDefinition>);
    static_assert(!CompleteType<RuntimeSceneService>);
    static_assert(!CompleteType<SceneCommandBuffer>);
}  // namespace
