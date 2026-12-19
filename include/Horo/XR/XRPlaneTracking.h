#pragma once

/** @file XRPlaneTracking.h
 * @brief Bounded, purpose-scoped plane observations with exact lifetime and cadence fences.
 */
#include "Horo/Foundation/Time.h"
#include "Horo/XR/XRSpacePose.h"

#include <array>
#include <memory>
#include <optional>
#include <span>

namespace Horo::XR {
    struct XRPlaneTag;
    struct XRPlaneGrantTag;

    /** @brief Provider-issued session-local plane identity, with no native handles. */
    using XRPlaneId = XRSessionObjectId<XRPlaneTag>;
    /** @brief One application-issued authorization for live plane observations. */
    using XRPlaneGrant = XRGeneration<XRPlaneGrantTag>;

    /** @brief Portable semantic labels for spatial surfaces. */
    enum class XRPlaneClassification : std::uint8_t {
        Unknown,
        Floor,
        Ceiling,
        Wall,
        Platform,
        Count
    };

    /** @brief Pose validity and classification are independent and optional to consumers. */
    struct XRPlaneObservation final {
        XRPlaneId id;
        Math::Vec3 centerMeters;
        Math::Quaternion orientation{Math::Quaternion::Identity()};
        Math::Vec2 extentMeters; /**< Full dimensions along the plane's local X and Z axes. */
        XRPlaneClassification classification{XRPlaneClassification::Unknown};
        XRTrackingConfidence confidence{XRTrackingConfidence::None};
    };

    /** @brief Exact retained session, coordinate origin and scope of authorized use. */
    struct XRPlaneScope final {
        XRSessionId session;
        XRCoordinateSpace space;
        XRPlaneGrant grant;
        constexpr auto operator<=>(const XRPlaneScope &) const noexcept = default;
    };

    /** @brief Caller-admitted finite capacity, refresh interval and lifetime in the runtime clock domain. */
    struct XRPlaneLimits final {
        std::uint32_t maximumPlanes{};
        Duration minimumUpdateInterval;
        Duration maximumAge;
    };

    /** @brief One immutable copied batch of live spatial evidence. This is not a persistent mesh or recording. */
    class XRPlaneSnapshot final {
    public:
        static constexpr std::size_t MaximumPlanes = 64;

        /** @return Exact authorization and coordinate scope that produced this batch. */
        [[nodiscard]] const XRPlaneScope &Scope() const noexcept {
            return scope_;
        }

        /** @return Runtime-clock location time supplied by the admitted provider. */
        [[nodiscard]] XRRuntimeTime SampledAt() const noexcept {
            return sampledAt_;
        }

        /** @return Runtime time at which the owner last admitted this snapshot copy for reading. */
        [[nodiscard]] XRRuntimeTime ReadAt() const noexcept {
            return readAt_;
        }

        /** @return True while the publication owner still admits this grant. */
        [[nodiscard]] bool IsAuthorized() const noexcept;

        /** @return Whether this complete batch survives grant or geometry withdrawal. */
        [[nodiscard]] bool IsRetained() const noexcept;

        /** @brief Checks an earlier observation from this same plane publication.
         * @param sampledAt Source batch time retained with the derived evidence.
         * @return True for a valid observation no later than this batch that survives withdrawal and
         * remains within the producer's maximum age at this snapshot's read time.
         * @pre The caller matches the derived evidence's scope to this snapshot before checking its time.
         */
        [[nodiscard]] bool RetainsObservation(XRRuntimeTime sampledAt) const noexcept;

        /** @return Maximum observation age allowed by the publication owner. */
        [[nodiscard]] Duration MaximumAge() const noexcept {
            return maximumAge_;
        }

        /** @return The validated batch in identity order, or an empty span after withdrawal.
         * @pre Reacquire the span on use rather than retaining it across a change in owner authority.
         */
        [[nodiscard]] std::span<const XRPlaneObservation> Planes() const noexcept {
            if (!IsRetained())
                return {};
            return std::span{planes_}.first(count_);
        }

    private:
        friend class XRPlanePublication;
        friend class XRSpatialHits;
        struct EvidenceAuthority;
        /** @brief Reports whether the producer has retired the grant. */
        [[nodiscard]] static bool GrantActive(const EvidenceAuthority *authority) noexcept;
        /** @brief Checks the sample against the latest empty publication and grant retirement. */
        [[nodiscard]] static bool RetainsSample(const EvidenceAuthority *authority, XRRuntimeTime sampledAt) noexcept;
        XRPlaneScope scope_;
        XRRuntimeTime sampledAt_;
        XRRuntimeTime readAt_;
        Duration maximumAge_;
        std::shared_ptr<const EvidenceAuthority> authority_;
        std::array<XRPlaneObservation, MaximumPlanes> planes_{};
        std::uint32_t count_{};
    };

    /**
     * @brief Synchronous owner-lane publication for one live plane-provider authorization.
     * @details The application must admit provider capability and purpose-bound consent before activation.
     * Tracking, permission, origin or session loss closes the publication before downstream consumers run.
     * No native discovery, logging, persistent history or sensor calls occur here.
     */
    class XRPlanePublication final {
    public:
        XRPlanePublication() = default;
        /** @brief Withdraws the active grant before releasing the owner. */
        ~XRPlanePublication();
        XRPlanePublication(const XRPlanePublication &) = delete;
        XRPlanePublication &operator=(const XRPlanePublication &) = delete;

        /** @brief Activates one exact authorized producer.
         * @param scope Application-issued grant and current coordinate identity.
         * @param limits The declared finite producer and consumer policy.
         * @return Complete new authorization or typed invalid, stale, busy or capacity failure. */
        [[nodiscard]] Result<void> Activate(const XRPlaneScope &scope, const XRPlaneLimits &limits);

        /** @brief Checks whether provider work may be scheduled at this runtime time.
         * @param scope The exact currently authorized scope.
         * @param now Current runtime-clock time for the selected session.
         * @return True when due, false within the required interval, or typed stale or invalid failure. */
        [[nodiscard]] Result<bool> IsDue(const XRPlaneScope &scope, XRRuntimeTime now) const;

        /** @brief Atomically publishes a complete provider result.
         * @param scope The exact active scope captured before provider work.
         * @param sampledAt Runtime-clock time when plane poses were located.
         * @param planes Complete ordered batch. An empty result or the loss of a previously published plane identity
         * withdraws earlier batches, including retained copies. Slots still present cannot regress to an older generation.
         * @return Success or typed stale, invalid, rate or capacity failure. Rejection retains the previous batch.
         * @note A valid batch takes bounded work and performs no allocation on success. */
        [[nodiscard]] Result<void> Publish(const XRPlaneScope &scope, XRRuntimeTime sampledAt, std::span<const XRPlaneObservation> planes);

        /** @brief Copies the current complete batch while the exact scope and sample are eligible.
         * @param scope The exact currently authorized scope.
         * @param now Current clock used to enforce the age limit.
         * @return Owned immutable batch or typed unavailable, stale or invalid failure. */
        [[nodiscard]] Result<XRPlaneSnapshot> Read(const XRPlaneScope &scope, XRRuntimeTime now) const;

        /** @brief Withdraws the active grant and all retained observations, including an empty publication. */
        void Revoke() noexcept;

    private:
        XRPlaneScope active_;
        XRPlaneGrant lastGrant_;
        XRPlaneLimits limits_;
        std::shared_ptr<XRPlaneSnapshot::EvidenceAuthority> authority_;
        std::optional<XRPlaneSnapshot> current_;
    };
}  // namespace Horo::XR
