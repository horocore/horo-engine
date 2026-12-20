#pragma once

/** @file UiPointerInteraction.h
 * @brief Owner-thread bounded pointer/gesture recognition over actual presented hit testing and routed defaults.
 */
#include "Horo/Runtime/Ui/UiHitTesting.h"
#include "Horo/Runtime/Ui/UiPointerCapture.h"

#include <array>
#include <span>

namespace Horo::Runtime::Ui {
    inline constexpr std::size_t MaximumUiInteractionPointers = 16;
    inline constexpr std::size_t MaximumUiInteractionSamples = 64;
    inline constexpr std::size_t MaximumUiInteractionTargets = 256;

    /** @brief Normalized physical contact edge after Input context admission; touch has no hover. */
    enum class UiPointerEdge : std::uint8_t {
        Move,
        Press,
        Release,
        Cancel,
        Count
    };
    /** @brief Physical interaction behavior, distinct from device, player and input context identities. */
    enum class UiPointerModality : std::uint8_t {
        Mouse,
        Touch,
        Pen,
        WorldRay,
        Count
    };
    /** @brief Explicit focused alternatives to spatial-only gestures. */
    enum class UiAccessibleGesture : std::uint8_t {
        Activate,
        ContextAction,
        PickUp,
        Drop,
        Cancel,
        Count
    };

    /** @brief One admitted viewport pointer or backend-neutral world ray. */
    struct UiPointerSample final {
        UiPointerId pointer;
        UiPointerEdge edge{UiPointerEdge::Count};
        UiPointerModality modality{UiPointerModality::Count};
        UiPointerButton button{UiPointerButton::Primary};
        float pixelX{};
        float pixelY{};
        std::optional<Math::Ray> worldRay; /**< Required for WorldRay except on cancellation. */
    };

    /** @brief Exact-generation authored gesture eligibility; no callback or payload object is retained. */
    struct UiPointerTargetPolicy final {
        UiElementHandle element;
        bool draggable{};
        bool dropTarget{};
    };

    /** @brief Immutable construction policy; replacing the presented generation requires a new owner, never pointer migration. */
    struct UiPointerInteractionDescriptor final {
        UiPointerCaptureContext owner;
        std::optional<UiElementHandle> modalRoot;
        std::uint32_t pointerCapacity{MaximumUiInteractionPointers};
        std::int32_t dragThreshold{6 * 64}; /**< Positive logical 1/64-DIP distance, independent of viewport scale. */
        std::uint64_t longPressMilliseconds{500};
        std::uint64_t doubleTapMilliseconds{300};
    };

    /** @brief Synchronous actual-owner borrows; none escape recognition/dispatch. */
    struct UiPointerInteractionEnvironment final {
        const UiElementTree &tree;
        const UiHitTestSnapshot &hitTesting;
        const UiPresentedInteractionState &presented;
        UiPointerCaptureStore &captures;
        UiEventDispatcher &dispatcher;
        UiEventHandler &handler; /**< Existing route/default authority, not an immediate gameplay callback. */
    };

    /** @brief Bounded recognized-frame evidence; prevention applies before drag/drop default state advances. */
    struct UiPointerInteractionResult final {
        std::uint32_t dispatched{};
        bool handled{};
        bool defaultPrevented{};
        std::uint32_t activePointers{};
        std::uint32_t defaultActions{}; /**< Actual aggregate control defaults copied into the caller's bounded output. */
    };

    /**
     * @brief Sole transient gesture owner for one exact context/view/presented generation.
     * @details Owns fixed slots and actual capture leases, not a mutable tree, hit-test publisher, focus graph or action owner.
     *          Creation is load-time. Successful pumping has no allocation, blocking, catch-up loop or retained owner borrow.
     *          Input admission and aggregate publication remain the composing host's authority. Handler errors preserve their
     *          identity and cancel local gestures; already applied routed defaults are an explicit ordered prefix, not rolled back.
     */
    class UiPointerInteraction final {
    public:
        /** @brief Copies complete bounded policy and validates exact handle ownership.
         * @param descriptor Owner generation, timing and capacity bounds. @param targets Complete authored target policy.
         * @return Owned recognizer or typed invalid/stale/capacity failure; no owner is activated by a descriptor.
         */
        [[nodiscard]] static Result<UiPointerInteraction> Create(const UiPointerInteractionDescriptor &descriptor,
                                                                 std::span<const UiPointerTargetPolicy> targets);
        ~UiPointerInteraction();
        /** @brief Transfers a quiescent owner; moving/destructing a pumping owner violates the borrow contract and terminates. */
        UiPointerInteraction(UiPointerInteraction &&) noexcept;
        UiPointerInteraction &operator=(UiPointerInteraction &&) noexcept;
        UiPointerInteraction(const UiPointerInteraction &) = delete;
        UiPointerInteraction &operator=(const UiPointerInteraction &) = delete;

        /** @brief Recognizes a bounded admitted batch against the last successfully presented hit-test snapshot.
         * @param environment Actual same-generation owners, borrowed until return.
         * @param canvasSpace Exact resolved screen-canvas mapping used by that presented snapshot.
         * @param samples At most 64 ordered normalized samples, already admitted by the Input context.
         * @param milliseconds Monotonic unscaled owner time; equal times are allowed, backwards time rejects before effects.
         * @param nextSequence Application-owned next routed event sequence, shared with keyboard/control delivery.
         * @return Bounded result or typed geometry, timing, ownership, capture, capacity or handler error.
         * @post Any lost capture is cancelled before another gesture default. For World Space, loss of the bound
         * presentation plane also retires the capture on an empty tick. No long-press catch-up burst is generated.
         */
        [[nodiscard]] Result<UiPointerInteractionResult> Pump(const UiPointerInteractionEnvironment &environment,
                                                              const UiResolvedScreenCanvas &canvasSpace,
                                                              std::span<const UiPointerSample> samples, std::uint64_t milliseconds,
                                                              std::uint64_t &nextSequence);
        /** @brief Routes a focused keyboard/accessibility alternative through the same gesture/default authority.
         * @param environment Actual same-generation owners. @param focused Actual presented focus target supplied by the focus owner.
         * @param gesture Explicit semantic alternative. @param nextSequence Shared next routed event sequence.
         * @return Routed outcome or typed stale/unsupported/capacity/lifecycle failure; no synthetic mouse contact is created.
         */
        [[nodiscard]] Result<UiPointerInteractionResult> Accessible(const UiPointerInteractionEnvironment &environment,
                                                                    UiElementHandle focused, UiAccessibleGesture gesture,
                                                                    std::uint64_t &nextSequence);
        /** @brief Closes admission and releases owned leases without calling a borrowed owner.
         * @note The aggregate owner cancels its control states at the same lifecycle boundary; no gesture migrates across reload.
         */
        void Shutdown() noexcept;

        /** @brief Borrows immutable source fencing, not publication authority. @return Exact construction binding. */
        [[nodiscard]] const UiPointerCaptureContext &Owner() const noexcept {
            return descriptor_.owner;
        }

        /** @brief Copies the frozen inclusive modal boundary. @return Root or no modal. */
        [[nodiscard]] std::optional<UiElementHandle> ModalRoot() const noexcept {
            return descriptor_.modalRoot;
        }

        /** @brief Reports whether the focused alternative owns an admitted pick-up. @return Whether activation should request Drop. */
        [[nodiscard]] bool HasAccessibleDrag() const noexcept {
            return accessibleDrag_.has_value();
        }

        /** @brief Copies targets needing lifecycle cleanup, including externally cancelled leases. @return Fixed invalid-padded handles. */
        [[nodiscard]] std::array<UiElementHandle, MaximumUiInteractionPointers + 2> TargetsInFlight() const noexcept;
        /** @brief Releases all transient captures and tap history while preserving this generation's admission. */
        void CancelTransient() noexcept;

    private:
        friend class UiAnimationOwner;

        UiPointerInteraction() = default;

        /** @brief Invalidates in-flight routes and tap history while retaining targets awaiting control cancellation. */
        void InvalidatePendingGestures() noexcept;
        /** @brief Releases the contacts and other transient state for one completed control cancellation. */
        void ForgetCancelledTarget(UiElementHandle target) noexcept;

        struct Contact final {
            UiPointerCaptureToken capture;
            UiPointerModality modality{UiPointerModality::Count};
            UiLogicalPoint origin;
            UiLogicalPoint position;
            std::uint64_t pressedAt{};
            bool longPressed{};
            bool panning{};
            bool dragging{};
            bool multiTouch{};   /**< Participation disarms tap/long-press until both physical contacts end. */
            bool exceededSlop{}; /**< Physical movement disarms click/hold recognition even when a begin default is prevented. */
        };

        /** @brief Synchronous sample evidence borrowed only during a single admitted transition. */
        struct SampleContext final {
            const UiPointerInteractionEnvironment &environment;
            const UiPointerSample &sample;
            const std::optional<UiHitTestResult> &hit;
            UiLogicalPoint position;
            std::uint64_t &nextSequence;
            UiPointerInteractionResult &result;
        };

        /** @brief Target and location prevalidated before the batch dispatches any callbacks. */
        struct ResolvedSample final {
            std::optional<UiHitTestResult> hit;
            std::optional<UiLogicalPoint> position;
        };

        /** @brief Updates physical displacement and permanently disarms tap recognition after exceeding slop. */
        UiLogicalPoint ObservePosition(Contact &contact, UiLogicalPoint position) const noexcept;
        /** @brief Marks paired touch participation and cancels an active drag before the new press. */
        Result<void> LinkTouch(Contact &contact, const SampleContext &context);
        /** @brief Acquires an empty capture slot and routes a new press. */
        Result<void> PressContact(const SampleContext &context);
        /** @brief Routes a paired pinch/rotation; returns whether a partner handled the move. */
        Result<bool> MoveTouch(Contact &contact, UiLogicalPoint previous, UiGestureEvent &gesture, const SampleContext &context);
        /** @brief Routes movement through pinch, pan-begin or pan-update in order. */
        Result<void> MoveContact(Contact &contact, UiLogicalPoint previous, UiGestureEvent &gesture, const SampleContext &context);
        /** @brief Routes a slop-qualified tap and updates admitted double-tap history. */
        Result<void> TapContact(const Contact &contact, UiGestureEvent &gesture, const SampleContext &context);
        /** @brief Routes drop/tap and releases capture before the terminal gesture. */
        Result<void> ReleaseContact(Contact &contact, UiGestureEvent &gesture, const SampleContext &context);

        /** @brief One admitted tap retains its modality and button. World rays also retain their controller. */
        struct TapHistory final {
            UiElementHandle target;
            UiLogicalPoint position;
            std::uint64_t time{};
            UiPointerId worldPointer;
            UiPointerButton button{};
            UiPointerModality modality{UiPointerModality::Count};

            /** @brief Withdraws a pending world gesture only for the retiring source. */
            void CancelWorldPointer(UiPointerId pointer) noexcept {
                if (worldPointer == pointer)
                    *this = {};
            }
        };

        UiPointerInteractionDescriptor descriptor_;
        std::array<UiPointerTargetPolicy, MaximumUiInteractionTargets> targets_{};
        std::size_t targetCount_{};
        std::array<Contact, MaximumUiInteractionPointers> contacts_{};
        std::optional<UiElementHandle> accessibleDrag_;
        UiElementHandle hovered_;
        TapHistory lastTap_;
        UiRenderSnapshotRevision lastWorldProjectionLoss_;
        std::uint64_t time_{};
        std::uint64_t transientRevision_{}; /**< Synchronous cancellation fence; dispatch cannot revive cleared contacts. */
        bool pumping_{};
        bool stopped_{};

        /** @brief Admits actual owner lineage and presentation before any dispatch. @return Admission or typed failure. */
        [[nodiscard]] Result<void> Validate(const UiPointerInteractionEnvironment &environment);
        /** @brief Resolves one complete copied target policy without allocation. @return Policy or null. */
        [[nodiscard]] const UiPointerTargetPolicy *Policy(UiElementHandle target) const noexcept;
        /** @brief Routes a closed gesture and accumulates bounded consumption evidence. @return Default admitted or typed failure. */
        [[nodiscard]] Result<bool> Emit(const UiPointerInteractionEnvironment &environment, UiElementHandle target,
                                        const UiGestureEvent &gesture, UiLogicalPoint position, std::uint64_t &nextSequence,
                                        UiPointerInteractionResult &result);
        /** @brief Validates a sample and resolves its position against the current immutable presentation. */
        [[nodiscard]] Result<ResolvedSample> ResolveSample(const UiPointerInteractionEnvironment &environment,
                                                           const UiResolvedScreenCanvas &canvasSpace, const UiPointerSample &sample) const;
        /** @brief Applies one admitted sample to its actual capture slot. @return Ordered prefix or typed failure. */
        [[nodiscard]] Result<void> ProcessSample(const UiPointerInteractionEnvironment &environment, const ResolvedSample &resolved,
                                                 const UiPointerSample &sample, std::uint64_t &nextSequence,
                                                 UiPointerInteractionResult &result);
        /** @brief Emits at most one long press per held slot without catch-up. @return Routed admission or typed failure. */
        [[nodiscard]] Result<void> Tick(const UiPointerInteractionEnvironment &environment, std::uint64_t &nextSequence,
                                        UiPointerInteractionResult &result);
        /** @brief Routes mouse-only hover transitions without inventing a touch contact or capture.
         * @param environment Actual presented owners. @param target Current hit, or invalid for surface exit.
         * @param sample Admitted physical mouse evidence. @param position Logical position.
         * @param nextSequence Shared counter. @param result Applied prefix. @return Dispatch or typed route failure.
         */
        [[nodiscard]] Result<void> Hover(const UiPointerInteractionEnvironment &environment, UiElementHandle target,
                                         const UiPointerSample &sample, UiLogicalPoint position, std::uint64_t &nextSequence,
                                         UiPointerInteractionResult &result);
    };
}  // namespace Horo::Runtime::Ui
