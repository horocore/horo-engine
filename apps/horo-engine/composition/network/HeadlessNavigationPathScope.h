#pragma once

/** @file HeadlessNavigationPathScope.h
 * @brief Private authoritative Gameplay path grant over the installed immutable cooked provider.
 */
#include "Horo/AI/EnvironmentQueryNavigation.h"
#include "Horo/Animation/AnimationGraph.h"
#include "Horo/Foundation/Sha256.h"
#include "Horo/Gameplay/GameplayNavigationContext.h"
#include "Horo/Navigation/NavigationCrowdAvoidance.h"
#include "Horo/Navigation/NavigationCrowdDiagnostics.h"
#include "Horo/Navigation/NavigationCrowdRelevance.h"
#include "Horo/Navigation/NavigationCrowdSnapshot.h"
#include "Horo/Runtime/Scene/SceneIdentity.h"
#include "NetworkProductComposition.h"

namespace Horo::Runtime {
    class RuntimeSceneView;
    class SceneAnimationRuntime;
}  // namespace Horo::Runtime

namespace Horo::AI {
    class AiRuntimeCapability;
    class AiTaskContinuation;
}  // namespace Horo::AI

namespace Horo::Navigation {
    struct NavigationCrowdQualification;
    struct NavigationVelocityPublication;
}  // namespace Horo::Navigation

namespace Horo::Application::Internal {
    struct HeadlessNavigationPathPolicy;
    struct HeadlessNavigationActorPolicy;
    struct HeadlessNavigationMotionPolicy;
    struct ProjectSceneNavigationSelection;
    struct ProjectSceneNavigationWorld;
    class ScenePhysicsHost;
    class SceneAiNavigationActor;

    /** @brief Portable terminal result evidence with no process-local handles. */
    struct HeadlessReplayNavigationResult final {
        std::uint64_t sequence{};
        std::optional<Navigation::NavigationPathStatus> status;
        std::optional<Navigation::NavigationPathStopReason> stopReason;
        std::size_t points{};
        Sha256Digest digest;
    };

    /** @brief One bounded Navigation publication captured with its execution contract. */
    struct HeadlessReplayNavigation final {
        static constexpr std::size_t MaximumResults = 32;
        Sha256Digest profile;
        std::uint64_t tick{};
        std::uint64_t topology{};
        bool fixedOwner{};
        std::array<HeadlessReplayNavigationResult, MaximumResults> results{};
        std::size_t count{};
        bool truncated{};
    };

    /** @brief Owns the exact static world pin and module scope through terminal query retirement. */
    class HeadlessNavigationPathScope final {
    public:
        ~HeadlessNavigationPathScope();
        /** @brief Sets up one module's explicit registered filter against the already activated Scene world.
         * @param world Installed owner and its canonical coordinator. It outlives this scope.
         * @param selection The admitted cooked project policy.
         * @param policy Explicit filter/deadline settings. @param scene Exact private Scene incarnation.
         * @param moduleId The one selected native principal for this authoritative world.
         * @param tacticalQueries Whether the scene admits an independent tactical caller.
         * @param crowd Optional exact qualified crowd evidence for the replay profile.
         * @return Prepared scope with initial observation, or original typed admission error.
         */
        [[nodiscard]] static Result<std::unique_ptr<HeadlessNavigationPathScope>> Create(
            ProjectSceneNavigationWorld &world, const ProjectSceneNavigationSelection &selection,
            const HeadlessNavigationPathPolicy &policy, Runtime::SceneRuntimeId scene, std::string_view moduleId, bool tacticalQueries,
            const Navigation::NavigationCrowdQualification *crowd);

        /** @brief Borrows the only module scope bound to the exact published static world. */
        [[nodiscard]] const std::shared_ptr<Gameplay::GameplayNavigationContext> &Context() const noexcept;
        /** @brief Prepares the selected actors and registers distinct callers before the first fixed tick. */
        [[nodiscard]] Result<void> PrepareActors(ScenePhysicsHost &physics, const Runtime::RuntimeSceneView &scene,
                                                 std::span<const HeadlessNavigationActorPolicy> selected);
        /** @brief Opens the exact fixed-tick observation used by staged and active motion. */
        void BeginMotionTick(std::uint64_t tick, float stepSeconds) noexcept;
        /** @brief Resolves the exact AI task and its prepared Scene actor at decision intent dispatch. */
        [[nodiscard]] Result<void> AdmitMotion(const Runtime::RuntimeSceneView &scene, const HeadlessNavigationMotionPolicy &policy,
                                               AI::AiRuntimeCapability ai, AI::AiTaskContinuation task,
                                               Navigation::NavigationMovementRequest request, std::uint64_t tick,
                                               Runtime::SceneAnimationRuntime *animation);
        /** @brief Submits safe Navigation motion before the native Character step. */
        [[nodiscard]] Result<void> SubmitMotion(const Runtime::RuntimeSceneView &scene, const HeadlessNavigationMotionPolicy &policy);
        /** @brief Dispatches detached crowd work after decision intents and ahead of gameplay and Animation. */
        [[nodiscard]] Result<void> DispatchMotion(const Runtime::RuntimeSceneView &scene, const HeadlessNavigationMotionPolicy &policy,
                                                  const JobSystem &jobs, const CancellationToken &cancellation);
        /** @brief Polls the exact tick once and submits ready motion or a bounded stop. */
        void PublishMotion(const Runtime::RuntimeSceneView &scene, const HeadlessNavigationMotionPolicy &policy,
                           const CancellationToken &cancellation);
        /** @brief Reads pressure counters only for the exact committed owner tick. */
        [[nodiscard]] std::optional<HeadlessCrowdPressure> CrowdPressure(std::uint64_t tick) const noexcept;
        /** @brief Reads the exact committed tick's aggregate crowd measurements. */
        [[nodiscard]] std::optional<HeadlessCrowdMetrics> CrowdMetrics(std::uint64_t tick) const noexcept;
        /** @brief Projects bounded diagnostic rows for the live capture on demand. */
        [[nodiscard]] Result<Navigation::NavigationCrowdDebugSnapshot> CrowdDebug(std::uint64_t tick,
                                                                                  Navigation::NavigationCrowdDebugLimits limits) const;
        /** @brief Retains achieved motion after native publication, or discards an aborted attempt. */
        void ObserveMotion(std::uint64_t tick);
        void DiscardMotionFeedback() noexcept;
        /** @brief Commits terminal results and refreshes the native scope on the fixed owner lane. */
        [[nodiscard]] Result<void> CommitAtFixedTick(std::uint64_t tick, HeadlessReplayNavigation *replay = nullptr);
        /** @brief Grants tactical tests access to this exact world and its bounded path caller. */
        [[nodiscard]] std::optional<AI::QueryNavigationAccess> ReadQueryAccess(std::uint64_t tick) const noexcept;
        /** @brief Dispatches only after gameplay has submitted from the same fixed owner lane.
         * @param tick Exact fixed tick. @param cancellation Fixed-attempt cancellation scope.
         */
        void DispatchAtFixedTick(std::uint64_t tick, const CancellationToken &cancellation) const;
        /** @brief Closes native admission before the Scene provider retires. */
        void Revoke() noexcept;
        /** @brief Polls existing coordinator fences without blocking or publishing late results. */
        [[nodiscard]] Result<bool> PollRetirement() const;

    private:
        struct CrowdTick;

        struct ReplayProfile final {
            Sha256Digest digest;
            bool fixedOwner{};
        };

        struct Actor final {
            std::unique_ptr<SceneAiNavigationActor> owner;
            std::optional<Navigation::NavigationAgentOwner> target;
            std::optional<Animation::GraphParameterId> motionStartTrigger;
            Navigation::NavigationCrowdCadence cadence;
            Navigation::NavigationCrowdWork crowdWork{Navigation::NavigationCrowdWork::Avoidance};
            std::uint64_t cadenceTick{};
            std::uint64_t crowdWaitingSince{};
        };

        /** @brief Updates per-registration optional work and withdraws pending work at suspension. */
        [[nodiscard]] Result<void> ApplyCrowdCadence(const Runtime::RuntimeSceneView &scene, const HeadlessNavigationMotionPolicy &policy);
        /** @brief Records aggregate capture facts only for a host that enables the observer. */
        void RetainCrowdDiagnostics(const Navigation::NavigationCrowdSnapshot &capture) noexcept;
        /** @brief Counts only results accepted through Character's normal admission. */
        void ObserveCrowdPublication(const Navigation::NavigationVelocityPublication &publication) noexcept;
        [[nodiscard]] Result<Navigation::NavigationMovementObservation> ObserveActor(
            const Runtime::RuntimeSceneView &scene, const HeadlessNavigationMotionPolicy &policy, const SceneAiNavigationActor &actor,
            std::optional<Navigation::NavigationAgentOwner> target) const;
        /** @brief Binds the caller's solver envelope to the exact captured actor and tick. */
        [[nodiscard]] Result<Navigation::NavigationMovementObservation> ObserveMotionInput(
            const Runtime::RuntimeSceneView &scene, const HeadlessNavigationMotionPolicy &policy, const Actor &actor,
            const Navigation::NavigationCrowdSnapshot &capture, Navigation::NavigationAvoidanceRequest &limits) const;
        /**
         * @brief Captures authoritative Character and crowd facts for the exact owner tick.
         * @return A verified snapshot, an internal no-work result after a BestEffort capture provider or capacity fault
         *         is delivered to the affected current tasks, or a fatal capture error.
         */
        [[nodiscard]] Result<Navigation::NavigationCrowdSnapshot> CaptureMotion(const Runtime::RuntimeSceneView &scene,
                                                                                const HeadlessNavigationMotionPolicy &policy);
        /** @brief Resolves the exact actor and fresh observation before admitting a detached result. */
        void PublishCrowdResult(const Runtime::RuntimeSceneView &scene, const HeadlessNavigationMotionPolicy &policy, std::size_t agent,
                                const Navigation::NavigationAvoidanceOutcome &outcome);
        /** @brief Publishes any scheduled holds through the same exact-tick Character admission. */
        void PublishDeferredHolds(const Runtime::RuntimeSceneView &scene, const HeadlessNavigationMotionPolicy &policy);
        /** @brief Withdraws this tick's detached jobs and any unconsumed per-actor requests. */
        void DiscardCrowdTick() noexcept;
        HeadlessNavigationPathScope(std::shared_ptr<Navigation::NavigationWorldLifecycle> lifecycle,
                                    Navigation::NavigationCoordinator &coordinator,
                                    Navigation::NavigationWorldActivationDescriptor activation,
                                    Navigation::NavigationOutcomeProvenance source, Navigation::NavigationAgentRegistry &agents,
                                    std::vector<Navigation::NavigationPathCaller> callers,
                                    std::optional<Navigation::NavigationPathSubmission> tacticalPolicy,
                                    std::shared_ptr<Gameplay::GameplayNavigationContext> context,
                                    const ReplayProfile &replayProfile) noexcept;

        std::shared_ptr<Navigation::NavigationWorldLifecycle> lifecycle_;
        Navigation::NavigationCoordinator &coordinator_;
        Navigation::NavigationWorldActivationDescriptor activation_;
        Navigation::NavigationOutcomeProvenance source_;
        Navigation::NavigationAgentRegistry &agents_;
        std::vector<Navigation::NavigationPathCaller> callers_;
        std::optional<Navigation::NavigationPathSubmission> tacticalPolicy_;
        bool revoked_{};
        std::vector<Actor> actors_;
        std::vector<Navigation::NavigationCrowdMotionSample> samples_;
        std::unique_ptr<CrowdTick> crowdTick_;
        Navigation::NavigationCrowdDebugSource crowdDebug_;
        std::optional<HeadlessCrowdMetrics> crowdMetrics_;
        std::uint64_t motionTick_{};
        float motionStep_{};
        std::shared_ptr<Gameplay::GameplayNavigationContext> context_;
        ReplayProfile replayProfile_;
    };
}  // namespace Horo::Application::Internal
