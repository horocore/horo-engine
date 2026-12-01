#pragma once

/** @file EditorPlaySceneComposition.h @brief Non-installed inputs for host-owned Scene composition. */

#include "Horo/Foundation/Result.h"
#include "Horo/Runtime/Scene/SceneIdentity.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string_view>

namespace Horo::Runtime {
    class RuntimeSceneDefinition;
}

namespace Horo::Editor {
    class EditorPlaySceneHost;

    /** @brief Divider for the reserved Play identities, never issued to a scene. */
    inline constexpr std::uint64_t EditorPlaySceneNamespace = 0x8000000000000000ULL;
    /** @brief First Play identity allocated by the workspace. */
    inline constexpr Runtime::SceneRuntimeId EditorFirstPlayScene{EditorPlaySceneNamespace + 1};
    /** @brief Divider for isolated Prefab authoring stages, never issued to a scene. */
    inline constexpr std::uint64_t EditorPrefabStageNamespace = 0x4000000000000000ULL;
    /** @brief First Prefab authoring stage identity. */
    inline constexpr Runtime::SceneRuntimeId EditorFirstPrefabStage{EditorPrefabStageNamespace + 1};
    /** @brief Final Prefab authoring stage identity before the Play range. */
    inline constexpr Runtime::SceneRuntimeId EditorLastPrefabStage{EditorPlaySceneNamespace - 1};

    /** @brief Actual application-owned peer lifecycle, independent of editor draft/publication policy. */
    enum class EditorScenePhysicsState : std::uint8_t {
        NoPhysics,
        Inactive,
        Active
    };

    /** @brief Owner-lane synchronous receipt borrowing immutable capture identity from its actual host.
     * @details The projectId view expires at host shutdown/destruction. Never retain it in a job, snapshot or callback.
     * Active is reported only after the real aggregate participant publishes; capture fields remain available
     * while inactive solely to compare preview/Play authorities. No native handles or mutable authority escape.
     */
    struct EditorSceneCollisionReceipt final {
        EditorScenePhysicsState state{EditorScenePhysicsState::NoPhysics};
        std::string_view projectId;
        std::uint64_t documentRevision{};
        std::uint64_t generation{};
        std::uint64_t fingerprint{};
    };

    /** @brief Application-injected observer; callable only synchronously while its preview host remains alive. */
    struct EditorPreviewCollisionReceiptSource final {
        std::function<std::optional<EditorSceneCollisionReceipt>()> read;
    };

    /** @brief Load-time factory whose owned result pins all native/assets through Scene retirement.
     * @details The requested identity belongs to the host's reserved Play namespace. The result is configured but not
     * started; Play owns asynchronous Scene startup/preparation and publishes no gameplay before readiness.
     */
    using EditorPlaySceneFactory =
        std::function<Result<std::unique_ptr<EditorPlaySceneHost>>(Runtime::SceneRuntimeId, const Runtime::RuntimeSceneDefinition &)>;

    /** @brief Application policy bound to an exact project by the workspace before asynchronous Play admission. */
    using EditorProjectPlaySceneFactory =
        std::function<Result<std::unique_ptr<EditorPlaySceneHost>>(const std::filesystem::path &, Runtime::SceneRuntimeId,
                                                                   const Runtime::RuntimeSceneDefinition &)>;

    /** @brief Separate application capability for isolated authoring stages; never grants Play or gameplay execution. */
    struct EditorProjectPrefabStageFactory final {
        EditorProjectPlaySceneFactory create;
    };
}  // namespace Horo::Editor
