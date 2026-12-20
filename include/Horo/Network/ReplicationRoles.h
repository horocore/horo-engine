#pragma once

/**
 * @file ReplicationRoles.h
 * @brief Session-pinned replication roles, routing conditions, and safe-point ownership changes.
 */

#include "Horo/Network/NetworkObjectIdentity.h"
#include "Horo/Network/ReplicationDescriptor.h"

#include <compare>
#include <cstdint>
#include <optional>
#include <thread>

namespace Horo::Network {
    struct NetworkSessionGenerationTag;
    struct NetworkPeerIdentityTag;
    struct ReplicationRoleRevisionTag;

    /** @brief Non-zero active network-session generation. */
    using NetworkSessionGeneration = ReplicationIdentity<NetworkSessionGenerationTag, std::uint64_t>;
    /** @brief Non-zero peer identity scoped by an active session generation. */
    using NetworkPeerId = ReplicationIdentity<NetworkPeerIdentityTag, std::uint64_t>;
    /** @brief Monotonic publication revision of one object role binding. */
    using ReplicationRoleRevision = ReplicationIdentity<ReplicationRoleRevisionTag, std::uint64_t>;

    /** @brief Authority-issued ownership fact for the exact initial object occurrence. */
    struct ReplicationInitialOwnership final {
        NetworkObjectId object;
        ReplicationRoleRevision revision;
        std::optional<NetworkPeerId> autonomousOwner;

        auto operator<=>(const ReplicationInitialOwnership &) const noexcept = default;
    };

    /** @brief Explicit world role; process locality and presentation ownership never imply authority. */
    enum class ReplicationExecutionRole : std::uint8_t {
        Standalone,
        AuthorityServer,
        AutonomousClient,
        SimulatedClient,
        Count,
    };

    /** @brief Record phase used by InitialOnly visibility evaluation. */
    enum class ReplicationRecordKind : std::uint8_t {
        Spawn,
        Update,
        Count,
    };

    /** @brief Immutable session/object/schema-pinned role and autonomous-owner evidence. */
    struct ReplicationRoleBinding final {
        ReplicationRoleRevision revision;             /**< Exact role publication revision. */
        NetworkSessionGeneration session;             /**< Exact active session generation. */
        NetworkObjectId object;                       /**< Exact authority-epoch-scoped object occurrence. */
        ReplicationSchemaId schema;                   /**< Exact stable payload schema identity. */
        ReplicationSchemaVersion schemaVersion;       /**< Exact negotiated payload schema version. */
        ReplicationExecutionRole role{};              /**< Explicit local world role. */
        std::optional<NetworkPeerId> localPeer;       /**< Client peer represented by this binding, if any. */
        std::optional<NetworkPeerId> autonomousOwner; /**< Current autonomous owner, if granted. */

        /** @brief Validates role, peer, session, object, and schema invariants. @return Whether the binding is coherent. */
        [[nodiscard]] bool IsValid() const noexcept;
        /** @brief Checks whether the world can host this binding, including non-owned objects in an autonomous world.
         * @param world Published world execution role.
         * @return True only for a valid compatible object role. */
        [[nodiscard]] bool IsValidFor(ReplicationExecutionRole world) const noexcept;

        /** @brief Derives a client projection from this authority publication without changing the owner or revision.
         * @param recipient Exact peer in this world session.
         * @return Recipient binding for field routing and presentation, or a typed invalid-context failure. */
        [[nodiscard]] Result<ReplicationRoleBinding> ProjectRecipient(NetworkPeerId recipient) const;

        [[nodiscard]] auto operator<=>(const ReplicationRoleBinding &) const noexcept = default;
    };

    /** @brief One complete next role/ownership publication staged for an owner safe point. */
    struct ReplicationRoleTransition final {
        ReplicationRoleRevision expectedRevision; /**< Exact current revision the command was based on. */
        ReplicationRoleBinding next;              /**< Complete next immutable binding. */
    };

    /** @brief One owner-computed bounded decision for an exact registered custom condition. */
    struct ReplicationCustomConditionEvidence final {
        ReplicationConditionId condition; /**< Exact descriptor policy identity. */
        bool visible{};                   /**< Owner-computed visibility decision. */
    };

    /**
     * @brief Evaluates one declared field visibility condition for a pinned recipient binding.
     * @param field Stable schema-owned field descriptor.
     * @param recipient Exact client role and ownership evidence for one session/object/schema version.
     * @param record Spawn or update record being projected.
     * @param customEvidence Exact custom-policy result; absent for built-in conditions.
     * @return Visibility decision or typed malformed-context failure.
     */
    [[nodiscard]] Result<bool> EvaluateReplicationCondition(
        const ReplicationFieldDescriptor &field, const ReplicationRoleBinding &recipient, ReplicationRecordKind record,
        std::optional<ReplicationCustomConditionEvidence> customEvidence = std::nullopt);

    /**
     * @brief Authorizes canonical field origination without treating client ownership as server authority.
     * @param field Stable schema-owned field descriptor.
     * @param writer Exact pinned world role attempting to originate canonical state.
     * @return Success only for an authority-server binding, otherwise a typed denial or malformed-context failure.
     */
    [[nodiscard]] Result<void> AuthorizeReplicationFieldWrite(const ReplicationFieldDescriptor &field,
                                                              const ReplicationRoleBinding &writer);

    /** @brief Owner-thread stage/commit boundary for one bounded role and ownership binding. */
    class ReplicationRoleState final {
    public:
        /**
         * @brief Creates active state owned by the calling thread.
         * @param initial Complete initial binding.
         * @return Active state or typed malformed-context failure.
         */
        [[nodiscard]] static Result<ReplicationRoleState> Create(const ReplicationRoleBinding &initial);

        ReplicationRoleState(const ReplicationRoleState &) = delete;
        ReplicationRoleState &operator=(const ReplicationRoleState &) = delete;
        /** @brief Transfer publication and pending work, stopping the source. @param other Role being moved. */
        ReplicationRoleState(ReplicationRoleState &&other) noexcept;
        /** @brief Replace this publication and invalidate prior storage observations. Exhaustion stops both roles.
         * @param other Role being moved. Self-assignment leaves all evidence intact.
         * @return This role state.
         */
        ReplicationRoleState &operator=(ReplicationRoleState &&other) noexcept;

        /**
         * @brief Stages one complete transition without changing the published binding.
         * @param transition Expected-current and complete next binding.
         * @return Success or typed stale, pending, affinity, lifecycle, or malformed failure.
         */
        [[nodiscard]] Result<void> Stage(const ReplicationRoleTransition &transition);

        /**
         * @brief Publishes the exact staged revision at the runtime owner safe point.
         * @param revision Exact staged next revision.
         * @return Success or typed stale, affinity, or lifecycle failure.
         */
        [[nodiscard]] Result<void> CommitAtSafePoint(ReplicationRoleRevision revision);

        /**
         * @brief Tests exact committed evidence without copying or observing a staged transition.
         * @param binding Previously granted role, including its revision and object occurrence.
         * @return False on a foreign thread, after shutdown, or when the publication differs.
         */
        [[nodiscard]] bool IsCurrent(const ReplicationRoleBinding &binding) const noexcept {
            return std::this_thread::get_id() == ownerThread_ && !stopped_ && current_ == binding;
        }

        /** @brief Distinguish in-place replacement independently of the role's published revision.
         * @return Nonzero generation scoped to this object's lifetime, or zero off-owner or after shutdown.
         * @details Compare only with the same live owner. This local counter never crosses the wire.
         */
        [[nodiscard]] std::uint64_t StorageGeneration() const noexcept {
            return std::this_thread::get_id() == ownerThread_ && !stopped_ ? storageGeneration_ : 0;
        }

        /**
         * @brief Read the last published revision for retirement bookkeeping, even after shutdown.
         * @param expectedStorageGeneration Optional generation captured at registration to exclude in-place replacements.
         * @return Historical publication on the owner thread, or no value for a foreign thread or replaced role.
         * @details Excludes staged changes. Use Snapshot or IsCurrent for admission.
         */
        [[nodiscard]] std::optional<ReplicationRoleBinding> LastPublication(
            std::optional<std::uint64_t> expectedStorageGeneration = std::nullopt) const noexcept {
            if (std::this_thread::get_id() != ownerThread_ ||
                (expectedStorageGeneration && *expectedStorageGeneration != storageGeneration_))
                return std::nullopt;
            return current_;
        }

        /** @brief Returns an owned copy of the current binding on the owner thread. @return Current binding or typed failure. */
        [[nodiscard]] Result<ReplicationRoleBinding> Snapshot() const;

        /**
         * @brief Idempotently rejects later work and clears an uncommitted transition on the owner thread.
         * @return Success or typed affinity failure.
         */
        [[nodiscard]] Result<void> Shutdown();

    private:
        explicit ReplicationRoleState(const ReplicationRoleBinding &initial) noexcept;
        /** @brief Transfer the role without copying its storage generation. */
        void TakePublication(ReplicationRoleState &other) noexcept;

        std::thread::id ownerThread_;
        std::uint64_t storageGeneration_{1};
        ReplicationRoleBinding current_;
        std::optional<ReplicationRoleBinding> pending_;
        bool stopped_{};
    };
}  // namespace Horo::Network
