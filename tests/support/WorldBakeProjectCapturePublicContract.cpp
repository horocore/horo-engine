#include "Horo/Application/WorldBakeProjectCapture.h"

#include <type_traits>

#if __has_include("Horo/Application/WorldBakeApplication.h") ||                                                                            \
                  __has_include("Horo/Scene/SceneRuntimeConversion.h") || __has_include("Horo/Runtime/Scene/RuntimeSceneCellPayload.h")
#error The World Bake project capture must build independently of the bake service, Scene cell payloads and Scene conversion.
#endif

namespace Horo::Assets {
    class AssetRegistry;
}

namespace {
    template <typename T>
    concept CompleteType = requires { sizeof(T); };

    static_assert(!CompleteType<Horo::Assets::AssetRegistry>);
}  // namespace

static_assert(std::is_aggregate_v<Horo::Application::WorldBakeProjectCapture>);
static_assert(std::is_copy_constructible_v<Horo::Application::WorldBakeProjectCapture>);
static_assert(std::is_same_v<decltype(Horo::Application::WorldBakeDependencySource::target), Horo::AssetCookTargetId>);
