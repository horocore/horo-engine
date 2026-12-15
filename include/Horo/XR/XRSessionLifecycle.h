#pragma once

/**
 * @file XRSessionLifecycle.h
 * @brief Backend-neutral XR session activation, runtime-event state, and generation fencing.
 */

#include "Horo/Foundation/CancellationToken.h"
#include "Horo/XR/XRFeatureNegotiation.h"

#include <array>
#include <cstdint>
#include <optional>
#include <thread>

namespace Horo::XR {
    namespace RuntimeInternal {
        class XRSessionHostControl;
        class XRTrackingPublication;
    }  // namespace RuntimeInternal
    /** @brief Ordered host-composition resource boundaries; native values remain in the selected adapter. */
    enum class XRSessionPreparation : std::uint8_t {
        PlatformLoader,
        InstanceSystem,
        RendererCompatibility,
        CapabilitiesAndSpaces,
        NativeSessionAndSwapchains,
        RendererTargets,
        InputAndUi,
        Count
    };

    /** @brief Exact lifecycle state of the currently published session generation. */
    enum class XRSessionState : std::uint8_t {
        Inactive,
        Ready,
        Running,
        Visible,
        Focused,
        Stopping,
        Lost,
        Destroyed
    };

    /** @brief Native runtime event normalized by the selected backend, never synthesized by UI/gameplay. */
    enum class XRSessionEvent : std::uint8_t {
        Started,
        BecameVisible,
        BecameFocused,
        FocusLost,
        VisibilityLost,
        Stopping,
        Idle,
        SessionLost,
        InstanceLost,
        Ready /**< Native Ready for the same retained owner after Idle; never creates or rediscovers a session. */
    };

    /** @brief Resolves a canonical event without issuing identity or mutating a session. */
    [[nodiscard]] std::optional<XRSessionState> NextXRSessionState(XRSessionState current, XRSessionEvent event) noexcept;

    /** @brief Fixed-size state publication; consumers must revalidate its exact session before use. */
    struct XRSessionSnapshot final {
        XRSessionId session;                            /**< Published owner, invalid when inactive or destroyed. */
        XRCapabilityRevision capabilityRevision;        /**< Accepted evidence revision, invalid without a session. */
        XRSessionState state{XRSessionState::Inactive}; /**< Event-driven state of this publication. */
        bool admitsFrames{};                            /**< True only while running, visible, or focused. */
        bool admitsActions{};                           /**< True only while focused. */
    };

    /**
     * @brief Host-owned selected-backend resource port used only by lifecycle operations, never on the frame path.
     *
     * The port outlives XRSessionLifecycle. Prepare must undo any work of its own failing stage before returning failure or throwing;
     * the coordinator releases completed stages in reverse order. Release must finish all work for that exact session,
     * including renderer retirement before native swapchain destruction, and must not affect another generation.
     * Port callbacks must not re-enter the coordinator; the host quiesces producers before replacement or shutdown.
     */
    class IXRSessionResources {
    public:
        /** @brief Destroys a host resource adapter after its coordinator has shut down. */
        virtual ~IXRSessionResources() = default;

        /**
         * @brief Prepares one ordered stage for a private candidate generation.
         * @param stage Stage being prepared.
         * @param candidate Exact unpublished session owner.
         * @param plan Complete accepted feature decisions; adapter must not rediscover or silently substitute a provider.
         * @return Success or an actionable typed adapter failure; a failing stage has no retained resources.
         */
        [[nodiscard]] virtual Result<void> Prepare(XRSessionPreparation stage, const XRSessionId &candidate, const XRFeaturePlan &plan) = 0;

        /**
         * @brief Retires one completed stage in reverse order for an exact owner.
         * @param stage Completed stage to retire.
         * @param session Owner to retire without touching a replacement generation.
         * @post No resources from this stage remain; the host guarantees no failure escapes this operation.
         */
        virtual void Release(XRSessionPreparation stage, const XRSessionId &session) noexcept = 0;
    };

    /**
     * @brief Single-thread-affine session coordinator; host stops producers before destruction.
     *
     * Construct, activate, apply selected-runtime events, admit work and destroy on the same control thread.
     * Other threads can request cancellation through the caller-owned token. They cannot read or mutate the live
     * coordinator. Normal event/admission success is fixed work with no allocation, blocking I/O, native call or
     * CPU-GPU synchronization. Activation, replacement and shutdown are host lifecycle operations.
     */
    class XRSessionLifecycle final {
    public:
        /** @brief Binds a selected resource owner that must outlive this coordinator. @param resources Host-owned port. */
        explicit XRSessionLifecycle(IXRSessionResources &resources) noexcept;
        /** @brief Retires any remaining exact session resources. */
        ~XRSessionLifecycle();

        XRSessionLifecycle(const XRSessionLifecycle &) = delete;
        XRSessionLifecycle &operator=(const XRSessionLifecycle &) = delete;

        /**
         * @brief Prepares and publishes a new exact session while preserving any old generation until commit.
         * @param capabilities Immutable evidence for the requested system and runtime generation.
         * @param activeSystem System currently selected by host preflight, including its runtime generation.
         * @param expectedRevision Capability revision retained by the host's accepted plan.
         * @param plan Complete immutable profile and optional-feature decision accepted before resource preparation.
         * @param cancellation Cooperative cancellation sampled before preparation, between stages and before commit.
         * @return New session ID or typed wrong-thread, cancellation or activation failure. Returned adapter errors retain their cause.
         * @post Failure leaves the prior publication unchanged unless shutdown was requested. Completed candidate stages are retired.
         */
        [[nodiscard]] Result<XRSessionId> Activate(const XRCapabilitySnapshot &capabilities, const XRSystemId &activeSystem,
                                                   XRCapabilityRevision expectedRevision, const XRFeaturePlan &plan,
                                                   const CancellationToken &cancellation = {});

        /**
         * @brief Applies a selected-runtime event to its exact published generation.
         * @param source Session generation carried by the normalized backend event.
         * @param event Closed event vocabulary; delayed foreign generations fail stale without state mutation.
         * @return Success for legal or duplicate events, otherwise a typed wrong-thread, stale or invalid-transition failure.
         * @pre The selected backend validates its native incarnation before normalizing an event.
         * @post Idle closes publication while retaining the exact accepted plan and resources. Ready may republish only
         * that same inactive owner, without preparation or a new generation. Loss, replacement and shutdown revoke this
         * restart path; Ready never recovers lost resources or capabilities.
         */
        [[nodiscard]] Result<void> ApplyEvent(const XRSessionId &source, XRSessionEvent event);

        /**
         * @brief Checks frame/action admission and exact current generation before downstream work.
         * @param session Candidate owner retained by a consumer.
         * @param needsFocus Whether the operation requires focused action admission.
         * @return Success or typed wrong-thread, invalid, stale or unavailable failure without native access.
         */
        [[nodiscard]] Result<void> Admit(const XRSessionId &session, bool needsFocus) const;

        /** @brief Returns a fixed-size copy of the current state. @return Generation-fenced publication or empty off owner. */
        [[nodiscard]] XRSessionSnapshot Snapshot() const noexcept;

        /** @brief Copy the active immutable decision plan on its control thread. @return Fixed-size plan or no value. */
        [[nodiscard]] std::optional<XRFeaturePlan> AcceptedPlan() const noexcept;

        /** @brief Closes admission immediately and retires resources in reverse order.
         * @details Idempotent and ignored off owner. During a resource callback, physical retirement waits for the transition to unwind.
         */
        void Shutdown() noexcept;

    private:
        friend class XRFrameLifecycle;
        friend class XRFakeRuntime;
        friend class XRSpatialAnchors;
        friend class RuntimeInternal::XRSessionHostControl;
        friend class RuntimeInternal::XRTrackingPublication;
        /** @brief Tests immutable control-thread identity before accessing owner state. */
        [[nodiscard]] bool IsOwnerThread() const noexcept;

        /** @brief Serializes resource callbacks on the owner lane and finishes any deferred shutdown. */
        struct ResourceTransition final {
            explicit ResourceTransition(XRSessionLifecycle &lifecycle) noexcept;
            ~ResourceTransition();
            ResourceTransition(const ResourceTransition &) = delete;
            ResourceTransition &operator=(const ResourceTransition &) = delete;

            XRSessionLifecycle &lifecycle;
        };

        void FinishShutdown() noexcept;
        void Retire(const XRSessionId &session) noexcept;
        void PublishState(XRSessionState state) noexcept;

        IXRSessionResources *resources_;
        const std::thread::id owner_{std::this_thread::get_id()};
        XRSessionId ownedSession_{};
        XRSessionSnapshot snapshot_{};
        std::optional<XRFeaturePlan> acceptedPlan_;
        std::uint64_t frameContinuity_{};           // A retained session begins another frame lifetime after Idle.
        std::uint64_t trackingContinuity_{};        // Owner lane; zero means no further cutoffs for this session.
        std::uint64_t nextFrameSequence_{1};        // Shared across gates. Zero permanently fences exhausted sequences.
        std::uint64_t outstandingFrameSequence_{};  // Zero only when no gate owns a reservation or completed frame.
        std::uint32_t lastSessionGeneration_{};
        bool destroyed_{};
        bool resourceTransition_{};
    };
}  // namespace Horo::XR
