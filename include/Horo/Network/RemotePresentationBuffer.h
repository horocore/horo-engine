#pragma once

/**
 * @file RemotePresentationBuffer.h
 * @brief Bounded, presentation-only jitter buffer for one simulated replica.
 */

#include "Horo/Math/SceneMath.h"
#include "Horo/Network/NetworkTickAlignment.h"
#include "Horo/Network/ReplicationRoles.h"
#include "Horo/Runtime/Scene/SceneIdentity.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace Horo::Network {
    /** @brief Hard storage ceiling per replica, including both interpolation endpoints. */
    inline constexpr std::size_t MaximumRemotePoseSamples = 32;

    /** @brief Owner-issued identity of the committed replica and its independent clock mapping. */
    struct RemotePresentationScope final {
        ReplicationRoleBinding role;        /**< Exact SimulatedClient grant, including object and role generations. */
        Runtime::SceneRuntimeId scene;      /**< Receiving runtime Scene occurrence. */
        ConnectionHandle connection;        /**< Admitted authority connection. */
        NetworkOperationGeneration session; /**< Alignment session, distinct from the role's replication session. */
        std::uint64_t clockEpoch{};         /**< Mapping epoch, replaced on pause or suspension. */

        bool operator==(const RemotePresentationScope &) const noexcept = default;
    };

    /** @brief Limits in negotiated server fixed ticks. No wall time or frame rate enters the buffer. */
    struct RemotePresentationPolicy final {
        std::size_t capacity{};                    /**< Two through MaximumRemotePoseSamples. */
        std::uint32_t delayTicks{};                /**< Intentional presentation delay behind the mapped server tick. */
        std::uint32_t maximumGapTicks{};           /**< Largest positive endpoint separation suitable for motion inference. */
        std::uint32_t maximumExtrapolationTicks{}; /**< Zero disables extrapolation. Hold at the horizon after loss. */
    };

    /** @brief Detached replica-local presentation values with no component, velocity or restore authority. */
    struct RemotePose final {
        Math::Vec3 translation;
        Math::Quaternion rotation;
    };

    /** @brief Complete local pose projected by the host after successful authoritative replica apply. */
    struct RemotePoseSample final {
        std::uint64_t simulationTick{};      /**< Positive ReplicationDecodedState::SimulationTick(). */
        std::uint64_t publicationRevision{}; /**< Positive ReplicationDecodedState::PublicationRevision(). */
        RemotePose pose;
        bool discontinuity{}; /**< Teleport or reference-frame replacement, never blend across this cut. */
    };

    /** @brief Per-receipt evidence. Eviction, same-tick correction and a discontinuity all accept the new sample. */
    enum class RemoteSampleAdmission : std::uint8_t {
        Accepted,
        EvictedOldest,
        Corrected,
        Reset,
        Invalid,
        Stale,
        Closed
    };

    /** @brief Explicit presentation decisions. Empty, BeforeHistory and Unavailable return no pose. */
    enum class RemotePresentationMode : std::uint8_t {
        Unavailable,
        Empty,
        BeforeHistory,
        Exact,
        Interpolated,
        Gap,          /**< Hold the older endpoint until the distant successor tick. */
        Extrapolated, /**< Translation only, with the newest observed orientation. */
        Held          /**< Underrun without usable velocity, beyond the horizon or outside the representable range. */
    };

    /** @brief Immutable-by-copy visual result and evidence for this frame. */
    struct RemotePresentationFrame final {
        RemotePresentationMode mode{};
        std::optional<RemotePose> pose;
    };

    /**
     * @brief Owner-lane fixed-capacity history for one remote object. No simulation writes or replay.
     *
     * Feed only successful committed replica updates, in ReplicationInboundApply publication order.
     * This copy-only projection retains no Scene views, codec leases or rollback history. Serialize all
     * calls on the client owner lane and pass only returned frames to presentation consumers. Retire
     * before replacing any scope identity, including a change to autonomous ownership.
     */
    class RemotePresentationBuffer final {
    public:
        /**
         * @brief Pins one valid SimulatedClient role and clock scope.
         * @param scope Exact receiving world, session, object and clock identities.
         * @param policy Finite retained count and fixed-tick limits.
         * @return Prepared buffer or a typed role or timing configuration failure.
         */
        [[nodiscard]] static Result<RemotePresentationBuffer> Create(const RemotePresentationScope &scope, RemotePresentationPolicy policy);

        /**
         * @brief Copies a newer publication, replacing the latest sample for a same-tick correction.
         * @param scope Original committed sample scope, never relabelled after transfer or reconnect.
         * @param sample Finite committed replica pose, with a nonzero rotation.
         * @return Admission outcome. Stale, invalid and closed receipts leave the history unchanged.
         */
        [[nodiscard]] RemoteSampleAdmission Observe(const RemotePresentationScope &scope, const RemotePoseSample &sample);

        /**
         * @brief Reads the delayed server timeline without advancing clocks or changing any sample.
         * @param scope Current published owner scope.
         * @param clock Current tracking or holdover snapshot from NetworkTickAlignment.
         * @param fraction Fraction through the mapped tick in [0,1).
         * @return Detached presentation decision. No pose is available before the first retained tick.
         */
        [[nodiscard]] RemotePresentationFrame Present(const RemotePresentationScope &scope, const NetworkTickAlignmentSnapshot &clock,
                                                      float fraction = 0.0F) const noexcept;

        /** @brief Permanently invalidates all samples and future receipts. Idempotent. */
        void Shutdown() noexcept;

    private:
        RemotePresentationBuffer(const RemotePresentationScope &scope, RemotePresentationPolicy policy) noexcept;
        [[nodiscard]] const RemotePoseSample &At(std::size_t offset) const noexcept;
        [[nodiscard]] RemotePresentationFrame AfterLatest(std::uint64_t tick, float fraction) const noexcept;

        RemotePresentationScope scope_;
        RemotePresentationPolicy policy_;
        std::array<RemotePoseSample, MaximumRemotePoseSamples> samples_{};
        std::size_t first_{};
        std::size_t count_{};
        bool closed_{};
    };
}  // namespace Horo::Network
