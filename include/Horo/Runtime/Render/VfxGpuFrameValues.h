#pragma once

/** @file VfxGpuFrameValues.h @brief Immutable GPU VFX evidence carried with frame snapshots. */

#include "Horo/Foundation/CancellationToken.h"
#include "Horo/Foundation/Sha256.h"
#include "Horo/Math/WorldCoordinate64.h"
#include "Horo/Runtime/Render/GpuParticleLayout.h"
#include "Horo/Runtime/Render/RenderResourceIdentity.h"

#include <compare>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>

namespace Horo::Render {
    class RenderFrontend;

    namespace Detail {
        struct VfxFrontendState;
    }

    /** @brief Exact scene and logical effect/emitter/buffer generations, independent of native storage. */
    struct VfxGpuSimulationIdentity final {
        std::uint64_t scene{};
        Vfx::ParticleRandomIdentity activation;
        Vfx::ParticleRandomIdentity emitter;
        Vfx::ParticleRandomIdentity buffer;
    };

    /** @brief Renderer-registry-issued prepared simulation identity; not a native buffer or command handle. */
    struct VfxGpuSimulationId final {
        RenderResourceOwnerId owner;
        std::uint32_t slot{std::numeric_limits<std::uint32_t>::max()}; /**< Zero-based preparation-pool slot; UINT32_MAX is invalid. */
        std::uint32_t generation{};

        /** @brief Checks the prepared-pool representation, not native residency. @return True for nonzero owner/generation and a real slot.
         */
        [[nodiscard]] constexpr bool IsValid() const noexcept {
            return owner.IsValid() && slot != std::numeric_limits<std::uint32_t>::max() && generation != 0;
        }

        constexpr auto operator<=>(const VfxGpuSimulationId &) const noexcept = default;
    };

    /** @brief Authorized asynchronous observation purposes; no gameplay-authoritative purpose exists. */
    enum class VfxGpuReadbackPurpose : std::uint8_t {
        AuthoringPreview,
        DiagnosticsCapture,
        CosmeticObservation
    };
    /** @brief Whether missing observation support may degrade this visual unit. */
    enum class VfxGpuReadbackRequirement : std::uint8_t {
        Optional,
        RequiredForVisualEffect
    };
    /** @brief Explicit observation capability outcome captured before activation. */
    enum class VfxGpuReadbackAdmission : std::uint8_t {
        Disabled,
        Available,
        OptionalUnavailable
    };

    /** @brief Cooked opt-in normalized particle observations; disabled by default.
     * @details Schema one observes stable IDs and declared scalar particle values, never shader padding or native addresses.
     * Cadence is per committed logical step, not view/frame; pending storage is admitted before activation.
     */
    struct VfxGpuReadbackDescriptor final {
        bool enabled{};
        std::uint32_t schemaVersion{1};
        VfxGpuReadbackPurpose purpose{VfxGpuReadbackPurpose::DiagnosticsCapture};
        VfxGpuReadbackRequirement requirement{VfxGpuReadbackRequirement::Optional};
        std::uint32_t cadenceSteps{1};
        std::uint32_t maximumRecords{};
        std::uint32_t maximumBytesPerResult{};
        std::uint32_t maximumPendingResults{};
        constexpr auto operator<=>(const VfxGpuReadbackDescriptor &) const noexcept = default;
    };

    /** @brief Cold-proved arithmetic envelope for the admitted PreparedParticles unit.
     * @details Bounds include every admitted step up to maximumSteps, even when float age stagnates for tiny deltas.
     * Exceeding this explicit step allowance rejects the next step; it never clamps shader results or invents successful publication.
     * Doubles are CPU admission metadata only and are explicitly lowered; GPU arithmetic stays float32/uint32.
     */
    struct VfxGpuArithmeticEnvelope final {
        std::uint32_t maximumSteps{};
        float maximumDeltaSeconds{};
        double maximumPositionMagnitude{};
        double maximumVelocityMagnitude{};
        double maximumAccelerationMagnitude{};
        double maximumRotationMagnitude{};
        double maximumSizeMagnitude{};
    };

    /** @brief Upper bound for the direct billboard shader's per-view bitonic sorting network. */
    inline constexpr std::uint32_t MaximumInlineSortedGpuParticles = 16;
    /** @brief One workgroup of 2,048 shared depth/slot pairs. Requires an ordered draw program. */
    inline constexpr std::uint32_t MaximumSortedGpuParticles = 2048;

    /** @brief Span-free immutable admission metadata retained independently of initialization source buffers. */
    struct VfxGpuSimulationDescriptor final {
        VfxGpuSimulationIdentity identity;
        GpuParticleLayout layout;
        Vfx::ParticleRandomKey random;
        Math::WorldCoordinate64 simulationOrigin;
        std::uint32_t initialParticleCount{}; /**< Occupied, strictly stable-ID-ordered seed prefix; remaining lanes are canonical zero. */
        std::uint32_t forceCount{};
        std::uint32_t maximumPendingSteps{};
        std::size_t maximumRetainedBytes{}; /**< Host-reserved shared VFX/renderer ledger slice, not an additional global budget. */
        std::uint64_t capabilityRevision{};
        std::uint64_t policyRevision{};
        Sha256Digest initializationDigest;
        VfxGpuArithmeticEnvelope arithmetic;
        VfxGpuReadbackDescriptor readback;
        bool sortedTransparency{}; /**< Selects the revision 2 alpha pipeline and view-local ordering. */
    };

    /** @brief Non-forgeable metadata receipt issued only after real frontend/native resource and kernel admission.
     * @details This owns no native resources. The renderer retains preparation and GPU journals independently of the scene owner.
     */
    class VfxGpuPreparationReceipt final {
    public:
        VfxGpuPreparationReceipt() = default;

        /** @brief Reads immutable span-free source metadata. @return Exact admitted descriptor. */
        [[nodiscard]] const VfxGpuSimulationDescriptor &Descriptor() const noexcept {
            return descriptor_;
        }

        /** @brief Checks existing frontend-incarnation revocation without retaining frontend/native authority. @return True while issuer
         * lives. */
        [[nodiscard]] bool IsLive() const noexcept {
            return !authority_.expired();
        }

        /** @brief Reads the exact registry-issued preparation generation. @return Issued identity or invalid default. */
        [[nodiscard]] VfxGpuSimulationId Id() const noexcept {
            return id_;
        }

        /** @brief Reads the captured native device incarnation. @return Nonzero issued incarnation. */
        [[nodiscard]] std::uint64_t DeviceIncarnation() const noexcept {
            return deviceIncarnation_;
        }

        /** @brief Reads explicit observation admission. @return Disabled, available or optional-unavailable. */
        [[nodiscard]] VfxGpuReadbackAdmission Readback() const noexcept {
            return readback_;
        }

    private:
        friend class RenderFrontend;
        VfxGpuSimulationDescriptor descriptor_;
        std::weak_ptr<const Detail::VfxFrontendState> authority_;
        VfxGpuSimulationId id_;
        std::uint64_t deviceIncarnation_{};
        VfxGpuReadbackAdmission readback_{VfxGpuReadbackAdmission::Disabled};
    };

    /** @brief Exactly one candidate step in one issued renderer incarnation. */
    struct VfxGpuStepIdentity final {
        VfxGpuSimulationId simulation;
        std::uint64_t deviceIncarnation{};
        std::uint64_t tick{}; /**< Exact next logical tick, starting at zero. */
        std::uint64_t sourceGeneration{};
        std::uint64_t targetGeneration{};
        constexpr auto operator<=>(const VfxGpuStepIdentity &) const noexcept = default;
    };

    /** @brief Immutable work copied into the existing RenderWorldSnapshot; contains no backend or live VFX pointer. */
    struct GpuVfxSimulationWork final {
        VfxGpuSimulationIdentity identity;
        VfxGpuStepIdentity step;
        float deltaSeconds{};
        bool observe{};
        CancellationToken callerCancellation;
        CancellationToken lifetimeCancellation;
    };
}  // namespace Horo::Render
