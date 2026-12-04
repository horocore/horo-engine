#pragma once
/** @file VfxGpuSimulation.h
 * @brief Immutable GPU VFX work, renderer-issued preparation and native submission acknowledgement contracts.
 */
#include "Horo/Foundation/Result.h"
#include "Horo/Runtime/Render/RenderSubmission.h"
#include "Horo/Runtime/Render/VfxGpuFrameValues.h"

#include <cstdint>
#include <memory>
#include <span>

namespace Horo::Render {
    namespace VfxGpuSimulationErrors {
        extern const ErrorCodeDescriptor InvalidPreparation;
        extern const ErrorCodeDescriptor ArithmeticUnsafe;
    }  // namespace VfxGpuSimulationErrors

    /** @brief Checks the shared scalar observation policy without querying a backend or allocating resources.
     * @param descriptor Authored or cooked observation policy, including explicit disabled values.
     * @param recordCapacity Available source capacity; preparation passes the actual admitted initial particle count.
     * @param customFloatStreams Declared custom stream count; schema one cannot observe custom streams.
     * @return True for a known, bounded policy. Capability admission and reserved memory remain separate authorities.
     */
    [[nodiscard]] bool IsValidVfxGpuReadbackPolicy(const VfxGpuReadbackDescriptor &descriptor, std::uint32_t recordCapacity,
                                                   std::uint32_t customFloatStreams = 0) noexcept;

    /** @brief Returns the single canonical physical state inventory size for a valid pending-step bound.
     * @param descriptor Cold metadata with maximumPendingSteps in [1,64].
     * @return N+2 (one immutable host-upload seed plus N+1 writable device-local states), or zero for an invalid bound.
     * @details Seed inventory index zero is never a GPU destination, including on unified-memory backends.
     */
    [[nodiscard]] constexpr std::uint32_t VfxGpuStateBufferCount(const VfxGpuSimulationDescriptor &descriptor) noexcept {
        return descriptor.maximumPendingSteps > 0 && descriptor.maximumPendingSteps <= 64 ? descriptor.maximumPendingSteps + 2 : 0;
    }

    /** @brief Cold initialization copied by frontend preparation; borrowed spans never survive that synchronous call. */
    struct VfxGpuSimulationPreparation final {
        VfxGpuSimulationDescriptor descriptor;
        std::span<const std::uint32_t> initialWords;
        std::span<const std::uint32_t> forceWords;
    };

    /** @brief Native submission facts, deliberately separate from graph encoding and presentation outcome. */
    enum class VfxGpuSubmissionState : std::uint8_t {
        Accepted,
        Completed,
        RejectedUnsubmitted,
        CancelledUnsubmitted,
        SubmissionUncertain,
        DeviceLost
    };

    /** @brief Backend journal output drained on the render owner, only from actual native commit/queue submission authority. */
    struct NativeGpuVfxStepReceipt final {
        VfxGpuStepIdentity step;
        VfxGpuSubmissionState state{VfxGpuSubmissionState::RejectedUnsubmitted};
        RenderTimelinePoint submission;
    };

    /** @brief Frontend-validated owner-drained acknowledgement; default construction conveys no issued authority. */
    class GpuVfxStepAcknowledgement final {
    public:
        GpuVfxStepAcknowledgement() = default;

        /** @brief Checks the existing frontend-incarnation authority marker. @return False for defaults or revoked issuers. */
        [[nodiscard]] bool IsLive() const noexcept {
            return !authority_.expired();
        }

        /** @brief Reads the exact source/candidate step identity. @return Immutable acknowledged step. */
        [[nodiscard]] const VfxGpuStepIdentity &Step() const noexcept {
            return step_;
        }

        /** @brief Reads the actual native submission boundary outcome. @return Explicit submitted/terminal state. */
        [[nodiscard]] VfxGpuSubmissionState State() const noexcept {
            return state_;
        }

        /** @brief Reads frontend-validated issued timeline evidence. @return Actual accepted native point, never graph-encoding evidence.
         */
        [[nodiscard]] RenderTimelinePoint Submission() const noexcept {
            return submission_;
        }

    private:
        friend class RenderFrontend;
        VfxGpuStepIdentity step_;
        VfxGpuSubmissionState state_{VfxGpuSubmissionState::RejectedUnsubmitted};
        RenderTimelinePoint submission_;
        std::weak_ptr<const Detail::VfxFrontendState> authority_;
    };

    /** @brief Recomputes a conservative finite arithmetic envelope from actual initial/force words and explicit step bounds.
     * @param preparation Complete cold source; only arithmetic.maximumSteps/maximumDeltaSeconds are accepted as input limits.
     * @return Derived safe bounds or a typed rejection before native activation; declared derived magnitudes are never trusted.
     */
    [[nodiscard]] Result<VfxGpuArithmeticEnvelope> ComputeVfxGpuArithmeticEnvelope(const VfxGpuSimulationPreparation &preparation);
    /** @brief Hashes both exact initialization/force word streams plus every scalar semantic descriptor/key/schema field.
     * @param preparation Cold complete source; initializationDigest itself is excluded, and host padding is never hashed.
     * @return Canonical little-endian word/metadata digest, without allocating or admitting resources.
     */
    [[nodiscard]] Sha256Digest ComputeVfxGpuInitializationDigest(const VfxGpuSimulationPreparation &preparation) noexcept;
    /** @brief Checks one exact-next-tick candidate against immutable semantic/range/cadence metadata, without native authority.
     * @param descriptor Cold validated metadata. @param work Candidate with sourceGeneration=tick+1 and targetGeneration=source+1.
     * @return False for malformed/stale identity, unsafe delta/tick/generation or invalid observation intent. Optional observations may be
     * omitted; required observations are present on every one-based cadence step. No error is allocated and no registry is inspected.
     */
    [[nodiscard]] bool ValidateVfxGpuSimulationWork(const VfxGpuSimulationDescriptor &descriptor,
                                                    const GpuVfxSimulationWork &work) noexcept;
    /** @brief Compares complete logical generations without relying on object representation or native IDs. */
    /** @brief Compares every immutable descriptor field exactly; the digest alone is never metadata identity. */
    [[nodiscard]] bool SameVfxGpuDescriptor(const VfxGpuSimulationDescriptor &, const VfxGpuSimulationDescriptor &) noexcept;
    [[nodiscard]] bool SameVfxGpuIdentity(const VfxGpuSimulationIdentity &left, const VfxGpuSimulationIdentity &right) noexcept;
    /** @brief Validates cold initialization, arithmetic and opted-in observation bounds before any native resource mutation. */
    [[nodiscard]] Result<void> ValidateVfxGpuSimulationPreparation(const VfxGpuSimulationPreparation &preparation);
}  // namespace Horo::Render
