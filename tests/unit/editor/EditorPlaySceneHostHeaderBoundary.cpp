#include "EditorPlaySceneHost.h"

#include <type_traits>

namespace Horo::AI {
    class AiTaskScheduler;
    class QuerySchemaRegistry;
}  // namespace Horo::AI

namespace Horo::Gameplay {
    class BehaviorRuntime;
    class GameModuleHost;
    class LoadedGameModule;
}  // namespace Horo::Gameplay

namespace Horo::Runtime {
    class RuntimeScene;
    class SceneCommandBuffer;
}  // namespace Horo::Runtime

namespace {
    template <typename T>
    concept CompleteType = requires { sizeof(T); };

    static_assert(std::has_virtual_destructor_v<Horo::Editor::EditorPlaySceneHost>);
    static_assert(CompleteType<Horo::Editor::EditorPlayDecisionReloadRequest>);
    static_assert(CompleteType<Horo::Editor::EditorPlayDecisionReloadOutcome>);
    static_assert(CompleteType<Horo::AI::AiTaskSchedulerSettings>);
    static_assert(CompleteType<Horo::AI::QueryResultCacheLimits>);
    static_assert(!CompleteType<Horo::AI::AiTaskScheduler>);
    static_assert(!CompleteType<Horo::AI::QuerySchemaRegistry>);
    static_assert(CompleteType<Horo::Gameplay::BehaviorRuntimeServiceBindings>);
    static_assert(CompleteType<Horo::Gameplay::GameplayPersistenceDeclaration>);
    static_assert(CompleteType<Horo::Gameplay::GameplayQueryTests>);
    static_assert(!CompleteType<Horo::Editor::EditorPlaySaveSession>);
    static_assert(!CompleteType<Horo::Gameplay::BehaviorRuntime>);
    static_assert(!CompleteType<Horo::Gameplay::GameModuleHost>);
    static_assert(!CompleteType<Horo::Gameplay::LoadedGameModule>);
    static_assert(!CompleteType<Horo::Runtime::RuntimeScene>);
    static_assert(!CompleteType<Horo::Runtime::RuntimeSceneDefinition>);
    static_assert(!CompleteType<Horo::Runtime::RuntimeSceneService>);
    static_assert(!CompleteType<Horo::Runtime::SceneCommandBuffer>);
}  // namespace
