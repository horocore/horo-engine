#pragma once
/** @file VfxGpuVulkanCook.h @brief Authenticated offline SPIR-V family; no Apple/Metal tool is required or invoked. */
#include "AuthenticatedShaderCookConfiguration.h"
#include "Horo/Runtime/Render/VfxGpuKernel.h"

#include <array>

namespace Horo::Editor::Offline {
    inline constexpr std::array VulkanParticleRoles{Render::VfxGpuProgramRole::Simulation, Render::VfxGpuProgramRole::Draw,
                                                    Render::VfxGpuProgramRole::Sort, Render::VfxGpuProgramRole::OrderedDraw};

    struct VfxGpuVulkanCookFamily final {
        Render::ShaderTargetRequirement target;
        std::array<Render::ShaderManifest, VulkanParticleRoles.size()> manifests;
        std::array<Render::ShaderCompilationBatch, VulkanParticleRoles.size()> compiled;
    };

    [[nodiscard]] Render::ShaderTargetRequirement VfxGpuVulkanCookTarget();
    [[nodiscard]] Result<Render::ShaderCompilerTargetDescriptor> VfxGpuVulkanCookDescriptor(
        const Render::ShaderCompilerToolchainConfiguration &);
    [[nodiscard]] std::span<const std::string_view, VulkanParticleRoles.size()> VfxGpuVulkanCookPrefixes() noexcept;
    [[nodiscard]] Result<std::filesystem::path> VfxGpuVulkanCookSourcePath(const std::filesystem::path &, std::size_t);
    [[nodiscard]] Result<void> ValidateVfxGpuVulkanCookPaths(const std::filesystem::path &, const std::filesystem::path &);
    [[nodiscard]] Result<void> PublishVfxGpuVulkanCook(const std::filesystem::path &, const VfxGpuVulkanCookFamily &,
                                                       const Application::Internal::AuthenticatedShaderCookConfiguration &);
    [[nodiscard]] Result<void> CookVfxGpuVulkanFamily(const std::filesystem::path &, const std::filesystem::path &,
                                                      const Application::Internal::AuthenticatedSpirvCookInputs &);
}  // namespace Horo::Editor::Offline
