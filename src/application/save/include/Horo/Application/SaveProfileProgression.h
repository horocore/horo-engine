#pragma once

/** @file SaveProfileProgression.h
 * @brief Application-owned profile progress remains independent of world restoration. */

#include "Horo/Runtime/Save/SaveNamespace.h"
#include "Horo/Runtime/Save/SaveOperationSnapshot.h"

#include <optional>
#include <span>
#include <vector>

namespace Horo::Application {
    enum class ProfileCommitPolicy : std::uint8_t {
        Unspecified,
        Independent,
        WithStagedSave
    };
    enum class ProfileCaptureSource : std::uint8_t {
        Unavailable,
        WorldRestore,
        GameSession,
        PlatformRefresh
    };
    enum class ProfileFactKind : std::uint8_t {
        Unlock,
        PersonalBest,
        CachedAchievement,
        CachedStatistic
    };

    /** @brief Stable game-owned keys, sorted by identity. Boolean facts use zero or one. Cached facts are display only. */
    struct SaveProfileFact final {
        Runtime::SaveRecordId key;
        ProfileFactKind kind{};
        std::uint64_t value{};
        bool operator==(const SaveProfileFact &) const = default;
    };

    /** @brief Durable profile document. Revision zero represents an empty, uninitialized profile. */
    struct SaveProfileDocument final {
        Runtime::SaveNamespaceId scope;
        std::uint64_t revision{};
        std::optional<Runtime::SaveRecordId> settings;
        std::vector<SaveProfileFact> facts;
        bool operator==(const SaveProfileDocument &) const = default;
    };

    /** @brief A hidden generation held by the host. A load, import or downloaded artifact cannot stand in for a live save. */
    struct SaveProfileStage final {
        Runtime::SaveNamespaceAccessRequest binding;
        OperationId operation{};
        Runtime::SaveOperationKind kind{};
        Runtime::SaveGameSlotId slot;
        Runtime::SlotGenerationId generation;
    };

    /** @brief One typed patch captured by the trusted host. A missing settings reference retains the previous reference. */
    struct SaveProfileCapture final {
        Runtime::SaveNamespaceAccessRequest binding;
        ProfileCaptureSource source{};
        std::optional<Runtime::SaveRecordId> settings;
        std::span<const SaveProfileFact> changes;
    };

    /** @brief The application profile owner supplies durable storage and live state. No file or provider handle crosses this boundary. */
    class ISaveProfileOwner {
    public:
        virtual ~ISaveProfileOwner() = default;
        [[nodiscard]] virtual Runtime::SaveNamespaceBindingSnapshot Binding() const noexcept = 0;
        /** @brief Return a bounded, owned snapshot for this exact user binding. */
        [[nodiscard]] virtual Result<SaveProfileDocument> Read(const Runtime::SaveNamespaceAccessRequest &binding) = 0;
        /** @brief Borrowed until the next host call. Only a live platform refresh may update cached platform facts. */
        [[nodiscard]] virtual SaveProfileCapture Capture() const noexcept = 0;
        /** @brief Joint publication is optional. Reject unsupported policy before capture. */
        [[nodiscard]] virtual bool SupportsAtomicProfileAndSlot() const noexcept = 0;
        /** @brief Under one lease, recheck binding, prior revision and exact stage ownership, then publish all or nothing.
         * Unknown durability requires reconciliation before retry. Never forward profile facts to a platform service.
         */
        [[nodiscard]] virtual Result<Runtime::SaveOperationCommitOutcome> Publish(const Runtime::SaveNamespaceAccessRequest &binding,
                                                                                  std::uint64_t priorRevision,
                                                                                  const SaveProfileDocument &candidate,
                                                                                  const std::optional<SaveProfileStage> &stage) = 0;
    };

    /** @brief Pin the profile revision and optionally the exact hidden save generation. */
    struct SaveProfileRequest final {
        Runtime::SaveNamespaceAccessRequest binding;
        std::uint64_t expectedRevision{};
        ProfileCommitPolicy policy{};
        std::optional<SaveProfileStage> stage;
    };

    /** @brief Read under the exact client binding. Reject stale or malformed documents before exposing any facts. */
    [[nodiscard]] Result<SaveProfileDocument> ReadSaveProfile(ISaveProfileOwner &owner, Runtime::SaveNamespaceAccessRequest binding);
    /** @brief Merge a live capture under the selected policy. Local progress only advances. World restore never writes a profile. */
    [[nodiscard]] Result<Runtime::SaveOperationCommitOutcome> CommitSaveProfile(ISaveProfileOwner &owner, SaveProfileRequest request);
}  // namespace Horo::Application
