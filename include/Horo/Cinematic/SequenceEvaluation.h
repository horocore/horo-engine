#pragma once

#include "Horo/Foundation/BorrowedCallbackContext.h"

/**
 * @file SequenceEvaluation.h
 * @brief Deterministic bounded per-frame sequence evaluation pipeline.
 */

#include "Horo/Cinematic/SequenceAsset.h"
#include "Horo/Cinematic/SequencePlayer.h"

#include <compare>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace Horo::Cinematic {
    inline constexpr std::size_t MaximumFrameEvaluationTracks = 2'048;
    inline constexpr std::size_t MaximumFrameOccurrences = 2'048;
    inline constexpr std::size_t MaximumFrameCameraCuts = 64;
    inline constexpr std::size_t MaximumFrameLoopCrossings = 16;
    inline constexpr std::size_t MaximumFramePlayers = 32;

    struct SequenceCameraTargetIdentityTag;
    /** @brief Stable generation-safe camera target resolved by the injected camera owner. */
    using SequenceCameraTargetId = CinematicIdentity<SequenceCameraTargetIdentityTag>;

    /** @brief Semantic apply stage used before stable track identity ordering. */
    enum class SequenceApplyStage : std::uint8_t {
        Property,
        Transform,
        Count
    };

    /** @brief Directed traversal used by exact interval membership and diagnostics. */
    enum class SequenceTraversalDirection : std::uint8_t {
        Forward,
        Reverse,
        Count
    };

    /** @brief Event-boundary policy used when synchronizing a cursor after play or seek. */
    enum class SequenceCursorResetPolicy : std::uint8_t {
        EmitCurrentBoundary,
        SuppressCurrentBoundary,
        Count
    };

    /** @brief One scalar value sampled into caller-owned frame scratch storage. */
    struct SequenceSampledValue final {
        TrackId track;
        SequenceApplyStage stage{SequenceApplyStage::Property};
        float value{};
        constexpr auto operator<=>(const SequenceSampledValue &) const noexcept = default;
    };

    using SequenceTrackSampleFunction = Result<float> (*)(const void *context, SequenceTime time);
    using SequenceTrackApplyFunction = void (*)(void *context, float value) noexcept;

    /** @brief Activation-time scalar track adapter with no native or backend identity. */
    struct SequenceFrameTrackDescriptor final {
        TrackId track;
        SequenceApplyStage stage{SequenceApplyStage::Property};
        void *context{};
        SequenceTrackSampleFunction sample{};
        SequenceTrackApplyFunction apply{};
    };

    /** @brief Adapts a source property curve to ordinary sample, blend and apply stages.
     * @note Retain the immutable asset, target and binding at stable addresses while using its descriptor.
     * One player tick represents one source frame. */
    class SequencePropertyBinding final {
    public:
        /** @brief Validate a property lane once at activation. Metadata-only tracks cannot drive a target. */
        [[nodiscard]] static Result<SequencePropertyBinding> Create(const SequenceTrackSchema &track, void *target,
                                                                    SequenceTrackApplyFunction apply);
        /** @brief Borrow this binding for a frame plan. */
        [[nodiscard]] SequenceFrameTrackDescriptor Descriptor() & noexcept;

    private:
        SequencePropertyBinding(TrackId track, ScalarCurveView curve, void *target, SequenceTrackApplyFunction apply) noexcept
            : track_(track), curve_(curve), target_(target), apply_(apply) {}

        TrackId track_;
        ScalarCurveView curve_;
        void *target_;
        SequenceTrackApplyFunction apply_;
    };

    /** @brief Immutable cooked event key used for directed interval crossing. */
    struct SequenceFrameEventKey final {
        TrackId track;
        KeyframeId key;
        SequenceTime time{};
        bool fireInReverse{};
        constexpr auto operator<=>(const SequenceFrameEventKey &) const noexcept = default;
    };

    /** @brief Authored camera transition capability, independent of backend or product tier names. */
    enum class CameraTransitionTier : std::uint8_t {
        HardCut,
        SingleViewBlend,
        DualViewCrossFade,
        Count
    };
    /** @brief Explicit degradation policy for a denied camera transition. */
    enum class CameraTransitionFallback : std::uint8_t {
        Fail,
        HardCut,
        LinearThenHardCut, /**< Replaces an unavailable dual view with compatible single-view linear blending, then hard cut. */
        Count
    };
    /** @brief Bounded deterministic camera transition curves. */
    enum class CameraBlendCurve : std::uint8_t {
        Linear,
        SmoothStep,
        Count
    };

    /** @brief Immutable cooked camera-cut key delivered through the camera-owner seam. */
    struct SequenceFrameCameraCutKey final {
        TrackId track;
        KeyframeId key;
        SequenceCameraTargetId camera;
        SequenceTime time{};
        CameraTransitionTier transitionTier{CameraTransitionTier::HardCut};
        CameraTransitionFallback fallback{CameraTransitionFallback::Fail};
        SequenceTime transitionDuration{};
        CameraBlendCurve transitionCurve{CameraBlendCurve::Linear};
        constexpr auto operator<=>(const SequenceFrameCameraCutKey &) const noexcept = default;
    };

    /** @brief Stable exactly-once occurrence staged after value application. */
    struct SequenceFrameEventOccurrence final {
        SequencePlayerHandle player;
        TrackId track;
        KeyframeId key;
        SequenceTime time{};
        std::uint64_t traversal{};
        SequenceTraversalDirection direction{SequenceTraversalDirection::Forward};
        constexpr auto operator<=>(const SequenceFrameEventOccurrence &) const noexcept = default;
    };

    /** @brief Backend-neutral camera crossing with canonical authored transition metadata, emitted after event staging. */
    struct SequenceFrameCameraCutRequest final {
        SequencePlayerHandle player;
        TrackId track;
        KeyframeId key;
        SequenceCameraTargetId camera;
        SequenceTime time{};
        std::uint64_t traversal{};
        SequenceTraversalDirection direction{SequenceTraversalDirection::Forward};
        CameraTransitionTier transitionTier{CameraTransitionTier::HardCut};
        CameraTransitionFallback fallback{CameraTransitionFallback::Fail};
        SequenceTime transitionDuration{};
        CameraBlendCurve transitionCurve{CameraBlendCurve::Linear};
        constexpr auto operator<=>(const SequenceFrameCameraCutRequest &) const noexcept = default;
    };

    using SequenceEventStageHook = Result<void> (*)(const BorrowedCallbackContext &context,
                                                    std::span<const SequenceFrameEventOccurrence> occurrences);
    using SequenceCameraCutHook = void (*)(const BorrowedCallbackContext &context, const SequenceFrameCameraCutRequest &request) noexcept;
    using SequenceFinishedHook = void (*)(void *context, const SequencePlayerHandle &player) noexcept;

    /** @brief Typed owner hooks injected by runtime composition. The event stage hook reserves the complete batch before
     * cursor commit; its owner must publish only after the source tick commits and abort staged events on tick failure.
     * The finished hook is invoked by the runtime
     * service only after a Once player naturally reaches its directional end and becomes Stopped. Infinite Loop and PingPong
     * players never finish; explicit stop, cancellation, failure, and owner shutdown do not invoke it. */
    struct SequenceFrameHooks final {
        BorrowedCallbackContext eventContext;
        SequenceEventStageHook eventStage{};
        BorrowedCallbackContext cameraContext; /**< Synchronous exact-type borrow retained through camera dispatch. */
        SequenceCameraCutHook cameraHook{};
        void *finishedContext{};
        SequenceFinishedHook finishedHook{};
    };

    /** @brief Caller-owned fixed-capacity storage used by one hot evaluation. */
    struct SequenceFrameScratch final {
        std::span<SequenceSampledValue> values;
        std::span<SequenceFrameEventOccurrence> events;
        std::span<SequenceFrameCameraCutRequest> cameraCuts;
        std::size_t maximumBoundaryOccurrences{}; /**< Optional aggregate event/camera ceiling; zero leaves only span capacities active. */
        std::span<const float> blendBaselines{};  /**< Canonical track-order pre-playback values; empty disables edge blending. */
        SequenceTime blendInDuration{};           /**< Zero selects a cut at the starting edge. */
        SequenceTime blendOutDuration{};          /**< Zero selects a cut at the finishing edge. */
    };

    /** @brief Session-owned event cursor and exact rational remainder for one player. */
    struct SequenceFrameCursor final {
        SequencePlayerOperationFence controlFence;
        SequenceTime position{};
        std::int64_t rateRemainder{};
        std::uint64_t traversal{1};
        std::uint64_t evaluationRevision{1};
        std::int8_t pingPongDirection{1};
        bool eventCursorInitialized{};
        constexpr auto operator<=>(const SequenceFrameCursor &) const noexcept = default;
    };

    /** @brief Complete committed result of one player evaluation boundary. */
    struct SequenceFrameEvaluationResult final {
        SequenceTime previousPosition{};
        SequenceTime position{};
        std::uint64_t traversal{};
        std::uint64_t evaluationRevision{};
        std::size_t sampledValues{};
        std::size_t firedEvents{};
        std::size_t cameraCuts{};
        bool reachedEnd{}; /**< True when an Once player reached its directional terminal boundary. */
        constexpr auto operator<=>(const SequenceFrameEvaluationResult &) const noexcept = default;
    };

    /** @brief Stable root-player ordering key for one immutable evaluation batch. */
    struct SequenceFramePlayerOrder final {
        SequencePlayerHandle player;
        std::int32_t priority{};
        constexpr auto operator<=>(const SequenceFramePlayerOrder &) const noexcept = default;
    };

    /**
     * @brief Creates a cursor synchronized to a current player control snapshot.
     * @param player Current player snapshot after play, seek, or rate control is published.
     * @param resetPolicy Whether the first evaluation may emit a key exactly at the synchronized position.
     * @return Reset cursor or a typed malformed-player failure.
     * @note Use SuppressCurrentBoundary after seek so neither skipped nor target-boundary keys fire.
     */
    [[nodiscard]] Result<SequenceFrameCursor> MakeSequenceFrameCursor(const SequencePlayerSnapshot &player,
                                                                      SequenceCursorResetPolicy resetPolicy);

    /**
     * @brief Orders one caller-owned player batch by priority then stable typed identity.
     * @param unordered Untrusted input order captured at the boundary cutoff.
     * @param ordered Caller storage with at least unordered.size() entries.
     * @return Ordered entry count or a typed identity, duplicate, or capacity failure.
     * @note The bounded insertion sort allocates no memory and never uses pointer or arrival order.
     */
    [[nodiscard]] Result<std::size_t> OrderSequenceFramePlayers(std::span<const SequenceFramePlayerOrder> unordered,
                                                                std::span<SequenceFramePlayerOrder> ordered);

    /**
     * @brief Activation-built deterministic track/event/camera plan.
     * @note Create may allocate; Evaluate performs bounded non-blocking work with no allocation.
     */
    class SequenceFrameEvaluationPlan final {
    public:
        /**
         * @brief Validates and compiles one immutable per-frame plan.
         * @param duration Positive inclusive sequence end time.
         * @param loopMode Once, Loop, or PingPong boundary policy.
         * @param maximumLoopCrossings Per-evaluation crossing ceiling in [1,16].
         * @param tracks Borrowed callback descriptors copied into stable semantic order.
         * @param events Cooked event keys copied into canonical crossing order.
         * @param cameraCuts Cooked camera keys copied into canonical crossing order.
         * @return Compiled plan or a typed malformed/capacity failure.
         */
        [[nodiscard]] static Result<SequenceFrameEvaluationPlan> Create(SequenceTime duration, SequenceLoopMode loopMode,
                                                                        std::size_t maximumLoopCrossings,
                                                                        std::span<const SequenceFrameTrackDescriptor> tracks,
                                                                        std::span<const SequenceFrameEventKey> events,
                                                                        std::span<const SequenceFrameCameraCutKey> cameraCuts);

        /**
         * @brief Runs advance, sample, apply, crossed-event, then camera-cut stages for one player.
         * @param player Current immutable player control snapshot.
         * @param sourceDelta Non-negative exact source-clock delta before playback-rate scaling.
         * @param cursor Session-owned cursor synchronized to player.controlRevision.
         * @param scratch Caller-owned output capacity retained until hooks return.
         * @param hooks Typed event staging and camera owner seams; required only when corresponding keys cross.
         * @return Committed evaluation result or a typed all-or-none failure.
         */
        [[nodiscard]] Result<SequenceFrameEvaluationResult> Evaluate(const SequencePlayerSnapshot &player, SequenceTime sourceDelta,
                                                                     SequenceFrameCursor &cursor, const SequenceFrameScratch &scratch,
                                                                     const SequenceFrameHooks &hooks) const;

        /** @brief Returns immutable track count. @return Number of compiled tracks. */
        [[nodiscard]] std::size_t TrackCount() const noexcept;
        /** @brief Returns descriptors in evaluation order. @return Borrowed immutable track descriptors. */
        [[nodiscard]] std::span<const SequenceFrameTrackDescriptor> Tracks() const noexcept;
        /** @brief Returns the inclusive compiled duration. @return Positive sequence duration. */
        [[nodiscard]] SequenceTime Duration() const noexcept;
        /** @brief Returns immutable event-key count. @return Number of compiled event keys. */
        [[nodiscard]] std::size_t EventCount() const noexcept;
        /** @brief Returns immutable canonical event keys for activation-time binding validation. @return Borrowed keys. */
        [[nodiscard]] std::span<const SequenceFrameEventKey> EventKeys() const noexcept;
        /** @brief Returns immutable camera-cut count. @return Number of compiled camera keys. */
        [[nodiscard]] std::size_t CameraCutCount() const noexcept;
        /** @brief Returns canonical authored camera keys for owner binding and random-access selection.
         * @return Immutable storage borrowed only while this plan exists. */
        [[nodiscard]] std::span<const SequenceFrameCameraCutKey> CameraKeys() const noexcept;
        /** @brief Returns the activation loop policy. @return Once, Loop, or PingPong. */
        [[nodiscard]] SequenceLoopMode LoopMode() const noexcept;
        /** @brief Returns the per-player crossing ceiling captured at activation. @return Maximum crossings per evaluation. */
        [[nodiscard]] std::size_t MaximumLoopCrossings() const noexcept;

    private:
        friend class CinematicRuntimeService;
        /** @brief Prepares outputs on a detached cursor; only owner publication applies values and camera requests. */
        [[nodiscard]] Result<SequenceFrameEvaluationResult> EvaluatePrepared(const SequencePlayerSnapshot &player, SequenceTime sourceDelta,
                                                                             SequenceFrameCursor &cursor,
                                                                             const SequenceFrameScratch &scratch,
                                                                             const SequenceFrameHooks &hooks, bool publish) const;
        /** @brief Applies previously validated owner outputs at successful aggregate tick commit. */
        void PublishPrepared(const SequenceFrameScratch &scratch, const SequenceFrameHooks &hooks,
                             const SequenceFrameEvaluationResult &result) const noexcept;
        SequenceFrameEvaluationPlan(SequenceTime duration, SequenceLoopMode loopMode, std::size_t maximumLoopCrossings,
                                    std::vector<SequenceFrameTrackDescriptor> tracks, std::vector<SequenceFrameEventKey> events,
                                    std::vector<SequenceFrameCameraCutKey> cameraCuts) noexcept;

        SequenceTime duration_{};
        SequenceLoopMode loopMode_{SequenceLoopMode::Once};
        std::size_t maximumLoopCrossings_{};
        std::vector<SequenceFrameTrackDescriptor> tracks_;
        std::vector<SequenceFrameEventKey> events_;
        std::vector<SequenceFrameCameraCutKey> cameraCuts_;
    };
}  // namespace Horo::Cinematic
