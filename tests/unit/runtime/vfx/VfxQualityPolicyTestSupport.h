#pragma once

/** @file VfxQualityPolicyTestSupport.h @brief Shared capability and cost fixtures for the VFX resolver. */
#include "Horo/Vfx/VfxQualityPolicy.h"

#include <array>
#include <cstdint>
#include <initializer_list>
#include <span>

namespace Horo::Vfx::QualityTests {
    [[nodiscard]] inline VfxCapabilityRevision CapabilityRevision(const std::uint64_t value = 11) {
        return VfxCapabilityRevision::Create(value).Value();
    }

    [[nodiscard]] inline VfxQualityPolicyRevision PolicyRevision(const std::uint64_t value = 17) {
        return VfxQualityPolicyRevision::Create(value).Value();
    }

    [[nodiscard]] inline VfxResourceLimits Limits() {
        return {.maximumParticles = 4096,
                .maximumDecals = 256,
                .maximumLights = 4,
                .maximumVolumes = 2,
                .maximumMemoryBytes = 16 * 1024 * 1024,
                .maximumCpuWorkMilliseconds = 4.0,
                .maximumGpuWorkMilliseconds = 3.0};
    }

    [[nodiscard]] inline std::array<VfxCapabilityFact, VfxCapabilityCount> Facts(const bool gpu = true) {
        std::array<VfxCapabilityFact, VfxCapabilityCount> facts{};
        for (std::size_t index = 0; index < facts.size(); ++index) {
            facts[index] = {.capability = static_cast<VfxCapability>(index), .support = VfxCapabilitySupport::Available};
        }
        if (!gpu) {
            for (const auto capability : {VfxCapability::GpuSimulation, VfxCapability::IndirectDraw, VfxCapability::GpuSorting,
                                          VfxCapability::VolumeTextures, VfxCapability::VectorFields})
                facts[static_cast<std::size_t>(capability)].support = VfxCapabilitySupport::Unsupported;
        }
        return facts;
    }

    [[nodiscard]] inline VfxCapabilities Capabilities(const bool gpu = true, const std::uint64_t revision = 11,
                                                      const VfxResourceLimits limits = Limits()) {
        const auto facts = Facts(gpu);
        return VfxCapabilities::Create(CapabilityRevision(revision), facts, limits).Value();
    }

    [[nodiscard]] inline VfxQualityPolicy Policy(const VfxResourceLimits limits = Limits(), const std::uint64_t revision = 17,
                                                 const VfxQualityProfile profile = VfxQualityProfile::High,
                                                 const std::uint32_t threshold = 2048) {
        return VfxQualityPolicy::Create(
                   {.revision = PolicyRevision(revision), .profile = profile, .limits = limits, .autoGpuParticleThreshold = threshold})
            .Value();
    }

    [[nodiscard]] inline VfxCapabilityMask Required(const std::initializer_list<VfxCapability> capabilities) {
        VfxCapabilityMask required{};
        for (const auto capability : capabilities)
            required[static_cast<std::size_t>(capability)] = true;
        return required;
    }

    [[nodiscard]] inline VfxEffectRequirements Requirements(const SimulationPreference preference = SimulationPreference::Automatic,
                                                            const std::uint32_t count = 128,
                                                            const VfxEffectCategory category = VfxEffectCategory::Particle) {
        return {.category = category,
                .preference = preference,
                .requirementClass = VfxRequirementClass::Cosmetic,
                .requestedCount = count,
                .minimumAuthoredCount = 1,
                .bytesPerElement = 64,
                .cpuWorkMilliseconds = 1.0,
                .gpuWorkMilliseconds = 1.0,
                .cpuMandatory = false,
                .hasCpuKernel = true,
                .hasGpuKernel = true,
                .requiredGpuCapabilities = Required({VfxCapability::GpuSimulation})};
    }

    [[nodiscard]] inline VfxResolutionRequest Request(const VfxCapabilities &capabilities, const VfxQualityPolicy &policy,
                                                      const VfxEffectRequirements requirements,
                                                      const std::span<const VfxFallbackVariant> fallbacks = {},
                                                      const VfxHostMode mode = VfxHostMode::Interactive) {
        return {.hostMode = mode,
                .requestedProfile = policy.Profile(),
                .expectedCapabilityRevision = capabilities.Revision(),
                .expectedPolicyRevision = policy.Revision(),
                .requirements = requirements,
                .fallbackVariants = fallbacks};
    }

}  // namespace Horo::Vfx::QualityTests
