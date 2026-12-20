#pragma once

/**
 * @file LocalCorrectionPresentation.h
 * @brief Owner-lane visual offsets applied only to copies of corrected local poses.
 */

#include "Horo/Math/SceneMath.h"
#include "Horo/Network/NetworkLifecycle.h"
#include "Horo/Network/ReplicationRoles.h"
#include "Horo/Runtime/Scene/SceneIdentity.h"

namespace Horo::Network {
    /** @brief Exact autonomous replica and host activation, retired on change. */
    struct LocalPresentationScope final {
        ReplicationRoleBinding role;
        Runtime::SceneRuntimeId scene;
        NetworkOperationGeneration admission;
        bool operator==(const LocalPresentationScope &) const noexcept = default;
    };

    /** @brief Fixed-tick linear decay and inclusive visual tolerances in Scene units and radians. */
    struct LocalCorrectionPolicy final {
        std::uint32_t decayTicks{};
        float maximumDistance{};
        float maximumAngle{};
    };

    /** @brief A completed simulation repair and the last rendered pose in the same local reference frame. */
    struct LocalCorrection final {
        std::uint64_t sequence{}; /**< Strictly increasing authority revision within the pinned scope. */
        std::uint64_t tick{};     /**< Committed local fixed tick of the repair, after any replay. */
        Math::Transform displayed;
        Math::Transform corrected;
        bool discontinuity{}; /**< Teleport, origin discontinuity, overflow or resync. */
    };

    /** @brief Stale samples never restart the decay interval. Retired scopes must be recreated. */
    enum class LocalCorrectionResult : std::uint8_t {
        Blending,
        Snapped,
        Stale,
        Retired
    };

    /** @brief Presentation adapter with one offset. Never feed its outputs to simulation, replication or hashing. */
    class LocalCorrectionPresentation final {
    public:
        /**
         * @brief Validate one autonomous grant and finite correction bounds.
         * @param scope Exact local activation.
         * @param policy Nonzero duration up to one million ticks and bounded angular threshold.
         * @return Fresh visual adapter or an invalid role or clock policy error.
         */
        [[nodiscard]] static Result<LocalCorrectionPresentation> Create(const LocalPresentationScope &scope, LocalCorrectionPolicy policy);

        /**
         * @brief Replace the visual offset after simulation has published the entire correction.
         * @param current Host-confirmed live scope. A mismatch permanently retires the adapter.
         * @param correction Published poses and positive tick and sequence. Repairs older than the latest
         * observed commit are stale and do not consume their sequence.
         * @return Admission outcome. Incompatible or large corrections clear the offset immediately.
         */
        [[nodiscard]] LocalCorrectionResult Correct(const LocalPresentationScope &current, const LocalCorrection &correction);

        /**
         * @brief Apply the remaining error to a detached copy, including motion since correction.
         * @param current Host-confirmed live scope.
         * @param tick Current local committed tick. Repeat sampling is allowed. A regressing tick cancels the blend.
         * @param fraction Presentation fraction in [0,1).
         * @param committed Current simulation pose, already corrected.
         * @return Visual copy, or the unchanged input when smoothing is unavailable.
         */
        [[nodiscard]] Math::Transform Present(const LocalPresentationScope &current, std::uint64_t tick, float fraction,
                                              Math::Transform committed);

    private:
        LocalCorrectionPresentation(const LocalPresentationScope &scope, LocalCorrectionPolicy policy) noexcept
            : scope_(scope), policy_(policy) {}

        [[nodiscard]] bool Active(const LocalPresentationScope &current) noexcept;
        LocalPresentationScope scope_;
        LocalCorrectionPolicy policy_;
        Math::Vec3 offset_{};
        Math::Quaternion rotation_{};
        std::uint64_t sequence_{};
        std::uint64_t start_{};
        std::uint64_t latestCommit_{}; /**< Latest accepted correction or extraction tick, even while idle. */
        bool blending_{};
        bool retired_{};
    };
}  // namespace Horo::Network
