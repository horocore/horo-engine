#include "Horo/Physics/CharacterControllerContracts.h"

#include "../movement/CharacterSlopeInternal.h"
#include "../platform/CharacterPlatformAttachmentValidation.h"

#include <algorithm>
#include <cmath>
#include <type_traits>

namespace Horo::Character {
    namespace {
        constexpr auto KnownCollisionFlags = CharacterCollisionFlags::Sides | CharacterCollisionFlags::Ground |
                                             CharacterCollisionFlags::Ceiling | CharacterCollisionFlags::Step;
        constexpr float GroundDistanceToleranceMeters = 1.0e-5F;

        /** @brief Checks a finite unit vector against the public Character tolerance. */
        [[nodiscard]] bool IsUnit(const Math::Vec3 value) noexcept {
            return Math::IsFinite(value) &&
                   std::abs(static_cast<double>(Math::Dot(value, value)) - 1.0) <= CharacterUnitSquaredNormTolerance;
        }

        /** @brief Checks a finite unit quaternion without normalizing caller evidence. */
        [[nodiscard]] bool IsUnit(const Math::Quaternion value) noexcept {
            const double squaredNorm = static_cast<double>(value.x) * value.x + static_cast<double>(value.y) * value.y +
                                       static_cast<double>(value.z) * value.z + static_cast<double>(value.w) * value.w;
            return Math::IsFinite(value) && std::abs(squaredNorm - 1.0) <= CharacterUnitSquaredNormTolerance;
        }

        /** @brief Checks copied material identity and generation evidence. */
        [[nodiscard]] bool IsMaterialValid(const Physics::PhysicsQueryMaterial &material) noexcept {
            return material.asset.IsValid() && material.assetGeneration != 0 && material.slot.IsValid();
        }

        /** @brief Checks descriptor generation and paired world identities before field validation. */
        [[nodiscard]] Result<void> ValidateDescriptorWorlds(const CharacterControllerDescriptor &descriptor) {
            if (descriptor.sceneGeneration == 0 || !descriptor.characterWorld.IsValid() || !descriptor.physicsWorld.IsValid())
                return Result<void>::Failure(MakeError(CharacterErrors::WorldInvalid));
            return Result<void>::Success();
        }

        /** @brief Checks capsule and controller-space numeric basis fields. */
        [[nodiscard]] Result<void> ValidateDescriptorGeometry(const CharacterControllerDescriptor &descriptor) {
            if (const auto capsule = Physics::ValidatePhysicsShapeDescriptor(Physics::PhysicsShapeDescriptor{descriptor.capsule});
                capsule.HasError())
                return Result<void>::Failure(MakeError(CharacterErrors::DescriptorInvalid, "Controller capsule dimensions are invalid."));
            if (descriptor.crouchedCapsule.has_value()) {
                const auto &crouched = *descriptor.crouchedCapsule;
                if (Physics::ValidatePhysicsShapeDescriptor(Physics::PhysicsShapeDescriptor{crouched}).HasError() ||
                    crouched.radiusMeters != descriptor.capsule.radiusMeters ||
                    crouched.cylindricalHalfHeightMeters >= descriptor.capsule.cylindricalHalfHeightMeters)
                    return Result<void>::Failure(
                        MakeError(CharacterErrors::DescriptorInvalid, "Crouch requires the standing radius and a lower height."));
            }
            if (!Math::IsFinite(descriptor.collisionRootPosition) || !IsUnit(descriptor.up) || !Math::IsFinite(descriptor.gravity))
                return Result<void>::Failure(MakeError(CharacterErrors::DescriptorInvalid));
            return Result<void>::Success();
        }

        /** @brief Checks canonical collision and material identities. */
        [[nodiscard]] Result<void> ValidateDescriptorBindings(const CharacterControllerDescriptor &descriptor) {
            if (!descriptor.collisionProfile.IsValid() || !descriptor.queryChannel.IsValid() ||
                !IsMaterialValid(descriptor.defaultMaterial) || (descriptor.defaultSurface && !descriptor.defaultSurface->IsValid()))
                return Result<void>::Failure(MakeError(CharacterErrors::DescriptorInvalid));
            return Result<void>::Success();
        }

        /** @brief Checks finite non-negative controller tuning values. */
        [[nodiscard]] bool IsFiniteNonNegative(const float value) noexcept {
            return std::isfinite(value) && value >= 0;
        }

        /** @brief Checks controller scalar policy without changing capacity error precedence. */
        [[nodiscard]] Result<void> ValidateDescriptorPolicy(const CharacterControllerDescriptor &descriptor) {
            if (!std::isfinite(descriptor.skinWidthMeters) || descriptor.skinWidthMeters <= 0 ||
                !IsFiniteNonNegative(descriptor.minimumMoveDistanceMeters) || !IsFiniteNonNegative(descriptor.maximumStepHeightMeters) ||
                !IsFiniteNonNegative(descriptor.maximumSlopeDegrees) || descriptor.maximumSlopeDegrees > 90 ||
                !IsFiniteNonNegative(descriptor.jumpSpeedMetersPerSecond))
                return Result<void>::Failure(MakeError(CharacterErrors::DescriptorInvalid));
            if (!std::isfinite(CharacterGroundProbeDistance(descriptor.maximumStepHeightMeters, descriptor.skinWidthMeters)))
                return Result<void>::Failure(
                    MakeError(CharacterErrors::DescriptorInvalid, "Character step height and skin width overflow the ground probe."));
            if (descriptor.steepSlopePolicy != CharacterSteepSlopePolicy::Stop &&
                descriptor.steepSlopePolicy != CharacterSteepSlopePolicy::Slide)
                return Result<void>::Failure(MakeError(CharacterErrors::DescriptorInvalid));
            if (descriptor.platformLeaveVelocity > CharacterPlatformLeaveVelocityPolicy::Point)
                return Result<void>::Failure(MakeError(CharacterErrors::DescriptorInvalid));
            if (descriptor.maximumContacts == 0 || descriptor.maximumContacts > MaximumCharacterContacts)
                return Result<void>::Failure(MakeError(CharacterErrors::CapacityExceeded));
            return Result<void>::Success();
        }

        /** @brief Checks request tick and optional numeric intent before stance support. */
        [[nodiscard]] Result<void> ValidateRequestIntent(const CharacterMovementRequest &request) {
            if (request.tick == 0 || request.sequence == 0 ||
                (request.desiredVelocityMetersPerSecond.has_value() && !Math::IsFinite(*request.desiredVelocityMetersPerSecond)) ||
                (request.desiredHeading.has_value() && !IsUnit(*request.desiredHeading)))
                return Result<void>::Failure(MakeError(CharacterErrors::RequestInvalid));
            return Result<void>::Success();
        }

        /** @brief Checks source correlation and finite rigid travel without resolving the receiving controller. */
        [[nodiscard]] bool ValidRootIntent(const CharacterRootMotionIntent &intent) noexcept {
            return intent.source.simulationTick != 0 && intent.source.attempt != 0 && Math::IsFinite(intent.delta.translation) &&
                   IsUnit(intent.delta.rotation) && intent.translation <= CharacterRootTranslation::Override &&
                   intent.rotation <= CharacterRootRotation::Override;
        }

        /** @brief Checks detached root feedback before it can be stored in a locomotion publication. */
        [[nodiscard]] bool ValidRootFeedback(const CharacterRootMotionFeedback &feedback) noexcept {
            return feedback.source.simulationTick != 0 && feedback.source.attempt != 0 && Math::IsFinite(feedback.applied.translation) &&
                   IsUnit(feedback.applied.rotation) && Math::IsFinite(feedback.remaining.translation) &&
                   IsUnit(feedback.remaining.rotation);
        }

        /** @brief Checks that a stance discriminator is one of the supported typed values. */
        [[nodiscard]] Result<void> ValidateStance(const CharacterStanceIntent stance) {
            switch (stance) {
                using enum CharacterStanceIntent;
                case Keep:
                case Stand:
                case Crouch:
                    return Result<void>::Success();
            }
            return Result<void>::Failure(MakeError(CharacterErrors::OperationUnsupported));
        }

        /** @brief Validates copied child provenance and the effective material's declared source. */
        [[nodiscard]] bool IsSurfaceProvenanceValid(const std::optional<Physics::PhysicsShapeSubresourceId> &subshape,
                                                    const CharacterMaterialSource source) noexcept {
            return (!subshape.has_value() || subshape->IsValid()) &&
                   (source == CharacterMaterialSource::Query || source == CharacterMaterialSource::DescriptorFallback);
        }

        /** @brief Checks that fallback evidence names the captured descriptor's exact physical material. */
        [[nodiscard]] bool MatchesFallback(const Physics::PhysicsQueryMaterial &material, const CharacterMaterialSource source,
                                           const Physics::PhysicsQueryMaterial &fallback) noexcept {
            return source != CharacterMaterialSource::DescriptorFallback ||
                   (material.asset == fallback.asset && material.assetGeneration == fallback.assetGeneration &&
                    material.slot == fallback.slot);
        }

        /** @brief Checks the closed stance and shape-result vocabulary before publication. */
        [[nodiscard]] bool IsShapeStateValid(const Physics::PhysicsCapsuleShape capsule, const CharacterStance stance) noexcept {
            using enum CharacterStance;
            const bool knownStance = stance == Standing || stance == Crouched || stance == Custom;
            return knownStance && std::isfinite(capsule.radiusMeters) && capsule.radiusMeters > 0 &&
                   std::isfinite(capsule.cylindricalHalfHeightMeters) && capsule.cylindricalHalfHeightMeters > 0 &&
                   std::isfinite(capsule.radiusMeters + capsule.cylindricalHalfHeightMeters);
        }

        /** @brief A solver limit cannot carry unswept gravity pressure or an unknown diagnostic. */
        [[nodiscard]] bool IsTerminationValid(const CharacterMovementResult &result) noexcept {
            using enum CharacterMovementTermination;
            return result.termination == Complete || ((result.termination == IterationLimit || result.termination == ConstraintLimit) &&
                                                      result.gravityVelocityMetersPerSecond == Math::Vec3{});
        }

        /** @brief Checks the finite pose/velocity tuple independently of result diagnostics and optional shape changes. */
        [[nodiscard]] bool IsMovementPoseValid(const CharacterMovementResult &result) noexcept {
            return result.tick != 0 && result.sequence != 0 && Math::IsFinite(result.finalPosition) && IsUnit(result.finalHeading) &&
                   Math::IsFinite(result.achievedVelocityMetersPerSecond) && Math::IsFinite(result.gravityVelocityMetersPerSecond) &&
                   Math::IsFinite(result.platformCarriedDisplacement) && Math::IsFinite(result.platformLeaveVelocityMetersPerSecond) &&
                   IsUnit(result.up) && IsFiniteNonNegative(result.groundSlopeDegrees) && result.groundSlopeDegrees <= 180;
        }

        /** @brief Validates the closed transition vocabulary against the committed grounding fact. */
        [[nodiscard]] bool IsGroundTransitionValid(const CharacterMovementResult &result) noexcept {
            switch (result.groundTransition) {
                using enum CharacterGroundTransition;
                case None:
                    return true;
                case LeftGround:
                    return !result.grounded;
                case Landed:
                    return result.grounded;
            }
            return false;
        }

        /** @brief Checks movement metadata before flags, capacities and surface evidence. */
        [[nodiscard]] Result<void> ValidateResultMetadata(const CharacterMovementResult &result) {
            if (!IsTerminationValid(result))
                return Result<void>::Failure(MakeError(CharacterErrors::DescriptorInvalid));
            if (!IsMovementPoseValid(result))
                return Result<void>::Failure(MakeError(CharacterErrors::DescriptorInvalid, "Movement result metadata is invalid."));
            if (!IsGroundTransitionValid(result))
                return Result<void>::Failure(MakeError(CharacterErrors::DescriptorInvalid));
            if (result.shapeChange.has_value()) {
                using enum CharacterShapeChangeStatus;
                const auto &shape = *result.shapeChange;
                if (!IsShapeStateValid(shape.effectiveCapsule, shape.effectiveStance) ||
                    (shape.status != Applied && shape.status != Blocked && shape.status != Invalid))
                    return Result<void>::Failure(MakeError(CharacterErrors::DescriptorInvalid));
            }
            return Result<void>::Success();
        }

        /** @brief Checks collision bits and admitted contact/truncation bounds. */
        [[nodiscard]] Result<void> ValidateResultBounds(const CharacterMovementResult &result,
                                                        const CharacterControllerDescriptor &descriptor) {
            using FlagValue = std::underlying_type_t<CharacterCollisionFlags>;
            if ((static_cast<FlagValue>(result.collisions) & ~static_cast<FlagValue>(KnownCollisionFlags)) != 0)
                return Result<void>::Failure(MakeError(CharacterErrors::OperationUnsupported));
            if (result.contactCount > descriptor.maximumContacts || result.contactCount > result.contacts.size())
                return Result<void>::Failure(MakeError(CharacterErrors::CapacityExceeded));
            if (result.truncated && result.contactCount != descriptor.maximumContacts)
                return Result<void>::Failure(
                    MakeError(CharacterErrors::DescriptorInvalid, "Truncation requires a full admitted contact prefix."));
            return Result<void>::Success();
        }

        /** @brief Checks copied support provenance before any material dereference. */
        [[nodiscard]] bool IsGroundSurfaceValid(const CharacterMovementResult &result,
                                                const CharacterControllerDescriptor &descriptor) noexcept {
            return IsUnit(result.groundNormal) && result.groundMaterial.has_value() && IsMaterialValid(*result.groundMaterial) &&
                   result.groundShape.IsValid() && result.groundShape.world == descriptor.physicsWorld &&
                   IsSurfaceProvenanceValid(result.groundSubshape, result.groundMaterialSource) && Math::IsFinite(result.groundPoint) &&
                   MatchesFallback(*result.groundMaterial, result.groundMaterialSource, descriptor.defaultMaterial);
        }

        /** @brief Checks support separation and relative velocity independently of physical identity. */
        [[nodiscard]] bool IsGroundMotionValid(const CharacterMovementResult &result) noexcept {
            return Math::IsFinite(result.groundRelativeVelocityMetersPerSecond) && std::isfinite(result.groundDistanceMeters) &&
                   result.groundDistanceMeters >= 0.0F;
        }

        /** @brief Checks that no copied ground reference survives an airborne publication. */
        [[nodiscard]] bool HasNoGroundReference(const CharacterMovementResult &result) noexcept {
            return !result.groundMaterial.has_value() && !result.groundBody.has_value() && !result.groundShape.IsValid() &&
                   !result.groundSubshape.has_value() && result.groundMaterialSource == CharacterMaterialSource::Query &&
                   result.groundPoint == Math::Vec3{};
        }

        /** @brief Validates contact geometry independently of material and owner evidence. */
        [[nodiscard]] bool IsContactGeometryValid(const CharacterSurfaceContact &contact) noexcept {
            return Math::IsFinite(contact.point) && IsUnit(contact.normal) && std::isfinite(contact.penetrationDepthMeters) &&
                   contact.penetrationDepthMeters >= 0.0F;
        }

        /** @brief Checks the support identity, motion and slope evidence of a grounded result. */
        [[nodiscard]] Result<void> ValidateGroundedState(const CharacterMovementResult &result,
                                                         const CharacterControllerDescriptor &descriptor) {
            using FlagValue = std::underlying_type_t<CharacterCollisionFlags>;
            const bool hasGroundCollision =
                (static_cast<FlagValue>(result.collisions) & static_cast<FlagValue>(CharacterCollisionFlags::Ground)) != 0;
            if (!IsGroundSurfaceValid(result, descriptor) || !IsGroundMotionValid(result))
                return Result<void>::Failure(
                    MakeError(CharacterErrors::DescriptorInvalid, "Grounded result lacks valid surface evidence."));
            if (result.groundBody.has_value()) {
                if (const auto owner = Physics::ValidatePhysicsHandleOwner(*result.groundBody, descriptor.physicsWorld); owner.HasError())
                    return Result<void>::Failure(
                        MakeError(CharacterErrors::DescriptorInvalid, "Ground support body does not belong to the descriptor world."));
            }
            if (!hasGroundCollision)
                return Result<void>::Failure(
                    MakeError(CharacterErrors::DescriptorInvalid, "Grounded result lacks ground collision evidence."));
            if (const float expectedSlope = Detail::GroundSlopeDegrees(result.groundNormal, result.up);
                Math::Dot(result.groundNormal, result.up) <= 0.0F ||
                expectedSlope > descriptor.maximumSlopeDegrees + Detail::GroundSlopeToleranceDegrees ||
                std::abs(result.groundSlopeDegrees - expectedSlope) > Detail::GroundSlopeToleranceDegrees)
                return Result<void>::Failure(
                    MakeError(CharacterErrors::DescriptorInvalid, "Ground slope metadata does not match the support normal."));
            return Result<void>::Success();
        }

        /** @brief Checks that an airborne result does not retain stale support evidence. */
        [[nodiscard]] Result<void> ValidateAirborneState(const CharacterMovementResult &result) {
            if (!HasNoGroundReference(result) || !std::isfinite(result.groundDistanceMeters) ||
                std::abs(result.groundDistanceMeters) > GroundDistanceToleranceMeters ||
                !Math::IsFinite(result.groundRelativeVelocityMetersPerSecond) ||
                Math::LengthSquared(result.groundRelativeVelocityMetersPerSecond) >
                    GroundDistanceToleranceMeters * GroundDistanceToleranceMeters)
                return Result<void>::Failure(
                    MakeError(CharacterErrors::DescriptorInvalid, "Airborne result cannot claim ground support evidence."));
            return Result<void>::Success();
        }

        /** @brief Checks coherent grounded or airborne surface evidence. */
        [[nodiscard]] Result<void> ValidateGroundEvidence(const CharacterMovementResult &result,
                                                          const CharacterControllerDescriptor &descriptor) {
            if (result.grounded) {
                if (const auto grounded = ValidateGroundedState(result, descriptor); grounded.HasError())
                    return grounded;
            } else if (const auto airborne = ValidateAirborneState(result); airborne.HasError()) {
                return airborne;
            }
            if (result.platformAttached && !result.grounded)
                return Result<void>::Failure(
                    MakeError(CharacterErrors::DescriptorInvalid, "Platform attachment requires grounded evidence."));
            if (result.groundingRevalidationRequired && (result.grounded || result.platformAttached))
                return Result<void>::Failure(
                    MakeError(CharacterErrors::DescriptorInvalid, "Grounding revalidation cannot coexist with support state."));
            return Result<void>::Success();
        }

        /** @brief Validates one active contact against the descriptor's Physics world. */
        [[nodiscard]] Result<void> ValidateContact(const CharacterSurfaceContact &contact,
                                                   const CharacterControllerDescriptor &descriptor) {
            const auto expectedWorld = descriptor.physicsWorld;
            if (!contact.shape.IsValid() || contact.shape.world != expectedWorld)
                return Result<void>::Failure(
                    MakeError(CharacterErrors::DescriptorInvalid, "Contact shape does not belong to the descriptor world."));
            if (contact.body.has_value()) {
                const auto owner = Physics::ValidatePhysicsHandleOwner(*contact.body, expectedWorld);
                if (owner.HasError())
                    return Result<void>::Failure(
                        MakeError(CharacterErrors::DescriptorInvalid, "Contact body does not belong to the descriptor world."));
            }
            if (!IsContactGeometryValid(contact) || !IsMaterialValid(contact.material) ||
                !IsSurfaceProvenanceValid(contact.subshape, contact.materialSource) ||
                !MatchesFallback(contact.material, contact.materialSource, descriptor.defaultMaterial))
                return Result<void>::Failure(
                    MakeError(CharacterErrors::DescriptorInvalid, "Contact evidence contains invalid numeric or material data."));
            return Result<void>::Success();
        }

        /** @brief Checks the closed response vocabulary accepted by a Character sweep adapter. */
        [[nodiscard]] bool IsSweepResponseSupported(const Physics::PhysicsQueryResponse response) noexcept {
            return response == Physics::PhysicsQueryResponse::Overlap || response == Physics::PhysicsQueryResponse::Block;
        }

        /** @brief Validates one complete sweep request before adapter evidence is consumed. */
        [[nodiscard]] Result<void> ValidateSweepRequest(const CharacterSweepProbeRequest &request) {
            if (const auto owner =
                    ValidateCharacterControllerHandleOwner(request.controller, request.sceneGeneration, request.characterWorld);
                owner.HasError())
                return owner;
            if (!request.physicsWorld.IsValid() || !request.collisionProfile.IsValid() || !request.queryChannel.IsValid() ||
                !Math::IsFinite(request.position) || !IsUnit(request.up) || !IsUnit(request.direction) ||
                !std::isfinite(request.maximumDistanceMeters) || request.maximumDistanceMeters <= 0.0F)
                return Result<void>::Failure(MakeError(CharacterErrors::DescriptorInvalid, "Character sweep request is malformed."));
            if (const auto filter = ValidateCharacterCollisionSelectors(request.selectors, request.physicsWorld); filter.HasError())
                return filter;
            if (const auto capsule = Physics::ValidatePhysicsShapeDescriptor(Physics::PhysicsShapeDescriptor{request.capsule});
                capsule.HasError())
                return Result<void>::Failure(MakeError(CharacterErrors::DescriptorInvalid, "Character sweep capsule is invalid."));
            return Result<void>::Success();
        }

        /** @brief Checks bounded copied sweep geometry without inspecting any owner or material. */
        [[nodiscard]] bool IsSweepGeometryValid(const CharacterSweepHit &hit, const float maximumDistance) noexcept {
            return IsSweepResponseSupported(hit.response) && Math::IsFinite(hit.point) && IsUnit(hit.normal) &&
                   Math::IsFinite(hit.relativeVelocityMetersPerSecond) && std::isfinite(hit.distanceMeters) && hit.distanceMeters >= 0.0F &&
                   hit.distanceMeters <= maximumDistance;
        }

        /** @brief Check semantic evidence shape without looking up mutable project state. */
        bool IsSemanticEvidenceValid(const Physics::PhysicsSurfaceEvidence &evidence) noexcept {
            return evidence.surface.IsValid() && evidence.catalogRevision != 0 && evidence.mappingGeneration != 0 &&
                   evidence.catalogFingerprint != Sha256Digest{};
        }

        /** @brief Validates one copied hit against the request's exact world and travel bound. */
        [[nodiscard]] Result<void> ValidateSweepHit(const CharacterSweepHit &hit, const CharacterSweepProbeRequest &request) {
            if (!hit.shape.IsValid() || hit.shape.world != request.physicsWorld)
                return Result<void>::Failure(
                    MakeError(CharacterErrors::DescriptorInvalid, "Character sweep hit shape does not belong to the request world."));
            if (hit.body.has_value()) {
                if (const auto owner = Physics::ValidatePhysicsHandleOwner(*hit.body, request.physicsWorld); owner.HasError())
                    return Result<void>::Failure(
                        MakeError(CharacterErrors::DescriptorInvalid, "Character sweep hit body does not belong to the request world."));
            }
            if ((hit.layer && !hit.layer->IsValid()) || (hit.profile && !hit.profile->IsValid()) ||
                (request.selectors.requiredLayer && !hit.layer) || (request.selectors.requiredProfile && !hit.profile))
                return Result<void>::Failure(
                    MakeError(CharacterErrors::DescriptorInvalid, "Character sweep hit lacks valid selector evidence."));
            if (hit.surface && !IsSemanticEvidenceValid(*hit.surface))
                return Result<void>::Failure(MakeError(CharacterErrors::DescriptorInvalid, "Character sweep surface evidence is invalid."));
            if (!IsSweepGeometryValid(hit, request.maximumDistanceMeters))
                return Result<void>::Failure(MakeError(CharacterErrors::DescriptorInvalid, "Character sweep hit evidence is malformed."));
            if ((hit.subshape.has_value() && !hit.subshape->IsValid()) || (hit.material.has_value() && !IsMaterialValid(*hit.material)))
                return Result<void>::Failure(
                    MakeError(CharacterErrors::DescriptorInvalid, "Character sweep hit material or authored child is malformed."));
            return Result<void>::Success();
        }
    }  // namespace

    /** @copydoc ValidateCharacterCollisionSelectors */
    Result<void> ValidateCharacterCollisionSelectors(const CharacterCollisionSelectors &selectors, const Physics::PhysicsWorldId world) {
        if (!world.IsValid() || (selectors.requiredLayer && !selectors.requiredLayer->IsValid()) ||
            (selectors.requiredProfile && !selectors.requiredProfile->IsValid()))
            return Result<void>::Failure(MakeError(CharacterErrors::DescriptorInvalid, "Character collision selectors are malformed."));
        if (selectors.excludedBody)
            return Physics::ValidatePhysicsHandleOwner(*selectors.excludedBody, world);
        return Result<void>::Success();
    }

    /** @copydoc CharacterWorldId::Create */
    Result<CharacterWorldId> CharacterWorldId::Create(const std::uint64_t value) {
        if (value == 0)
            return Result<CharacterWorldId>::Failure(MakeError(CharacterErrors::WorldInvalid));
        return Result<CharacterWorldId>::Success(CharacterWorldId{value});
    }

    /** @copydoc CharacterWorldId::Value */
    std::uint64_t CharacterWorldId::Value() const noexcept {
        return value_;
    }

    /** @copydoc CharacterWorldId::IsValid */
    bool CharacterWorldId::IsValid() const noexcept {
        return value_ != 0;
    }

    /** @copydoc ValidateCharacterControllerHandleOwner */
    Result<void> ValidateCharacterControllerHandleOwner(const CharacterControllerHandle &handle,
                                                        const std::uint64_t expectedSceneGeneration, const CharacterWorldId expectedWorld) {
        if (expectedSceneGeneration == 0 || !expectedWorld.IsValid())
            return Result<void>::Failure(MakeError(CharacterErrors::WorldInvalid));
        if (!handle.IsValid())
            return Result<void>::Failure(MakeError(CharacterErrors::HandleMalformed));
        if (handle.sceneGeneration != expectedSceneGeneration || handle.world != expectedWorld)
            return Result<void>::Failure(MakeError(CharacterErrors::HandleWorldMismatch));
        return Result<void>::Success();
    }

    /** @copydoc ValidateCharacterControllerDescriptor */
    Result<void> ValidateCharacterControllerDescriptor(const CharacterControllerDescriptor &descriptor) {
        if (const auto worlds = ValidateDescriptorWorlds(descriptor); worlds.HasError())
            return worlds;
        if (const auto filter = ValidateCharacterCollisionSelectors(descriptor.selectors, descriptor.physicsWorld); filter.HasError())
            return filter;
        if (const auto geometry = ValidateDescriptorGeometry(descriptor); geometry.HasError())
            return geometry;
        if (const auto bindings = ValidateDescriptorBindings(descriptor); bindings.HasError())
            return bindings;
        return ValidateDescriptorPolicy(descriptor);
    }

    /** @copydoc ValidateCharacterOverlapProbeResult */
    Result<void> ValidateCharacterOverlapProbeResult(const CharacterOverlapProbeResult &result) {
        if (!Math::IsFinite(result.recoveryDisplacement))
            return Result<void>::Failure(MakeError(CharacterErrors::PlacementInvalid, "Overlap recovery displacement must be finite."));
        if (result.overlapCount == 0) {
            if (Math::LengthSquared(result.recoveryDisplacement) > Math::DefaultEpsilon * Math::DefaultEpsilon)
                return Result<void>::Failure(
                    MakeError(CharacterErrors::PlacementInvalid, "A clear overlap probe cannot provide a recovery displacement."));
            return Result<void>::Success();
        }
        if (Math::LengthSquared(result.recoveryDisplacement) <= Math::DefaultEpsilon * Math::DefaultEpsilon)
            return Result<void>::Failure(
                MakeError(CharacterErrors::OverlapRecoveryFailed, "Overlapping geometry did not provide a depenetration displacement."));
        return Result<void>::Success();
    }

    /** @copydoc ValidateCharacterSweepProbeResult */
    Result<void> ValidateCharacterSweepProbeResult(const CharacterSweepProbeResult &result, const CharacterSweepProbeRequest &request) {
        if (const auto requestValidation = ValidateSweepRequest(request); requestValidation.HasError())
            return requestValidation;
        if (result.hitCount > result.hits.size())
            return Result<void>::Failure(MakeError(CharacterErrors::CapacityExceeded, "Character sweep exceeded its fixed hit bound."));
        if (result.truncated && result.hitCount != result.hits.size())
            return Result<void>::Failure(
                MakeError(CharacterErrors::DescriptorInvalid, "Character sweep truncation requires a full retained hit prefix."));
        for (std::uint32_t index = 0; index < result.hitCount; ++index) {
            if (const auto hit = ValidateSweepHit(result.hits[index], request); hit.HasError())
                return hit;
        }
        if (result.truncated)
            return Result<void>::Failure(
                MakeError(CharacterErrors::CapacityExceeded, "Incomplete sweep evidence cannot certify conservative Character travel."));
        return Result<void>::Success();
    }

    /** @copydoc ValidateCharacterTransformPublication */
    Result<void> ValidateCharacterTransformPublication(const CharacterTransformPublication &publication,
                                                       const std::uint64_t expectedSceneGeneration,
                                                       const CharacterWorldId expectedCharacterWorld) {
        if (const auto owner =
                ValidateCharacterControllerHandleOwner(publication.controller, expectedSceneGeneration, expectedCharacterWorld);
            owner.HasError())
            return owner;
        if (publication.authority != CharacterTransformAuthority::CharacterController)
            return Result<void>::Failure(MakeError(CharacterErrors::OperationUnsupported, "Unknown Character transform authority."));
        if (publication.publicationRevision == 0 || !Math::IsFinite(publication.position) || !IsUnit(publication.heading) ||
            !IsUnit(publication.up) || (publication.platformAttached && !publication.grounded) ||
            (publication.groundingRevalidationRequired && (publication.grounded || publication.platformAttached)))
            return Result<void>::Failure(MakeError(CharacterErrors::PlacementInvalid, "Character transform publication is incoherent."));
        return Result<void>::Success();
    }

    /** @copydoc ValidateCharacterTeleportRequest */
    Result<void> ValidateCharacterTeleportRequest(const CharacterTeleportRequest &request, const std::uint64_t expectedSceneGeneration,
                                                  const CharacterWorldId expectedWorld) {
        if (const auto owner = ValidateCharacterControllerHandleOwner(request.controller, expectedSceneGeneration, expectedWorld);
            owner.HasError())
            return owner;
        if (request.tick == 0 || !Math::IsFinite(request.targetPosition) || !IsUnit(request.targetHeading))
            return Result<void>::Failure(
                MakeError(CharacterErrors::RequestInvalid, "Teleport requires a positive tick, finite position and unit heading."));
        return Result<void>::Success();
    }

    /** @copydoc ValidateCharacterMovementRequest */
    Result<void> ValidateCharacterMovementRequest(const CharacterMovementRequest &request, const std::uint64_t expectedSceneGeneration,
                                                  const CharacterWorldId expectedWorld) {
        if (auto owner = ValidateCharacterControllerHandleOwner(request.controller, expectedSceneGeneration, expectedWorld);
            owner.HasError())
            return owner;
        if (const auto intent = ValidateRequestIntent(request); intent.HasError())
            return intent;
        if (request.rootMotion.has_value() && !ValidRootIntent(*request.rootMotion))
            return Result<void>::Failure(MakeError(CharacterErrors::RequestInvalid));
        return ValidateStance(request.stance);
    }

    namespace {
        /** @brief Distinguish absent support meaning, query meaning and explicit descriptor policy. */
        bool IsSemanticSourceValid(const std::optional<Physics::PhysicsSurfaceEvidence> &evidence, CharacterSemanticSurfaceSource source,
                                   const std::optional<Physics::SurfaceMaterialId> &fallback) noexcept {
            using enum Horo::Character::CharacterSemanticSurfaceSource;
            if (!evidence)
                return source == None;
            if (!IsSemanticEvidenceValid(*evidence))
                return false;
            if (source == Query)
                return true;
            return source == DescriptorDefault && fallback == evidence->surface;
        }

        /** @brief Validate independent semantic and slide state without inferring support from physical IDs. */
        Result<void> ValidateSemanticMovement(const CharacterMovementResult &result, const CharacterControllerDescriptor &descriptor) {
            if (result.surfaceAvailability > CharacterSurfaceAvailability::Available ||
                !IsSemanticSourceValid(result.groundSurface, result.groundSurfaceSource, descriptor.defaultSurface))
                return Result<void>::Failure(MakeError(CharacterErrors::DescriptorInvalid));
            if (result.groundSurface && (!result.grounded || result.surfaceAvailability != CharacterSurfaceAvailability::Available))
                return Result<void>::Failure(MakeError(CharacterErrors::DescriptorInvalid));
            if (result.sliding && (result.grounded || descriptor.steepSlopePolicy != CharacterSteepSlopePolicy::Slide))
                return Result<void>::Failure(MakeError(CharacterErrors::DescriptorInvalid));
            return Result<void>::Success();
        }

        /** @brief Validate retained semantic contact and optional measured inbound velocity. */
        Result<void> ValidateContactSemantics(const CharacterMovementResult &result, const CharacterControllerDescriptor &descriptor) {
            for (std::uint32_t index{}; index < result.contactCount; ++index) {
                const auto &contact = result.contacts[index];
                if (const auto valid = ValidateContact(contact, descriptor); valid.HasError())
                    return valid;
                if (!IsSemanticSourceValid(contact.surface, contact.surfaceSource, descriptor.defaultSurface))
                    return Result<void>::Failure(MakeError(CharacterErrors::DescriptorInvalid));
                if (contact.impactVelocityMetersPerSecond && !Math::IsFinite(*contact.impactVelocityMetersPerSecond))
                    return Result<void>::Failure(MakeError(CharacterErrors::DescriptorInvalid));
            }
            return Result<void>::Success();
        }
    }  // namespace

    /** @copydoc ValidateCharacterMovementResult */
    Result<void> ValidateCharacterMovementResult(const CharacterMovementResult &result, const CharacterControllerDescriptor &descriptor) {
        if (const auto descriptorValidation = ValidateCharacterControllerDescriptor(descriptor); descriptorValidation.HasError())
            return descriptorValidation;
        if (auto owner = ValidateCharacterControllerHandleOwner(result.controller, descriptor.sceneGeneration, descriptor.characterWorld);
            owner.HasError())
            return owner;
        if (const auto metadata = ValidateResultMetadata(result); metadata.HasError())
            return metadata;
        if (result.rootMotion.has_value() && !ValidRootFeedback(*result.rootMotion))
            return Result<void>::Failure(MakeError(CharacterErrors::RequestInvalid));
        if (const auto bounds = ValidateResultBounds(result, descriptor); bounds.HasError())
            return bounds;
        if (const auto ground = ValidateGroundEvidence(result, descriptor); ground.HasError())
            return ground;
        if (const auto attachment = Detail::ValidateCharacterPlatformAttachment(result, descriptor); attachment.HasError())
            return attachment;
        if (const auto semantic = ValidateSemanticMovement(result, descriptor); semantic.HasError())
            return semantic;
        return ValidateContactSemantics(result, descriptor);
    }

    /** @copydoc ValidateCharacterLocomotionSnapshot */
    Result<void> ValidateCharacterLocomotionSnapshot(const CharacterLocomotionSnapshot &snapshot,
                                                     const CharacterControllerDescriptor &descriptor) {
        if (const auto descriptorValidation = ValidateCharacterControllerDescriptor(descriptor); descriptorValidation.HasError())
            return descriptorValidation;
        if (const auto owner =
                ValidateCharacterControllerHandleOwner(snapshot.controller, descriptor.sceneGeneration, descriptor.characterWorld);
            owner.HasError())
            return owner;
        if (const auto filter = ValidateCharacterCollisionSelectors(snapshot.selectors, descriptor.physicsWorld); filter.HasError())
            return filter;
        if (!IsShapeStateValid(snapshot.capsule, snapshot.stance))
            return Result<void>::Failure(MakeError(CharacterErrors::DescriptorInvalid));
        if (snapshot.movement.shapeChange.has_value()) {
            const auto &shape = *snapshot.movement.shapeChange;
            if (snapshot.stance != shape.effectiveStance || snapshot.capsule.radiusMeters != shape.effectiveCapsule.radiusMeters ||
                snapshot.capsule.cylindricalHalfHeightMeters != shape.effectiveCapsule.cylindricalHalfHeightMeters)
                return Result<void>::Failure(MakeError(CharacterErrors::DescriptorInvalid));
        }
        if (snapshot.stateRevision == 0)
            return Result<void>::Failure(MakeError(CharacterErrors::PlacementInvalid, "Locomotion state revision is invalid."));
        if (const auto movement = ValidateCharacterMovementResult(snapshot.movement, descriptor); movement.HasError())
            return movement;
        if (const auto transform =
                ValidateCharacterTransformPublication(snapshot.transform, descriptor.sceneGeneration, descriptor.characterWorld);
            transform.HasError())
            return transform;
        if (snapshot.movement.controller != snapshot.controller || snapshot.transform.controller != snapshot.controller ||
            snapshot.movement.tick != snapshot.tick || snapshot.transform.sourceTick != snapshot.tick ||
            snapshot.movement.finalPosition != snapshot.transform.position ||
            snapshot.movement.finalHeading != snapshot.transform.heading || snapshot.movement.up != snapshot.transform.up ||
            snapshot.movement.grounded != snapshot.transform.grounded ||
            snapshot.movement.platformAttached != snapshot.transform.platformAttached ||
            snapshot.movement.groundingRevalidationRequired != snapshot.transform.groundingRevalidationRequired)
            return Result<void>::Failure(
                MakeError(CharacterErrors::PlacementInvalid, "Locomotion state and transform publication do not match."));
        return Result<void>::Success();
    }

    /** @copydoc BuildCharacterGroundSurfaceFact */
    Result<std::optional<CharacterGroundSurfaceFact>> BuildCharacterGroundSurfaceFact(const CharacterLocomotionSnapshot &snapshot,
                                                                                      const CharacterControllerDescriptor &descriptor) {
        if (const auto valid = ValidateCharacterLocomotionSnapshot(snapshot, descriptor); valid.HasError())
            return Result<std::optional<CharacterGroundSurfaceFact>>::Failure(valid.ErrorValue());
        const auto &movement = snapshot.movement;
        if (!movement.grounded)
            return Result<std::optional<CharacterGroundSurfaceFact>>::Success(std::nullopt);
        CharacterGroundSurfaceFact fact{.controller = snapshot.controller,
                                        .tick = snapshot.tick,
                                        .sequence = movement.sequence,
                                        .stateRevision = snapshot.stateRevision,
                                        .publicationRevision = snapshot.transform.publicationRevision,
                                        .support = {.body = movement.groundBody,
                                                    .shape = movement.groundShape,
                                                    .point = movement.groundPoint,
                                                    .normal = movement.groundNormal,
                                                    .material = *movement.groundMaterial,
                                                    .penetrationDepthMeters =
                                                        std::max(0.0F, descriptor.skinWidthMeters - movement.groundDistanceMeters),
                                                    .subshape = movement.groundSubshape,
                                                    .materialSource = movement.groundMaterialSource,
                                                    .surface = movement.groundSurface,
                                                    .surfaceSource = movement.groundSurfaceSource},
                                        .achievedVelocityMetersPerSecond = movement.achievedVelocityMetersPerSecond};
        return Result<std::optional<CharacterGroundSurfaceFact>>::Success(fact);
    }
}  // namespace Horo::Character
