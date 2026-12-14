#pragma once

/**
 * @file CloudSaveMutationJournal.h
 * @brief Immutable intent records owned by the application Save coordinator.
 */

#include "Horo/Foundation/ImmutableFileStorage.h"
#include "Horo/PlatformServices/PlatformCloudObjects.h"
#include "Horo/Runtime/Save/SaveCloudRevisionMetadata.h"

#include <memory>
#include <optional>
#include <string>

namespace Horo::Application {
    class CloudSaveTransport;
    class CloudSaveMutationJournal;

    /** @brief Evidence for one exact finalized archive owned by local Save. */
    struct CloudSaveUploadEvidence final {
        PlatformServices::CloudBlobDigest digest;
        std::uint64_t size{};
        [[nodiscard]] bool operator==(const CloudSaveUploadEvidence &) const noexcept = default;
    };

    /** @brief Durable facts for one exact upload or deletion. No live provider handle is serialized. */
    struct CloudSaveMutationIntent final {
        Runtime::SaveCloudMutationId mutation;
        Runtime::SaveGameSlotId slot;
        Runtime::SlotGenerationId generation;
        std::optional<Runtime::SlotGenerationId> parent;
        Runtime::ArchiveContentHash archive;
        std::optional<CloudSaveUploadEvidence> upload;                    /**< Empty for deletion. */
        std::optional<PlatformServices::ProviderObjectRevision> revision; /**< Empty only for conditional creation. */
        [[nodiscard]] bool operator==(const CloudSaveMutationIntent &) const noexcept = default;
    };

    /** @brief Proof that the journal has persisted and validated this exact mutation intent. */
    class CloudSaveDurableMutation final {
    public:
        /** @brief Returns generation and CAS evidence for owner-side reconciliation. @return Borrowed immutable intent. */
        [[nodiscard]] const CloudSaveMutationIntent &Intent() const noexcept {
            return intent_;
        }

    private:
        friend class CloudSaveMutationJournal;
        friend class CloudSaveTransport;
        CloudSaveDurableMutation(CloudSaveMutationIntent intent, Sha256Digest partition, PlatformServices::CloudSaveObjectKey key,
                                 std::uint64_t bindingRevision, PlatformServices::PlatformSubjectHandle subject);
        CloudSaveMutationIntent intent_;
        Sha256Digest partition_;
        PlatformServices::CloudSaveObjectKey key_;
        PlatformServices::PlatformSubjectHandle subject_; /**< Never persisted; re-open intent for a new session. */
        std::uint64_t bindingRevision_; /**< In-memory authority only; the persisted mutation remains portable across binds. */
    };

    /** @brief Persists immutable coordinator intent entries below a host-granted durable Save root.
     * @details Store and Load perform blocking storage operations. The coordinator schedules them on its storage lane.
     */
    class CloudSaveMutationJournal final {
    public:
        /** @brief Binds storage to the transport's exact local and remote scope.
         * @param storage Dedicated durable Save storage, retained through journal operations.
         * @param transport The immutable authenticated transport binding, which must outlive this journal.
         * @return A journal, or typed invalid configuration.
         */
        [[nodiscard]] static Result<CloudSaveMutationJournal> Bind(std::shared_ptr<const ImmutableFileStorage> storage,
                                                                   CloudSaveTransport &transport);

        /** @brief Checks the local binding before a coordinator obtains archive bytes.
         * @param access Exact selected local namespace and revision. @return True for this journal's bound profile.
         */
        [[nodiscard]] bool MatchesAccess(const Runtime::SaveNamespaceAccessRequest &access) const noexcept;

        /** @brief Reads the live authenticated binding's write ceiling before preparing a local archive. */
        [[nodiscard]] Result<std::uint64_t> UploadByteLimit() const;

        /** @brief Durably publishes a complete immutable intent or verifies an identical replay.
         * @param intent Exact local generation, mutation identity, payload evidence and remote revision condition.
         * @param cancellation Cooperative storage stop token.
         * @return Dispatch proof only on durable success. A changed intent cannot reuse an existing ID.
         */
        [[nodiscard]] Result<CloudSaveDurableMutation> Store(CloudSaveMutationIntent intent,
                                                             const CancellationToken &cancellation = {}) const;

        /** @brief Reloads one exact local mutation without contacting a provider.
         * @param mutation ID discovered by the coordinator's durable pending-work index.
         * @param cancellation Cooperative storage stop token.
         * @return Validated dispatch proof, empty for an absent record, or typed corruption/authority/I/O failure.
         */
        [[nodiscard]] Result<std::optional<CloudSaveDurableMutation>> Load(Runtime::SaveCloudMutationId mutation,
                                                                           const CancellationToken &cancellation = {}) const;

    private:
        friend class CloudSaveReplayQueue;
        /** @brief Records an intent without issuing live provider authority while disconnected. */
        [[nodiscard]] Result<CloudSaveDurableMutation> Persist(CloudSaveMutationIntent intent, const CancellationToken &cancellation) const;
        CloudSaveMutationJournal(std::shared_ptr<const ImmutableFileStorage> storage, const CloudSaveTransport &transport);
        /** @brief Resolves a mutation's private local entry name inside this journal's exact scope. */
        [[nodiscard]] std::string EntryName(Runtime::SaveCloudMutationId mutation) const;
        std::shared_ptr<const ImmutableFileStorage> storage_;
        const CloudSaveTransport *transport_;
    };
}  // namespace Horo::Application
