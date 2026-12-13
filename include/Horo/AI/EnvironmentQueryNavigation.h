#pragma once

/** @file EnvironmentQueryNavigation.h
 * @brief Tactical surface generation and reachability through Navigation-owned results.
 */

#include "Horo/AI/EnvironmentQueryExecution.h"
#include "Horo/Navigation/NavigationCoordinator.h"

namespace Horo::AI {
    /** @brief Captured Navigation-owned samples in provider order, paired with their exact coordinate frame. */
    struct QueryNavigationSurfaceSource final {
        const Navigation::NavigationSamplePositionResult &samples;
        Navigation::NavigationOutcomeProvenance source;
        Math::WorldCoordinate64 origin;
    };

    /** @brief Projects a bounded Navigation sampling result into canonical EQS points in the provider's stable order.
     * @param surface Already completed Navigation sampling, pinned to the captured input root and origin.
     * @param current Host-authorized current Navigation publication.
     * @param output Bounded destination. Its provenance revision must match the captured Navigation snapshot token.
     * @return Batch with counted invalid coordinates, or a typed failure without modifying output.
     * @details Truncated results and invalid distance or polygon ordering are rejected. Non-finite or overflowing positions are discarded.
     * The adapter does not schedule provider work or retain either publication.
     */
    [[nodiscard]] Result<QueryGenerationResult> GenerateQueryNavigationSurface(const QueryNavigationSurfaceSource &surface,
                                                                               const Navigation::NavigationPathPublication &current,
                                                                               const QueryGeneratorOutput &output);

    /** @brief Evaluates one point against a detached static provider using the runtime reachability and cost semantics. */
    [[nodiscard]] Result<QueryTestSample> EvaluateBuiltinPointNavigationPath(const Navigation::INavigationQueryBackend &backend,
                                                                             Navigation::NavigationPathRequest request, QueryStageId stage,
                                                                             Math::WorldCoordinate64 start,
                                                                             Math::WorldCoordinate64 destination,
                                                                             const CancellationToken &cancellation);

    /** @brief One exclusive best-effort path request consumed by an EQS host adapter.
     * @details The host supplies exact Navigation coordinates, caller authority and pinned revisions.
     * All methods use the coordinator owner lane. The world is borrowed for submission only.
     * The host dispatches/commits Navigation phases and collects retired work before provider shutdown.
     */
    class QueryNavigationProbe final {
    public:
        /** @brief Binds the existing Navigation owner without allocating a scheduler.
         * @param coordinator Host-owned coordinator issuing revocable path access.
         */
        explicit QueryNavigationProbe(Navigation::NavigationCoordinator &coordinator) noexcept;
        explicit QueryNavigationProbe(Navigation::NavigationCoordinator::PathRequests requests) noexcept;
        QueryNavigationProbe(const QueryNavigationProbe &) = delete;
        QueryNavigationProbe &operator=(const QueryNavigationProbe &) = delete;
        /** @brief Abandons any retained result reservation without waiting for provider work. */
        ~QueryNavigationProbe();

        /** @brief Submits a bounded path test without dispatching or publishing inline.
         * @param world Exact active Navigation world. @param stage Authored EQS test identity.
         * @param submission Owned request, revisions, caller and deadlines. @param tick Admission tick.
         * @return True owns one request, false means capacity backpressure, or an exact typed error.
         * @details Cancellation before or during admission returns QueryCancelled without retaining a reservation.
         */
        [[nodiscard]] Result<bool> Start(const Navigation::NavigationWorldLifecycle &world, QueryStageId stage,
                                         Navigation::NavigationPathSubmission submission, std::uint64_t tick);

        /** @brief Reads one already owner-published result at BlackboardSync.
         * @param current Host-authorized current Navigation publication.
         * @return Empty while idle or pending, one reachability/cost sample, or an exact typed error.
         * @details Submission cancellation before consumption discards even a published path and reports QueryCancelled.
         * Partial/budget-limited paths are incomparable. A proven unreachable path is false.
         * A reachable path supplies true and its finite non-negative traversal cost.
         */
        [[nodiscard]] Result<std::optional<QueryTestSample>> Poll(const Navigation::NavigationPathPublication &current);
        /** @brief Abandons the result reservation and cancels work without waiting. */
        void Cancel() noexcept;

    private:
        /** @brief Checks current host authority before attempting to consume a request. */
        [[nodiscard]] bool IsCurrent(const Navigation::NavigationPathPublication &current) const noexcept;
        Navigation::NavigationCoordinator::PathRequests requests_;
        CancellationToken worldCancellation_;
        CancellationToken callerCancellation_;
        Navigation::NavigationWorldActivationDescriptor activation_;
        Navigation::NavigationOutcomeProvenance source_;
        Navigation::NavigationPathCaller caller_;
        Navigation::NavRequestHandle pending_;
        QueryStageId stage_;
    };

    /** @brief Current owner-lane path grant for one committed Scene. All borrowed state is call-scoped. */
    struct QueryNavigationAccess final {
        const Navigation::NavigationWorldLifecycle &world;
        Navigation::NavigationCoordinator::PathRequests requests;
        Navigation::NavigationPathPublication publication;
        Navigation::NavigationPathCaller caller;
        Navigation::NavigationFilterId filter;
        Navigation::NavigationQueryRequirement requirement;
        std::uint64_t deadlineTicks{};
        Math::WorldCoordinate64 origin{}; /**< Global position of provider-local zero at publication.source.originRevision. */
    };

    /** @brief Supplies Navigation authority only while the exact Scene owner's query phases are active. */
    class IQueryNavigationOwner {
    public:
        virtual ~IQueryNavigationOwner() = default;
        [[nodiscard]] virtual std::optional<QueryNavigationAccess> ReadQueryNavigation(const Runtime::RuntimeSceneView &scene,
                                                                                       Runtime::EntityRef querier) const noexcept = 0;
    };

    /** @brief Pins a cooked Navigation surface stage to the current scene and provider publication. */
    [[nodiscard]] Result<LivePointQueryGenerator> CaptureBuiltinNavigationSurfaceGenerator(
        const EnvironmentQueryPlan &plan, const QuerySchemaRegistry &registry, const Runtime::RuntimeSceneView &scene,
        Runtime::EntityRef querier, const QueryExecutionInputs &inputs, const QueryExecutionSettings &settings,
        const IQueryNavigationOwner &owner);

    /** @brief Admits a cooked Navigation surface query with optional local point tests. */
    [[nodiscard]] Result<std::unique_ptr<QueryExecution>> AdmitBuiltinNavigationSurfaceQuery(
        const EnvironmentQueryPlan &plan, const QuerySchemaRegistry &registry, const Runtime::RuntimeSceneView &scene,
        Runtime::EntityRef querier, QueryExecutionInputs inputs, QueryExecutionSettings settings, const IQueryNavigationOwner &owner);

    /** @brief Admits the native path test through the existing asynchronous Navigation coordinator. */
    [[nodiscard]] Result<std::unique_ptr<QueryExecution>> AdmitBuiltinPointNavigationQuery(
        const EnvironmentQueryPlan &plan, const QuerySchemaRegistry &registry, const Runtime::RuntimeSceneView &scene,
        Runtime::EntityRef querier, QueryExecutionInputs inputs, QueryExecutionSettings settings, const IQueryNavigationOwner &owner);

    /** @brief Prepares one bounded asynchronous Navigation stage. */
    [[nodiscard]] Result<PreparedPointQueryTest> PrepareBuiltinPointNavigationTest(
        const EnvironmentQueryPlan &plan, const QuerySchemaRegistry &registry, const Runtime::RuntimeSceneView &scene,
        Runtime::EntityRef querier, const QueryExecutionInputs &inputs, const QueryExecutionSettings &settings,
        const IQueryNavigationOwner &owner, const LivePointQueryGenerator *live = nullptr);
}  // namespace Horo::AI
