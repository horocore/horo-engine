#pragma once

/**
 * @file SaveMigrationCopy.h
 * @brief Worker-side preview and explicit copy-only upgrade of a verified local slot.
 */
#include "Horo/Runtime/Save/SaveMigration.h"
#include "Horo/Runtime/Save/SaveSlotLifecycle.h"

namespace Horo::Application {
    /** @brief Release-owned migration choice. Even reversible upgrades require copy consent. */
    enum class SaveUpgradePolicy : std::uint8_t {
        Reversible,
        OneWay
    };

    /** @brief Immutable configuration supplied by the owning host, never by the presentation request. */
    struct SaveUpgradeContext final {
        Runtime::SaveSlotLifecycle &slots;
        Runtime::SaveMigrationRegistrySnapshot registry;
        Runtime::SaveMigrationSupportDescriptor support;
        SaveUpgradePolicy policy;
        std::size_t importSource; /**< Host-approved local scope for the staged copy. */
        Runtime::SaveMigrationLimits limits{};
    };

    /** @brief Value-only presentation evidence. The source remains the recovery target. No transform crosses into UI code. */
    struct SaveUpgradeDetails final {
        Runtime::SaveNamespaceId scope;
        std::uint64_t bindingRevision{};
        std::uint64_t catalogRevision{};
        Runtime::SaveGameSlotId original;
        Runtime::SlotGenerationId generation;
        Runtime::ArchiveContentHash content;
        Runtime::SaveBaseSceneId requiredScene;
        Runtime::SaveGameSlotId destination;
        SaveUpgradePolicy policy{};
        std::size_t importSource{};
        std::uint64_t registryGeneration{};
        Sha256Digest registryIdentity;
        Sha256Digest route;
        std::uint64_t estimatedWork{};
        std::vector<Runtime::SaveMigrationId> steps;
        bool operator==(const SaveUpgradeDetails &) const = default;
    };

    /** @brief Immutable consent boundary. A changed destination requires a new preview. */
    class SaveUpgradePreview final {
    public:
        /** @brief Returns presentation values. @return Details borrowed until this preview is destroyed. */
        [[nodiscard]] const SaveUpgradeDetails &Details() const noexcept {
            return details_;
        }

    private:
        friend Result<SaveUpgradePreview> PreviewSaveUpgrade(const SaveUpgradeContext &, const Runtime::SaveSlotLifecycleTarget &,
                                                             Runtime::SaveGameSlotId, const CancellationToken &);

        explicit SaveUpgradePreview(SaveUpgradeDetails details) : details_(std::move(details)) {}

        SaveUpgradeDetails details_;
    };

    /** @brief Trusted product callback that serializes a detached migration for validated import.
     * @details Preserve the source slot and immutable product, project and world scope. Import issues
     * the final slot generation. Recompute canonical state, integrity and any required signature.
     */
    using SaveUpgradeWriter = std::function<Result<Runtime::ImmutableSaveArchive>(const Runtime::ValidatedSaveArchive &,
                                                                                  const Runtime::SaveMigrationCandidate &)>;

    /** @brief Verifies source and plans without invoking transforms or modifying any slots.
     * @param context Current lifecycle and independently selected product policy.
     * @param source Exact catalog and generation selection.
     * @param destination Different empty slot in the same profile.
     * @param cancellation Worker stop token.
     * @return Bound preview or typed admission error.
     */
    [[nodiscard]] Result<SaveUpgradePreview> PreviewSaveUpgrade(const SaveUpgradeContext &context,
                                                                const Runtime::SaveSlotLifecycleTarget &source,
                                                                Runtime::SaveGameSlotId destination,
                                                                const CancellationToken &cancellation = {});

    /** @brief Rebuilds the route from current trusted facts, migrates detached state and imports to an absent slot.
     * @param context Current host context, refreshed after any catalog or registry change.
     * @param preview Exact result shown to the user.
     * @param confirmed Explicit confirmation for this particular preview.
     * @param writer Trusted finalizer supplied by the product.
     * @param cancellation Worker stop token.
     * @return New publication or typed failure. Reconcile an unknown outcome before retrying.
     */
    [[nodiscard]] Result<Runtime::SaveSlotLifecycleResult> CommitSaveUpgrade(const SaveUpgradeContext &context,
                                                                             const SaveUpgradePreview &preview, bool confirmed,
                                                                             const SaveUpgradeWriter &writer,
                                                                             const CancellationToken &cancellation = {});
}  // namespace Horo::Application
