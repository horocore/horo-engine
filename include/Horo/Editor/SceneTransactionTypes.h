#pragma once

/** @file SceneTransactionTypes.h @brief Detached inputs, results, and validation for authored scene edits. */

#include "Horo/Assets/AssetId.h"
#include "Horo/Foundation/CancellationToken.h"
#include "Horo/Foundation/Result.h"
#include "Horo/Foundation/Sha256.h"
#include "Horo/Scene/SceneSourceModel.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace Horo::Editor {
    /** @brief Closed zero-mutation transaction rejection vocabulary. */
    enum class SceneTransactionFailure : std::uint8_t {
        Closed,
        WrongThread,
        Stale,
        Unauthorized,
        Cancelled,
        Invalid,
        Capacity
    };
    /** @brief Return the stable descriptor for a rejected transaction. @param reason Closed cause. @return Descriptor. */
    [[nodiscard]] const ErrorCodeDescriptor &SceneTransactionError(SceneTransactionFailure reason) noexcept;

    /** @brief Host-issued document opening identity; never inferred from an address or a generated object. */
    struct SceneTransactionSession final {
        Assets::AssetId owner;
        std::uint64_t generation{};
        [[nodiscard]] bool operator==(const SceneTransactionSession &) const noexcept = default;
    };

    /** @brief Exact immutable authored state and generation ownership captured from one canonical Scene document. */
    struct SceneTransactionSnapshot final {
        SceneTransactionSession session;
        std::uint64_t revision{};
        std::uint64_t state{};
        bool dirty{};
        std::vector<SceneSource::SceneObjectSnapshot> objects;
        std::vector<SceneSource::ScenePrefabInstance> prefabInstances;
        std::vector<SceneSource::SceneChildReference> childScenes{};
    };

    /** @brief Explicit owner-phase permission and revision fence; default admission is denied. */
    struct SceneTransactionContext final {
        SceneTransactionSession session;
        std::uint64_t revision{};
        std::uint64_t state{};
        bool canEdit{};
        CancellationToken cancellation;
    };

    /** @brief Explicit target fragment reservation; generated edits must cover actual new, staged and retired values. */
    struct SceneObjectResourceBudget final {
        std::uint64_t residentBytes{};
        std::uint64_t preparationBytes{};
        std::uint64_t retirementBytes{};
    };

    /** @brief One exact create/update/remove; absence of desired removes, while zero prior content requires a free ID.
     * @details Update/removal must match both canonical content and complete ownership. An empty expected owner
     * matches only hand-authored content; it never authorizes deleting an arbitrary generated object.
     */
    struct SceneObjectReplacement final {
        SceneSource::SceneObjectId object;
        Sha256Digest priorContent{};
        std::optional<SceneSource::SceneGeneratedOwnership> expectedOwnership;
        std::optional<SceneSource::SceneObjectSnapshot> desired;
        SceneObjectResourceBudget resources;
    };

    /** @brief Finite per-transaction limits, bounded further by the existing Scene semantic-history ceiling. */
    struct SceneTransactionLimits final {
        std::size_t maximumChanges{1024};
        std::size_t maximumPreparedBytes{32 * 1024 * 1024};
        std::size_t maximumSnapshotObjects{16'384};
    };

    /** @brief One coherent Scene/history publication; false means an idempotent zero-mutation request. */
    struct SceneTransactionResult final {
        std::uint64_t revision{};
        std::uint64_t state{};
        bool committed{};
    };

    /** @brief Impact derived from the effective, validated edits before approval. */
    struct SceneReplacementImpact final {
        std::size_t createdObjects{};
        std::size_t updatedObjects{};
        std::size_t removedObjects{};
        bool changesWorldTransforms{}; /**< At least one existing object moves or changes parent. */
        bool changesCameras{};         /**< Adds, removes or changes an authored camera component. */
    };

    /** @brief Hard canonical object fingerprint allocation ceiling; transaction-wide budgets cannot raise it. */
    inline constexpr std::size_t MaximumSceneObjectFingerprintBytes = 16U * 1024U * 1024U;

    /** @brief Fingerprint canonical authored object content, excluding its separate inert ownership annotation.
     * @param object Complete typed authored value.
     * @param maximumBytes Positive canonical preparation ceiling, no greater than MaximumSceneObjectFingerprintBytes.
     * @return Stable content digest or original Scene codec failure.
     */
    [[nodiscard]] Result<Sha256Digest> FingerprintSceneObjectContent(const SceneSource::SceneObjectSnapshot &object,
                                                                     std::size_t maximumBytes);
}  // namespace Horo::Editor
