#pragma once

/** @file EditorPrefabStage.h @brief Non-installed preview capability for an isolated prefab authoring stage. */
#include "Horo/Foundation/Result.h"
#include "Horo/Runtime/Scene/SceneIdentity.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>

namespace Horo::Runtime {
    class RuntimeSceneDefinition;
    class RuntimeSceneView;
}  // namespace Horo::Runtime

namespace Horo::Editor {
    /** @brief Owns one prepared authoring stage and retires it on destruction.
     * @details All calls and destruction occur on the creating owner lane.
     */
    class EditorPrefabStage {
    public:
        virtual ~EditorPrefabStage() = default;

        /** @brief Advances bounded preparation and returns any terminal failure. */
        [[nodiscard]] virtual Result<void> Advance() = 0;
        /** @brief Borrows the current scene after complete activation. */
        [[nodiscard]] virtual std::optional<Runtime::RuntimeSceneView> View() const noexcept = 0;
    };

    /** @brief Begins preparation of a complete authored definition with the bound project's assets. */
    using EditorPrefabStageFactory =
        std::function<Result<std::unique_ptr<EditorPrefabStage>>(Runtime::SceneRuntimeId, const Runtime::RuntimeSceneDefinition &)>;

    /** @brief Application-injected authoring capability scoped to the requested project. */
    struct EditorProjectPrefabStageFactory final {
        std::function<Result<std::unique_ptr<EditorPrefabStage>>(const std::filesystem::path &, Runtime::SceneRuntimeId,
                                                                 const Runtime::RuntimeSceneDefinition &)>
            create;
    };
}  // namespace Horo::Editor
