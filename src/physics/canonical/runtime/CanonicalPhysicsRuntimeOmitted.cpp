#include "CanonicalPhysicsRuntime.h"
#include "Horo/Physics/PhysicsErrors.h"

namespace Horo::Physics::Detail {
    /** @brief No native ownership exists in an omitted canonical composition. */
    struct CanonicalSceneBodyBatchState {};

    CanonicalSceneBodyBatch::CanonicalSceneBodyBatch(std::shared_ptr<CanonicalSceneBodyBatchState> state) noexcept
        : state_(std::move(state)) {}

    CanonicalSceneBodyBatch::~CanonicalSceneBodyBatch() = default;
    CanonicalSceneBodyBatch::CanonicalSceneBodyBatch(CanonicalSceneBodyBatch &&) noexcept = default;
    CanonicalSceneBodyBatch &CanonicalSceneBodyBatch::operator=(CanonicalSceneBodyBatch &&) noexcept = default;

    /** @copydoc CanonicalSceneBodyBatch::Handles */
    std::span<const BodyHandle> CanonicalSceneBodyBatch::Handles() const noexcept {
        return {};
    }

    /** @copydoc CanonicalSceneBodyBatch::Shapes */
    std::span<const ShapeHandle> CanonicalSceneBodyBatch::Shapes() const noexcept {
        return {};
    }

    /** @copydoc CanonicalSceneBodyBatch::Constraints */
    std::span<const ConstraintHandle> CanonicalSceneBodyBatch::Constraints() const noexcept {
        return {};
    }

    /** @copydoc CanonicalSceneBodyBatch::IsPending */
    bool CanonicalSceneBodyBatch::IsPending() const noexcept {
        return false;
    }

    /** @copydoc CanonicalSceneBodyBatch::ValidatePublication */
    Result<void> CanonicalSceneBodyBatch::ValidatePublication() const {
        return Result<void>::Failure(MakeError(PhysicsErrors::CapabilityUnavailable));
    }

    /** @copydoc CanonicalSceneBodyBatch::PrepareConstraints */
    Result<void> CanonicalSceneBodyBatch::PrepareConstraints(std::span<const PhysicsConstraintDescriptor>) const {
        return Result<void>::Failure(MakeError(PhysicsErrors::CapabilityUnavailable));
    }

    /** @copydoc CanonicalSceneBodyBatch::PrepareRetirement */
    Result<void> CanonicalSceneBodyBatch::PrepareRetirement(std::span<const BodyHandle>, std::span<const ShapeHandle>,
                                                            std::span<const ConstraintHandle>) const {
        return Result<void>::Failure(MakeError(PhysicsErrors::CapabilityUnavailable));
    }

    /** @copydoc CanonicalSceneBodyBatch::RetiredConstraints */
    std::span<const ConstraintHandle> CanonicalSceneBodyBatch::RetiredConstraints() const noexcept {
        return {};
    }

    /** @copydoc CanonicalSceneBodyBatch::Publish */
    bool CanonicalSceneBodyBatch::Publish() const noexcept {
        return false;
    }

    /** @copydoc PrepareCanonicalSceneBodies */
    Result<CanonicalSceneBodyBatch> PrepareCanonicalSceneBodies(CanonicalWorldHandle, PhysicsWorldId,
                                                                std::span<const PhysicsSceneBodyDescriptor>,
                                                                std::span<const PhysicsSceneGroupShape>,
                                                                std::span<const PhysicsSceneGroupBody>,
                                                                std::span<const StateDetail::ConstructionRecipeLease>) {
        return Result<CanonicalSceneBodyBatch>::Failure(MakeError(PhysicsErrors::CapabilityUnavailable));
    }

    /** @copydoc HasPendingCanonicalSceneBodies */
    bool HasPendingCanonicalSceneBodies(CanonicalWorldHandle) noexcept {
        return false;
    }

    /** @copydoc CancelPendingCanonicalSceneBodies */
    void CancelPendingCanonicalSceneBodies(CanonicalWorldHandle) noexcept {}

    /** @copydoc ProjectCanonicalDebug */
    CanonicalDebugProjection ProjectCanonicalDebug(const CanonicalWorldHandle, const PhysicsDebugBudget &) {
        return {};
    }

    /** @copydoc CreateCanonicalRuntime */
    Result<CanonicalRuntimeHandle> CreateCanonicalRuntime(const CanonicalFailurePoint) {
        return Result<CanonicalRuntimeHandle>::Failure(
            MakeError(PhysicsErrors::CapabilityUnavailable, "Canonical Physics was omitted from this product composition."));
    }

    /** @copydoc DestroyCanonicalRuntime */
    void DestroyCanonicalRuntime(const CanonicalRuntimeHandle) noexcept {}

    /** @copydoc CreateCanonicalWorld */
    Result<CanonicalWorldHandle> CreateCanonicalWorld(const CanonicalRuntimeHandle, const PhysicsWorldSettings &,
                                                      const CanonicalFailurePoint, const PhysicsWorldSimulationBinding &) {
        return Result<CanonicalWorldHandle>::Failure(
            MakeError(PhysicsErrors::CapabilityUnavailable, "Canonical Physics was omitted from this product composition."));
    }

    /** @copydoc DestroyCanonicalWorld */
    void DestroyCanonicalWorld(const CanonicalWorldHandle) noexcept {}

    /** @copydoc CreateCanonicalSceneShape */
    Result<ShapeHandle> CreateCanonicalSceneShape(const CanonicalWorldHandle, const PhysicsWorldId, const PhysicsShapeDescriptor &,
                                                  const StateDetail::ConstructionRecipeLease *) {
        return Result<ShapeHandle>::Failure(
            MakeError(PhysicsErrors::CapabilityUnavailable, "Canonical Physics was omitted from this product composition."));
    }

    /** @copydoc CreateCanonicalSceneCompoundShape */
    Result<ShapeHandle> CreateCanonicalSceneCompoundShape(const CanonicalWorldHandle, const PhysicsWorldId,
                                                          const std::span<const PhysicsSceneShapeInstance>,
                                                          const StateDetail::ConstructionRecipeLease *) {
        return Result<ShapeHandle>::Failure(
            MakeError(PhysicsErrors::CapabilityUnavailable, "Canonical Physics was omitted from this product composition."));
    }

    /** @copydoc CreateCanonicalSceneBody */
    Result<BodyHandle> CreateCanonicalSceneBody(const CanonicalWorldHandle, const PhysicsWorldId, const PhysicsSceneBodyDescriptor &) {
        return Result<BodyHandle>::Failure(
            MakeError(PhysicsErrors::CapabilityUnavailable, "Canonical Physics was omitted from this product composition."));
    }

    /** @copydoc ResolveCanonicalBodyMutation */
    Result<PhysicsBodyDescriptor> ResolveCanonicalBodyMutation(const CanonicalWorldHandle, const PhysicsWorldId,
                                                               const PhysicsBodyMutation &) {
        return Result<PhysicsBodyDescriptor>::Failure(MakeError(PhysicsErrors::CapabilityUnavailable));
    }

    /** @copydoc ApplyCanonicalBodyMutation */
    Result<void> ApplyCanonicalBodyMutation(const CanonicalWorldHandle, const PhysicsWorldId, const PhysicsBodyMutation &) {
        return Result<void>::Failure(MakeError(PhysicsErrors::CapabilityUnavailable));
    }

    /** @copydoc ReadCanonicalSceneBodyPolicy */
    Result<PhysicsBodyDescriptor> ReadCanonicalSceneBodyPolicy(const CanonicalWorldHandle, const PhysicsWorldId, const BodyHandle) {
        return Result<PhysicsBodyDescriptor>::Failure(MakeError(PhysicsErrors::CapabilityUnavailable));
    }

    /** @copydoc PrepareCanonicalStaticTile */
    Result<CanonicalSceneBodyBatch> PrepareCanonicalStaticTile(CanonicalWorldHandle, StaticTilePlan &) {
        return Result<CanonicalSceneBodyBatch>::Failure(MakeError(PhysicsErrors::CapabilityUnavailable));
    }

    /** @copydoc ConfigureCanonicalJointVelocityDrive */
    Result<void> ConfigureCanonicalJointVelocityDrive(CanonicalWorldHandle, ConstraintHandle, std::optional<PhysicsJointVelocityDrive>) {
        return Result<void>::Failure(MakeError(PhysicsErrors::CapabilityUnavailable));
    }

    /** @copydoc ConfigureCanonicalJointBreak */
    Result<void> ConfigureCanonicalJointBreak(CanonicalWorldHandle, ConstraintHandle, std::optional<PhysicsJointBreakLimits>) {
        return Result<void>::Failure(MakeError(PhysicsErrors::CapabilityUnavailable));
    }

    /** @copydoc CompleteCanonicalJointBreaks */
    Result<void> CompleteCanonicalJointBreaks(CanonicalWorldHandle, const PhysicsFixedTickInput &, float,
                                              std::vector<PhysicsJointBreakEvent> &, const CanonicalRetirementSink &) {
        return Result<void>::Failure(MakeError(PhysicsErrors::CapabilityUnavailable));
    }

    /** @copydoc ApplyCanonicalPush */
    Result<std::uint32_t> ApplyCanonicalPush(CanonicalWorldHandle, const Character::Detail::CharacterPushFrame &, std::uint32_t, float) {
        return Result<std::uint32_t>::Failure(MakeError(PhysicsErrors::CapabilityUnavailable));
    }

    /** @copydoc ReadCanonicalSceneBodyReconciliation */
    Result<PhysicsBodyReconciliation> ReadCanonicalSceneBodyReconciliation(const CanonicalWorldHandle, const PhysicsWorldId,
                                                                           const BodyHandle) {
        return Result<PhysicsBodyReconciliation>::Failure(MakeError(PhysicsErrors::CapabilityUnavailable));
    }

    /** @copydoc ReadCanonicalSceneActivation */
    Result<PhysicsActivationObservation> ReadCanonicalSceneActivation(const CanonicalWorldHandle, const PhysicsWorldId) {
        return Result<PhysicsActivationObservation>::Failure(MakeError(PhysicsErrors::CapabilityUnavailable));
    }

    /** @copydoc CanonicalSceneEntity */
    std::uint64_t CanonicalSceneEntity(const CanonicalWorldHandle, const BodyHandle) noexcept {
        return 0;
    }

    /** @copydoc SetCanonicalSceneEntity */
    void SetCanonicalSceneEntity(const CanonicalWorldHandle, const BodyHandle, const std::uint64_t) noexcept {}

    /** @copydoc FindCanonicalNonFiniteBody */
    std::optional<CanonicalNonFiniteBody> FindCanonicalNonFiniteBody(const CanonicalWorldHandle, const bool, std::size_t &) noexcept {
        return std::nullopt;
    }

    /** @copydoc CanonicalQueryFixtureUsesBodyHandle */
    bool CanonicalQueryFixtureUsesBodyHandle(const CanonicalWorldHandle, const BodyHandle) noexcept {
        return false;
    }

    /** @copydoc QuarantineCanonicalSceneBody */
    void QuarantineCanonicalSceneBody(const CanonicalWorldHandle, const BodyHandle, const CanonicalRetirementSink &) noexcept {}

    /** @copydoc InjectCanonicalNonFiniteBodyForTesting */
    bool InjectCanonicalNonFiniteBodyForTesting(const CanonicalWorldHandle, const BodyHandle, const float, const std::uint8_t,
                                                const bool) noexcept {
        return false;
    }

    /** @copydoc CreateCanonicalSceneConstraint */
    Result<ConstraintHandle> CreateCanonicalSceneConstraint(const CanonicalWorldHandle, const PhysicsWorldId,
                                                            const PhysicsConstraintDescriptor &) {
        return Result<ConstraintHandle>::Failure(
            MakeError(PhysicsErrors::CapabilityUnavailable, "Canonical Physics was omitted from this product composition."));
    }

    /** @copydoc DestroyCanonicalSceneConstraint */
    Result<void> DestroyCanonicalSceneConstraint(const CanonicalWorldHandle, const ConstraintHandle) {
        return Result<void>::Failure(
            MakeError(PhysicsErrors::CapabilityUnavailable, "Canonical Physics was omitted from this product composition."));
    }

    /** @copydoc ReadCanonicalSceneJointState */
    Result<PhysicsJointState> ReadCanonicalSceneJointState(const CanonicalWorldHandle, const ConstraintHandle) {
        return Result<PhysicsJointState>::Failure(
            MakeError(PhysicsErrors::CapabilityUnavailable, "Canonical Physics was omitted from this product composition."));
    }

    /** @copydoc CreateCanonicalQueryFixture */
    Result<PhysicsQueryFixture> CreateCanonicalQueryFixture(const CanonicalWorldHandle, const PhysicsWorldId,
                                                            const PhysicsQueryFixtureDescriptor &,
                                                            const StateDetail::ConstructionRecipeLease *) {
        return Result<PhysicsQueryFixture>::Failure(
            MakeError(PhysicsErrors::CapabilityUnavailable, "Canonical Physics was omitted from this product composition."));
    }

    /** @copydoc DestroyCanonicalQueryFixture */
    Result<void> DestroyCanonicalQueryFixture(const CanonicalWorldHandle, const PhysicsQueryFixture &) {
        return Result<void>::Failure(
            MakeError(PhysicsErrors::CapabilityUnavailable, "Canonical Physics was omitted from this product composition."));
    }

    /** @copydoc ExecuteCanonicalQuery */
    Result<PhysicsQueryResult> ExecuteCanonicalQuery(const CanonicalWorldHandle, const PhysicsQueryDescriptor &,
                                                     const std::span<PhysicsQueryHit>) {
        return Result<PhysicsQueryResult>::Failure(
            MakeError(PhysicsErrors::CapabilityUnavailable, "Canonical Physics was omitted from this product composition."));
    }

    /** @copydoc StepCanonicalWorld */
    Result<CanonicalStepOutcome> StepCanonicalWorld(const CanonicalWorldHandle, const float, const std::uint64_t,
                                                    const CanonicalContactSink) {
        return Result<CanonicalStepOutcome>::Failure(
            MakeError(PhysicsErrors::CapabilityUnavailable, "Canonical Physics was omitted from this product composition."));
    }

    /** @copydoc InvokeCanonicalContactCallbackForTesting */
    bool InvokeCanonicalContactCallbackForTesting(const CanonicalWorldHandle, const PhysicsQueryFixture &, const PhysicsQueryFixture &,
                                                  const std::uint64_t, const CanonicalContactSink, const CanonicalContactTestOptions) {
        return false;
    }

    /** @copydoc SubmitCanonicalDiagnosticForTesting */
    void SubmitCanonicalDiagnosticForTesting(const CanonicalWorldHandle, const CanonicalDiagnosticKind, const std::string_view) noexcept {}

    /** @copydoc InvokeCanonicalDiagnosticCallbackForTesting */
    void InvokeCanonicalDiagnosticCallbackForTesting(const CanonicalWorldHandle, const CanonicalDiagnosticKind, const std::string_view) {}

    /** @copydoc InspectCanonicalResources */
    CanonicalResourceCounts InspectCanonicalResources(const CanonicalRuntimeHandle) noexcept {
        return {};
    }

    /** @copydoc ValidateCanonicalContinuousCollision */
    Result<void> ValidateCanonicalContinuousCollision(CanonicalWorldHandle, const PhysicsContinuousCollisionPolicy &) {
        return Result<void>::Failure(MakeError(PhysicsErrors::CapabilityUnavailable));
    }

    /** @copydoc ApplyCanonicalContinuousCollision */
    Result<void> ApplyCanonicalContinuousCollision(CanonicalWorldHandle, const PhysicsContinuousCollisionPolicy &) {
        return Result<void>::Failure(MakeError(PhysicsErrors::CapabilityUnavailable));
    }

    /** @copydoc ReadCanonicalContinuousCollision */
    Result<PhysicsContinuousCollisionObservation> ReadCanonicalContinuousCollision(CanonicalWorldHandle) {
        return Result<PhysicsContinuousCollisionObservation>::Failure(MakeError(PhysicsErrors::CapabilityUnavailable));
    }
}  // namespace Horo::Physics::Detail
