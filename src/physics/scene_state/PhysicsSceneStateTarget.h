#pragma once
#include "../state/snapshot/CharacterStateSaveContract.h"
#include "Horo/Runtime/Save/SaveRestoreTransaction.h"
#include "PhysicsSceneStateRebind.h"
#include "projection/PhysicsSceneStateProjection.h"

namespace Horo::Physics::Detail {
    class PhysicsSceneHostAccess;
    class PreparedPhysicsSceneCapture;
    class PreparedPhysicsSceneRestore;

    /** @brief Host-approved content and paired solver digest, independent of the Character payload. */
    struct CharacterSceneContinuation final {
        std::span<const std::byte> bytes;
        Character::CharacterCheckpointHeaderV1 expected;
    };

    struct SceneStateStoragePolicy final {
        SceneStateProjectionLimits projection;
        std::uint32_t snapshotSlots{};
        std::size_t maximumRetainedBytes{};
    };

    /** @brief Exact actual candidate/lifecycle target. Only existing PhysicsSceneHostAccess can issue it.
     * Weak existing structural ownership prevents stale Scene-ID reuse or world access after retirement.
     * No public raw World, worker operation, fabricated owner identity or independent publication authority is exposed.
     */
    class PhysicsSceneStateTarget final {
        friend class PhysicsSceneHostAccess;
        friend class PreparedPhysicsSceneCapture;
        friend class PreparedPhysicsSceneRestore;

    public:
        /** @brief Copied actual Scene identity only; not readiness or a caller-issued World identity. */
        [[nodiscard]] Runtime::SceneRuntimeId Scene() const noexcept {
            return scene_;
        }

        /** @brief Probes only this exact published owner; busy/unticked/incomplete structural publication defers.
         * @return Actual joined completed-tick readiness; lifetime, lane, provider and coverage failures remain typed errors. */
        [[nodiscard]] Result<bool> CaptureReady() const;
        [[nodiscard]] Result<bool> JoinedCaptureReady() const;
        /** @brief Bind the unshifted authored Scene to the candidate's actual filter and origin evidence. */
        [[nodiscard]] Result<CharacterSaveProfile> CharacterProfile(const Runtime::RuntimeSceneView &) const;

        /** @brief Actual owner-derived finite limits/profile, followed by SAME canonical pure decode. Never worker-callable. */
        [[nodiscard]] Result<std::unique_ptr<StateDetail::RestartInput>> DecodeInput(std::span<const std::byte>,
                                                                                     std::size_t maximumWireBytes,
                                                                                     std::size_t maximumRetainedBytes) const;
        [[nodiscard]] Result<std::shared_ptr<PreparedPhysicsSceneCapture>> PrepareCapture(const Runtime::PersistentEntityIdentityMap &,
                                                                                          const SceneStateStoragePolicy &,
                                                                                          const Sha256Digest &authenticatedContent,
                                                                                          std::shared_ptr<const void> contentLease) const;
        /** @brief Decode the solver record for a pending scene with authored controllers, before any native change. */
        [[nodiscard]] Result<std::unique_ptr<StateDetail::RestartInput>> DecodeJoinedInput(std::span<const std::byte>,
                                                                                           std::size_t maximumWireBytes,
                                                                                           std::size_t maximumRetainedBytes) const;

        /** @brief Reserve a paired capture for a populated authored controller roster. Physics-only capture stays unavailable. */
        [[nodiscard]] Result<std::shared_ptr<PreparedPhysicsSceneCapture>> PrepareJoinedCapture(
            const Runtime::PersistentEntityIdentityMap &, const SceneStateStoragePolicy &, const Sha256Digest &authenticatedContent,
            std::shared_ptr<const void> contentLease) const;
        [[nodiscard]] Result<std::shared_ptr<PreparedPhysicsSceneRestore>> PrepareRestore(
            std::unique_ptr<StateDetail::RestartInput>, const Runtime::PersistentEntityIdentityMap &, const SceneStateStoragePolicy &,
            const Sha256Digest &authenticatedContent, std::shared_ptr<const void> contentLease, const CancellationToken &) const;

        /** @brief Restore both private owners from an authenticated paired checkpoint or reject the pending Scene. */
        [[nodiscard]] Result<std::shared_ptr<PreparedPhysicsSceneRestore>> PrepareJoinedRestore(
            std::unique_ptr<StateDetail::RestartInput>, const CharacterSceneContinuation &, const Runtime::PersistentEntityIdentityMap &,
            const SceneStateStoragePolicy &, const Sha256Digest &authenticatedContent, std::shared_ptr<const void> contentLease,
            const CancellationToken &) const;

    private:
        PhysicsSceneStateTarget(PhysicsSceneActivationCandidate &, std::shared_ptr<PhysicsStructuralState>, bool published) noexcept;
        [[nodiscard]] Result<std::shared_ptr<PhysicsStructuralState>> Validate() const;
        [[nodiscard]] Result<void> ValidateCharacterPeer() const;
        [[nodiscard]] Result<std::shared_ptr<PhysicsStructuralState>> CoveredOwner(bool published) const;
        [[nodiscard]] Result<std::shared_ptr<PhysicsStructuralState>> JoinedOwner(bool published) const;
        [[nodiscard]] Result<void> InstallControllers(const PhysicsStructuralState &, const PhysicsSceneStateProjection &,
                                                      const CanonicalRestartBindings &, const CharacterSceneContinuation &) const;
        [[nodiscard]] Result<void> CheckJoinedPublication() const;
        [[nodiscard]] Result<std::shared_ptr<PreparedPhysicsSceneCapture>> ConfigureCapture(const PhysicsStructuralState &,
                                                                                            const Runtime::PersistentEntityIdentityMap &,
                                                                                            const SceneStateStoragePolicy &,
                                                                                            const Sha256Digest &,
                                                                                            std::shared_ptr<const void>) const;
        [[nodiscard]] Result<std::shared_ptr<PreparedPhysicsSceneRestore>> StageRestore(
            std::unique_ptr<StateDetail::RestartInput>, const Runtime::PersistentEntityIdentityMap &, const SceneStateStoragePolicy &,
            const Sha256Digest &, std::shared_ptr<const void>, const CancellationToken &, const CharacterSceneContinuation *) const;
        void InstallBindings(PhysicsStructuralState &, PhysicsSceneStateRebind &) noexcept;
        [[nodiscard]] Result<void> RefreshEmptyCharacter() const;
        [[nodiscard]] Result<void> PreflightPendingContinuation() const;
        PhysicsSceneActivationCandidate *candidate_{};
        std::weak_ptr<PhysicsStructuralState> state_;
        std::thread::id ownerThread_{std::this_thread::get_id()};
        Runtime::SceneRuntimeId scene_;
        std::uint64_t revision_{};
        bool published_{};
    };

    /** @brief Cold exact configuration; Capture uses only canonical preallocated slots and same-owner current fences. */
    class PreparedPhysicsSceneCapture final {
        friend class PhysicsSceneStateTarget;

    public:
        [[nodiscard]] Result<PhysicsStateSnapshotLease> Capture() const;
        /** @brief Project live Scene controller identities and their support from this exact installed solver configuration. */
        [[nodiscard]] Result<CharacterSaveCut> CaptureJoined(const Runtime::RuntimeSaveCaptureProvenance &,
                                                             const CharacterSaveProfile &) const;
        [[nodiscard]] std::size_t RetainedPayloadBytes() const noexcept;

    private:
        explicit PreparedPhysicsSceneCapture(PhysicsSceneStateTarget target) : target_(std::move(target)) {}

        [[nodiscard]] Result<void> Initialize(const PhysicsStructuralState &, const Runtime::PersistentEntityIdentityMap &,
                                              const SceneStateStoragePolicy &, const Sha256Digest &, std::shared_ptr<const void>);
        PhysicsSceneStateTarget target_;
        std::unique_ptr<PhysicsSceneStateProjection> projection_;
        std::weak_ptr<PhysicsWorldSnapshotState> configuration_;
        std::size_t configurationBytes_{};
    };

    /** @brief Retained actual pending Scene final check. StagedRestoreTransaction invokes this at its LAST fallible point.
     * Actual Scene aggregate alone publishes the prepared candidate after canonical BeginCommit; this hook cannot publish a World.
     */
    class PreparedPhysicsSceneRestore final : public Runtime::IStagedRestoreFinalPublicationCheck {
        friend class PhysicsSceneStateTarget;

    public:
        [[nodiscard]] Result<void> ValidateAndArm() override;
        [[nodiscard]] Result<void> CheckPrepared() const;
        [[nodiscard]] std::size_t RetainedPayloadBytes() const noexcept;

    private:
        explicit PreparedPhysicsSceneRestore(PhysicsSceneStateTarget target) : target_(std::move(target)) {}

        [[nodiscard]] Result<void> Initialize(PhysicsStructuralState &, const Runtime::PersistentEntityIdentityMap &,
                                              const SceneStateStoragePolicy &, const Sha256Digest &, std::shared_ptr<const void>,
                                              const CharacterSceneContinuation *);
        [[nodiscard]] Result<std::size_t> PrepareTables(const PhysicsStructuralState &, const SceneStateStoragePolicy &);
        [[nodiscard]] Result<void> Reconstruct(PhysicsStructuralState &, PhysicsStateCaptureConfiguration,
                                               const CharacterSceneContinuation *);
        PhysicsSceneStateTarget target_;
        std::unique_ptr<StateDetail::RestartInput> input_;
        std::unique_ptr<PhysicsSceneStateRebind> stagingTables_;
        std::unique_ptr<PhysicsSceneStateProjection> projection_;
        std::weak_ptr<PhysicsWorldSnapshotState> configuration_;
        CancellationToken cancellation_;
        std::uint64_t publicationRevision_{};
        std::size_t configurationBytes_{};
        bool joined_{};
    };
}  // namespace Horo::Physics::Detail
