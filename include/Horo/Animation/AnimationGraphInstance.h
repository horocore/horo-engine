#pragma once

/** @file AnimationGraphInstance.h
 * @brief Explicitly prepared, allocation-free transactional animation graph
 * runtime.
 */

#include "Horo/Animation/AnimationComponents.h"
#include "Horo/Animation/AnimationGraphGameplay.h"
#include "Horo/Animation/AnimationParameterCurve.h"
#include "Horo/Foundation/CancellationToken.h"

#include <memory>
#include <span>

namespace Horo::Animation {
    /** @brief Signed player-local millionths (1,000,000 is normal speed); bounded
     * to +/-16x. */
    struct GraphPlaybackRate final {
        std::int32_t millionths{1'000'000};
        auto operator<=>(const GraphPlaybackRate &) const = default;
    };

    /** @brief Immutable snapshots retained by an instance; no raw dependency borrow
     * survives preparation. */
    struct GraphInstanceAssets final {
        std::shared_ptr<const AnimationGraphProgram> program;
        std::shared_ptr<const SkeletonAsset> skeleton;
        SkeletonAssetGeneration skeletonGeneration{}; /**< Exact generation issued with this pinned
                                                         skeleton publication. */
        std::span<const std::shared_ptr<const AnimationClipAsset>> clips;
        std::span<const std::shared_ptr<const AnimationParameterCurve>> curves{}; /**< Unique float bindings; pinned through reload. */
    };

    /** @brief Cold admitted limits for the same instance's action requests and
     * directed section work. */
    struct GraphActionLimits final {
        std::uint32_t requests{64};
        std::uint32_t queuedPerSlot{16};
        std::uint32_t transitionsPerTick{128};
    };

    struct AnimationEventConsumerTag;
    /** @brief Cold registered instance-local consumer identity; no callback or global queue service. */
    using AnimationEventConsumerId = Foundation::Detail::NonZeroId64<AnimationEventConsumerTag, AnimationErrors::IdentityInvalid>;

    /** @brief Exact semantic type/schema revision accepted by one consumer. */
    struct AnimationEventTypeBinding final {
        AnimationEventTypeId type{};
        std::uint32_t schemaRevision{1};
        bool operator==(const AnimationEventTypeBinding &) const = default;
    };

    /** @brief Captured cold subscription; Create copies this descriptor and every type binding before returning. */
    struct AnimationEventSubscription final {
        AnimationEventConsumerId consumer{};
        std::span<const AnimationEventTypeBinding> types{};
        std::uint32_t capacity{256};
    };
    /** @brief Explicit state-transition event source selection; generic pose-layer masks do not infer gameplay event policy. */
    enum class GraphTransitionEventPolicy : std::uint8_t {
        AllActive,
        SourceOnly,
        DestinationOnly,
        HighestContribution,
        SuppressWhileBlending,
        Count
    };

    /** @brief Independent finite notify limits, admitted together with the existing graph storage/work budget. */
    struct GraphClipEventSettings final {
        std::uint32_t maximumOccurrencesPerTick{4096};
        std::uint64_t maximumOperations{8ULL * 1024ULL * 1024ULL};
        std::span<const AnimationEventSubscription> subscriptions{};
        GraphTransitionEventPolicy transitions{GraphTransitionEventPolicy::HighestContribution};
        float minimumStateContribution{};
    };

    /** @brief Owner-assigned identity and finite storage/work admission, captured
     * at the control boundary. */
    struct GraphInstanceCreateContext final {
        AnimationInstanceHandle instance{};
        std::uint64_t maximumStorageBytes{256ULL * 1024ULL * 1024ULL};
        std::uint32_t maximumInstructions{AnimationGraphHardLimits::EvaluationInstructions};
        std::uint64_t maximumJointOperations{64ULL * 1024ULL * 1024ULL}; /**< Per-tick joint writes and bounded key-search visits. */
        AnimationClipLimits clipLimits{};
        CancellationToken cancellation{};
        std::uint64_t maximumControlOperations{8ULL * 1024ULL * 1024ULL}; /**< Whole-plan guard/reset/condition/event
                                                                             work before allocation. */
        GraphActionLimits actions{};
        GraphClipEventSettings clipEvents{};
        AnimationEvaluationDomain evaluationDomain{
            AnimationEvaluationDomain::Count}; /**< Adapters must forward the actual component domain when clips contain event metadata;
                                                  Count only preserves event-empty legacy instances. */
        bool extractRootMotion{};              /**< Explicit opt-in for an authoritative instance with one tracked skeleton root. */
    };

    /** @brief One attempted fixed tick; caller views are copied before execution
     * and never retained. */
    struct GraphEvaluationInput final {
        AnimationTickId tick{};
        AnimationTimeDelta delta{};
        GraphPlaybackRate rate{};
        std::span<const GraphParameterInput> parameters{}; /**< Defaults, curves, explicit scalars; triggers OR queued
                                                              events. */
        CancellationToken cancellation{};
        AnimationTime curveTime{}; /**< Exact authored curve time; independent of each
                                      clip's local playback cursor. */
    };

    /** @brief Committed immutable pose identities; failed attempts never change
     * these values. */
    struct GraphInstancePublication final {
        AnimationTickId tick{};
        PoseHandle previousPose{};
        PoseHandle currentPose{};
    };

    /** @brief Publication-scoped synchronization result for one exact
     * compiler-owned tree member.
     * @details Event eligibility is a filter for the eventual clip-notify producer;
     * it emits no notify itself. Inactive members have zero weight and never
     * advance. Marker fallback is explicit on active followers.
     */
    struct GraphBlendMemberObservation final {
        std::uint32_t occurrence{};
        GraphBlendSampleId sample{};
        GraphSyncGroupId group{};
        float weight{};
        AnimationTime sampleTime{};
        AnimationTimeDelta advance{};
        AnimationTimeDelta alignment{}; /**< Included in advance, but excluded from event emission
                                           when joining/re-aligning a group. */
        std::uint32_t boundaryCrossings{};
        AnimationTraversalDirection direction{AnimationTraversalDirection::Held};
        bool leader{};
        bool eventsEligible{};
        bool markerFallback{};
        bool operator==(const GraphBlendMemberObservation &) const = default;
    };

    /** @brief Allocation-free graph runtime failure vocabulary, independent of
     * diagnostic string ownership. */
    enum class GraphInstanceFailure : std::uint8_t {
        None,
        AdmissionRejected,
        Cancelled,
        Malformed,
        TypeMismatch,
        LimitExceeded,
        BindingMismatch,
        HandleMalformed,
        HandleStale,
        ThreadViolation,
        TickStale,
        StateInvalid,
        ClipFailure
    };

    /** @brief Immutable publication-scoped per-slot request and queue projection.
     */
    struct GraphActionSlotObservation final {
        GraphActionSlotId slot{};
        GraphActionHandle active{};
        GraphActionId action{};
        GraphActionSectionId section{};
        AnimationTime sampleTime{};
        float weight{};
        std::uint32_t queued{};
        bool operator==(const GraphActionSlotObservation &) const = default;
    };

    /** @brief Exact bounded hot-path outcome; successful commit also carries
     * publication evidence. */
    struct GraphInstanceOutcome final {
        GraphInstanceFailure failure{GraphInstanceFailure::None};
        AnimationClipFailureInfo clipFailure{};
        GraphInstancePublication publication{};

        [[nodiscard]] bool HasValue() const noexcept {
            return failure == GraphInstanceFailure::None;
        }

        [[nodiscard]] bool HasError() const noexcept {
            return !HasValue();
        }
    };

    /** @brief Projects a typed runtime failure into an owning diagnostic outside
     * frame-hot execution.
     * @param outcome Failed typed operation outcome.
     * @return Exact registered diagnostic; may allocate.
     * @pre outcome.HasError().
     */
    [[nodiscard]] Error DescribeGraphInstanceFailure(const GraphInstanceOutcome &outcome);

    namespace Detail {
        struct GraphInstanceState;
        struct GraphSceneCommitAccess;
    }  // namespace Detail

    /**
     * @brief Animation-owned graph execution and publication for one exact runtime
     * incarnation.
     * @details The host creates/replaces this owner at a control boundary, supplies
     * fixed ticks, invokes Evaluate, and calls Commit only after the complete tick
     * succeeds (otherwise Abort). All operations, destruction and moves belong to
     * the creating thread. Assets are retained immutable snapshots; reload requires
     * explicit replacement with a fresh instance generation. Consumers copy
     * committed local poses into their own storage; no borrowed pose pointer or
     * implicit lease escapes. The last two committed poses remain readable until
     * recycled by a later successful commit. Shutdown closes execution but
     * preserves existing publications. Evaluate/Commit/Abort/CopyPose/Shutdown
     * allocate nothing and perform no blocking I/O.
     */
    class AnimationGraphInstance final {
    public:
        /** @brief Prepares all runtime storage and pins exact compiled dependencies.
         * @param assets Immutable program, skeleton and exact clip snapshots.
         * @param context Host-assigned identity, cancellation and finite admission
         * limits.
         * @return Complete prepared owner or typed admission/binding/capacity
         * failure.
         * @pre Load/control boundary; never call from frame-hot execution.
         */
        [[nodiscard]] static Result<AnimationGraphInstance> Create(const GraphInstanceAssets &assets,
                                                                   const GraphInstanceCreateContext &context);
        /** @brief Prepares and atomically installs an explicit dependency reload at a
         * control boundary.
         * @param assets Exact replacement immutable snapshots.
         * @param context Same owner/component/slot and next non-wrapping instance
         * generation.
         * @return Success retires old pose handles; failure retains all old state and
         * publications. Cancellation of either the current owner or the incoming
         * candidate rejects the swap. A cancelled owner must be retired.
         * @pre Owner thread, no pending tick; may allocate, never call from frame-hot
         * evaluation.
         */
        [[nodiscard]] Result<void> Replace(const GraphInstanceAssets &assets, const GraphInstanceCreateContext &context);
        AnimationGraphInstance(const AnimationGraphInstance &) = delete;
        AnimationGraphInstance &operator=(const AnimationGraphInstance &) = delete;
        AnimationGraphInstance(AnimationGraphInstance &&) noexcept;
        AnimationGraphInstance &operator=(AnimationGraphInstance &&) noexcept;
        ~AnimationGraphInstance();

        /** @brief Stages one complete evaluation without publishing cursors,
         * parameters or poses.
         * @param input Attempted fixed tick and immutable typed inputs.
         * @return Success leaves a pending candidate; failure leaves committed state
         * unchanged.
         * @pre No candidate is already pending; tick strictly exceeds the last
         * committed tick.
         */
        [[nodiscard]] GraphInstanceOutcome Evaluate(const GraphEvaluationInput &input);
        /** @brief Atomically publishes a successfully staged tick after owner tick
         * preflight.
         * @param tick Exact pending tick.
         * @return Complete publication or cancellation/lifecycle/tick failure with no
         * commit.
         */
        [[nodiscard]] GraphInstanceOutcome Commit(AnimationTickId tick);
        /** @brief Discards a pending candidate; committed state is unchanged. */
        [[nodiscard]] GraphInstanceOutcome Abort();
        /** @brief Queues one coalesced one-tick trigger without allocation.
         * @param parameter Stable declared trigger identity; scalar and missing
         * identities are rejected.
         * @return Success or typed owner, lifecycle, identity or type diagnostic.
         * @details Successful Commit consumes queued triggers. Abort, failed
         * evaluation and cancelled Commit retain them. Queueing while a candidate is
         * pending is rejected. Explicit true input triggers apply only to that
         * attempted tick.
         */
        [[nodiscard]] GraphInstanceOutcome QueueTrigger(GraphParameterId parameter);

        /** @brief Stages one typed scalar override for the next committed tick.
         * @param parameter Declared float, boolean, or integer parameter and value.
         * @return Success or a typed owner, lifecycle, identity, type, or non-finite value failure.
         * @details The most recently accepted value for an ID overrides the invocation input. Failed attempts
         * retain the queue for retry. A successful commit consumes it. Trigger declarations use QueueTrigger.
         */
        [[nodiscard]] GraphInstanceOutcome QueueParameter(const GraphParameterInput &parameter);

        /** @brief Copies an immutable typed gameplay parameter block from an exact
         * committed pose publication.
         * @param publication Exact resident instance/slot/generation identity
         * returned by Commit.
         * @param output Complete caller-owned parameter storage; results are ordered
         * by stable parameter identity.
         * @return Success or typed owner, malformed/stale publication or size
         * diagnostic before any writes.
         * @details Both resident publications remain queryable, including after
         * Shutdown. Trigger values describe that publication only; the next
         * successful tick clears them unless another event is queued or explicitly
         * supplied.
         */
        [[nodiscard]] GraphInstanceOutcome CopyParameters(const PoseHandle &publication, std::span<GraphParameterInput> output) const;
        /** @brief Copies the graph's composed rigid motion for one exact resident pose.
         * @param publication Exact current or previous committed handle. @param output Receives the motion on success.
         * @return Typed owner, admission or residency outcome. Failure preserves output.
         * @details Requires explicit authoritative extraction at creation. The value carries no movement authority.
         */
        [[nodiscard]] GraphInstanceOutcome CopyRootMotion(const PoseHandle &publication, AnimationRootMotionDelta &output) const;
        /** @brief Copies the complete state lifecycle event block for an exact
         * resident committed publication.
         * @param publication Exact pose publication returned by Commit; both retained
         * publications are readable after Shutdown.
         * @param output Caller-owned capacity for the complete event block; larger
         * spans are permitted.
         * @param written Receives copied count on success; unchanged together with
         * output on failure.
         * @return Typed owner, stale/size/lifecycle outcome before any partial write.
         * No allocation or callback occurs.
         */
        [[nodiscard]] GraphInstanceOutcome CopyStateEvents(const PoseHandle &publication, std::span<GraphStateEvent> output,
                                                           std::uint32_t &written) const;

        /** @brief Admits a typed play intent and retained result record before the
         * next attempted tick.
         * @param request Exact immutable catalog action, optional section and queue
         * policy.
         * @return Registered nonwrapping handle or finite failure before admission.
         * @pre Owner thread and no pending evaluation. No allocation/I/O; intent
         * survives Abort.
         */
        [[nodiscard]] GraphActionCommandOutcome QueueAction(const GraphActionRequest &request);
        /** @brief Set a cinematic action's absolute section offset for the next evaluation.
         * @param handle Issued timeline action. @param offset Nonnegative time within its admitted section.
         * @return Typed stale, authority, bounds or lifecycle rejection before changing the requested sample.
         * @details Owner thread only. Sampling never traverses intervening notifies or gameplay root motion. */
        [[nodiscard]] GraphActionCommandOutcome SeekTimelineAction(GraphActionHandle handle, AnimationTime offset);
        /** @brief Records cancellation intent; consumption becomes durable only at
         * Commit.
         * @param handle Exact registered request. @param policy Cut or bounded
         * authored fade.
         * @return Typed owner/handle/admission outcome. No allocation or callback.
         */
        [[nodiscard]] GraphActionCommandOutcome CancelAction(GraphActionHandle handle,
                                                             GraphActionStopPolicy policy = GraphActionStopPolicy::BlendOut);
        /** @brief Exits the current or next declared loop region at its end boundary.
         * @param handle Exact registered nonterminal request. @return Typed outcome;
         * survives aborted attempts.
         */
        [[nodiscard]] GraphActionCommandOutcome ReleaseActionLoop(GraphActionHandle handle);
        /** @brief Releases a retained terminal record without modifying old immutable
         * pose snapshots.
         * @param handle Exact registered terminal handle. @return Typed
         * stale/not-terminal/owner outcome.
         */
        [[nodiscard]] GraphActionCommandOutcome ReleaseActionResult(GraphActionHandle handle);
        /** @brief Reads the exact owner request fact, including terminal Shutdown
         * cancellation.
         * @param handle Exact registered handle. @return Typed observation or
         * stale/owner failure. No allocation.
         */
        [[nodiscard]] GraphActionQueryOutcome QueryAction(GraphActionHandle handle) const;
        /** @brief Copies all slots from an exact resident pose publication into
         * caller storage.
         * @param publication Exact current/previous handle. @param output Capacity at
         * least program.ActionSlots().size().
         * @param written Complete count, zero on failure. @return Existing graph
         * owner/residency/capacity outcome.
         */
        [[nodiscard]] GraphInstanceOutcome CopyActionSlots(const PoseHandle &publication, std::span<GraphActionSlotObservation> output,
                                                           std::uint32_t &written) const;
        /** @brief Copies only requests that became terminal at this exact committed
         * tick; not clip notifies.
         * @param publication Exact current/previous handle. @param output
         * Caller-owned completion capacity.
         * @param written Complete count, zero on failure. @return Existing graph
         * owner/residency/capacity outcome.
         */
        [[nodiscard]] GraphInstanceOutcome CopyActionCompletions(const PoseHandle &publication, std::span<GraphActionObservation> output,
                                                                 std::uint32_t &written) const;

        /** @brief Copies committed clip occurrences from an exact resident pose publication without consuming them.
         * @param publication Current/previous exact pose handle. @param output Caller-owned occurrence storage.
         * @param written Complete count or zero on failure. @return Typed graph residency/owner/capacity outcome.
         * @post No queue mutation/allocation; repeated reads preserve exact IDs for downstream deduplication.
         */
        [[nodiscard]] GraphInstanceOutcome CopyClipEvents(const PoseHandle &publication, std::span<AnimationEventOccurrence> output,
                                                          std::uint32_t &written) const;
        /** @brief Removes a bounded prefix from one actual cold-subscribed owner queue exactly once.
         * @param consumer Registered consumer ID in this instance. @param output Caller-owned prefix storage.
         * @param written Actual removed count; zero on failure. @return Typed owner/registration/pending outcome.
         * @pre Owner thread, no pending candidate. Draining after Shutdown is allowed for previously committed values.
         * @post No callbacks/I/O/allocation; missing/stale consumer IDs never imply successful delivery.
         */
        [[nodiscard]] GraphInstanceOutcome DrainClipEvents(AnimationEventConsumerId consumer, std::span<AnimationEventOccurrence> output,
                                                           std::uint32_t &written);

        /** @brief Copies exact member weights/cursors/event eligibility from a
         * current or previous pose publication.
         * @param publication Exact resident pose publication handle.
         * @param output Caller-owned storage of at least
         * program.Memory().blendMembers entries.
         * @param written Receives complete member count; zero on failure.
         * @return Stable owner/handle/capacity failure or a complete immutable
         * snapshot.
         * @pre Called on the instance owner thread; performs no allocation.
         */
        [[nodiscard]] GraphInstanceOutcome CopyBlendMembers(const PoseHandle &publication, std::span<GraphBlendMemberObservation> output,
                                                            std::uint32_t &written) const;

        /** @brief Copies an exact resident immutable committed local pose.
         * @param pose Exact instance, recyclable slot and semantic generation.
         * @param output Caller-owned complete skeleton pose storage.
         * @return Success or typed stale/binding/size failure before any writes.
         */
        [[nodiscard]] GraphInstanceOutcome CopyPose(const PoseHandle &pose, std::span<Math::Transform> output) const;

        /** @brief Reads the model-space joint transform from an exact committed local pose.
         * @param pose Current or previous resident pose handle.
         * @param joint Stable skeleton-local joint identity.
         * @return Value matrix or a typed owner, handle, missing joint, or transform error.
         * @pre Invoke on the instance owner thread. Successful reads perform no allocation.
         */
        [[nodiscard]] Result<Math::Mat4> JointModelTransform(const PoseHandle &pose, JointId joint) const;

        /** @brief Reads the model-space attachment transform from an exact committed local pose.
         * @param pose Current or previous resident pose handle.
         * @param socket Stable skeleton-local socket identity.
         * @return Joint model matrix composed with the authored socket offset, or a typed query error.
         * @pre Invoke on the instance owner thread. Successful reads perform no allocation.
         */
        [[nodiscard]] Result<Math::Mat4> SocketModelTransform(const PoseHandle &pose, SkeletonSocketId socket) const;

        /** @brief Returns last committed metadata. @return Empty handles before the
         * first commit. */
        [[nodiscard]] GraphInstancePublication Publication() const noexcept;
        /** @brief Closes execution and discards candidates, retaining committed
         * copied-query storage.
         * @return Success or owner-thread failure; idempotent.
         */
        [[nodiscard]] GraphInstanceOutcome Shutdown();

    private:
        friend struct Detail::GraphSceneCommitAccess;
        /** @brief Validates and stages one exact declared parameter or trigger. */
        [[nodiscard]] GraphInstanceOutcome QueueParameterInput(const GraphParameterInput &parameter, bool trigger);
        /** @brief Evaluates with exclusive access granted by the Scene owner for the lifetime of one joined batch. */
        [[nodiscard]] GraphInstanceOutcome EvaluateExclusive(const GraphEvaluationInput &input,
                                                             const CancellationToken &publicationCancellation);
        /** @brief Performs every fallible admission before a Scene-owned global fixed-tick fence. */
        [[nodiscard]] GraphInstanceOutcome PrepareCommit(AnimationTickId tick);
        /** @brief Publishes one exclusively owned armed candidate; caller has committed the actual tick. */
        [[nodiscard]] GraphInstancePublication PublishPrepared() noexcept;
        explicit AnimationGraphInstance(std::unique_ptr<Detail::GraphInstanceState> state) noexcept;
        std::unique_ptr<Detail::GraphInstanceState> state_;
    };
}  // namespace Horo::Animation
