#pragma once

/** @file SceneRuntimeConversion.h
 * @brief Headless immutable authored-scene and prefab projection into runtime-owned definitions.
 */
#include "Horo/Runtime/Scene/RuntimeSceneDefinition.h"
#include "Horo/Scene/ScenePrefabProjection.h"
#include "Horo/Scene/TriggerVolumeBinding.h"

namespace Horo::SceneSource {
    /** @brief Coherent borrowed source publication and policy for one synchronous retained conversion.
     * @details The caller keeps every referenced value alive and immutable until conversion returns.
     * Conversion does not retain the context, copy snapshots or discover project services.
     */
    struct ScenePrefabResolutionContext final {
        const Prefab::PrefabSourceResolverSnapshot &resolver; /**< Exact current immutable source publication. */
        const Prefab::PrefabLimitProfile &limits;             /**< Captured bounded expansion and publication policy. */
        const Prefab::PrefabValueSchemaSnapshot *schemas{};   /**< Optional current immutable property schema. */
    };

    /** @brief Materialize source-free authored objects without filtering disabled components.
     * @param entry One resolved, synchronized placement.
     * @param context Current source publication and schema used to validate the retained expansion.
     * @param first First unissued authored object identity, reserved by the caller during publication.
     * @return Parent-first members with remapped body endpoints, or a failure without partial output.
     */
    [[nodiscard]] Result<std::vector<SceneObjectSnapshot>> MaterializePrefabMembers(const ScenePrefabInstanceProjection &entry,
                                                                                    const ScenePrefabResolutionContext &context,
                                                                                    SceneObjectId first);

    /**
     * @brief Converts retained prefab candidates only after validating authored and current source evidence.
     * @param document Coherent authored values captured by the calling host.
     * @param sceneId Stable containing scene identity.
     * @param revision Captured authored revision.
     * @param projection Retained candidates; stale, broken or mismatched placements reject the complete conversion.
     * @param context Current immutable resolver, bounded policy and schema; mismatched retained evidence rejects publication.
     * @param triggerBinding Explicit project authority required by enabled legacy triggers.
     * @return Complete immutable runtime definition or typed failure, without partial publication.
     * @details The owner must invalidate retained projections for intervening resource publications before conversion.
     */
    [[nodiscard]] Result<Runtime::RuntimeSceneDefinition> ConvertScenePrefabProjectionToRuntime(
        const SceneSourceView &document, Runtime::SceneDefinitionId sceneId, Runtime::SceneDefinitionRevision revision,
        const ScenePrefabProjection &projection, const ScenePrefabResolutionContext &context,
        const std::optional<TriggerVolumeConversionContext> &triggerBinding = {});

    /**
     * @brief Converts an ordinary source-free authored scene into one validated runtime definition.
     * @param document Coherent authored values; raw prefab placements are rejected by this overload.
     * @param sceneId Stable containing scene identity, never a process-local runtime handle.
     * @param revision Captured authored revision owned by the host/document.
     * @param triggerBinding Explicit project authority required by enabled legacy triggers.
     * @return Complete immutable definition or typed conversion/aggregate validation failure.
     */
    [[nodiscard]] Result<Runtime::RuntimeSceneDefinition> ConvertSceneSourceToRuntime(
        const SceneSourceView &document, Runtime::SceneDefinitionId sceneId, Runtime::SceneDefinitionRevision revision,
        const std::optional<TriggerVolumeConversionContext> &triggerBinding = {});

    /**
     * @brief Expands all static placements and publishes only one complete validated containing scene.
     * @param document Coherent authored objects and placements.
     * @param sceneId Stable logical scene identity.
     * @param revision Exact authored revision captured before conversion.
     * @param resolver Immutable source/resolver snapshot used for every placement.
     * @param schemas Explicit owned schema metadata borrowed synchronously; null preserves unavailable property intent.
     * @param limits Captured bounded prefab policy.
     * @param triggerBinding Explicit project authority required by enabled legacy triggers.
     * @return Complete runtime definition with no source prefab references, or typed failure; no partial scene escapes.
     * @details Component schema projection, collision-checked identity mapping and hierarchy expansion use the same
     * implementation as Editor previews. No lifecycle callback, provider discovery, source mutation or runtime activation occurs.
     */
    [[nodiscard]] Result<Runtime::RuntimeSceneDefinition> ConvertSceneSourceToRuntime(
        const SceneSourceView &document, Runtime::SceneDefinitionId sceneId, Runtime::SceneDefinitionRevision revision,
        const Prefab::PrefabSourceResolverSnapshot &resolver, const Prefab::PrefabLimitProfile &limits,
        const Prefab::PrefabValueSchemaSnapshot *schemas = nullptr,
        const std::optional<TriggerVolumeConversionContext> &triggerBinding = {});

    /** @brief Explicit synchronous preparation policy for cached Prefab value conversion; never retained by the cache. */
    struct ScenePrefabCachedConversionOptions final {
        CancellationToken cancellation;                               /**< Cooperative preparation fence. */
        const Prefab::PrefabValueSchemaSnapshot *schemas{};           /**< Borrowed immutable property schema for this conversion only. */
        std::optional<TriggerVolumeConversionContext> triggerBinding; /**< Owned project binding for this exact conversion. */
    };

    /**
     * @brief Converts actual cached expansion through the same all-or-nothing SceneSource transaction.
     * @param document Coherent authored objects and placement values, including current transforms and parents.
     * @param sceneId Stable logical scene identity. @param revision Exact containing document revision.
     * @param resolver Immutable source publication. @param limits Complete captured policy.
     * @param options Explicit synchronous schema, trigger binding and cooperative preparation policy.
     * @param cache Explicit owner-thread memoization authority.
     * @return Complete source-free runtime definition, or typed failure; no partial definition escapes.
     */
    [[nodiscard]] Result<Runtime::RuntimeSceneDefinition> ConvertSceneSourceToRuntime(
        const SceneSourceView &document, Runtime::SceneDefinitionId sceneId, Runtime::SceneDefinitionRevision revision,
        const Prefab::PrefabSourceResolverSnapshot &resolver, const Prefab::PrefabLimitProfile &limits, Prefab::PrefabExpansionCache &cache,
        const ScenePrefabCachedConversionOptions &options = {});
}  // namespace Horo::SceneSource
