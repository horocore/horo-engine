#include "VfxGpuVulkanCook.h"

#include "AtomicShaderCookPackage.h"
#include "Horo/Platform/ExternalProcess.h"
#include "Horo/Runtime/Render/ShaderCompilerPipelineErrors.h"

namespace Horo::Editor::Offline {
    namespace {
        using namespace Render;
        using namespace Application::Internal;

        /** @brief Reads bounded current source and delegates actual compilation and reflection to the authenticated adapter. */
        Result<ShaderCompilationBatch> Compile(const std::filesystem::path &sourceRoot, std::size_t index, const ShaderManifest &manifest,
                                               const ShaderCompilerTargetDescriptor &target, const ShaderCompilerToolIdentity &cross,
                                               const IShaderCompilerAdapter &adapter) {
            using Batch = Result<ShaderCompilationBatch>;
            const auto path = VfxGpuVulkanCookSourcePath(sourceRoot, index);
            if (path.HasError())
                return Batch::Failure(path.ErrorValue());
            auto source = ReadShaderCookInput(path.Value(), 1024U * 1024U);
            if (source.HasError())
                return Batch::Failure(source.ErrorValue());
            ShaderCompilationRequest request{.manifest = manifest,
                                             .source = std::move(source).Value(),
                                             .targets = {target},
                                             .reflection = ShaderCompilerReflectionRequest{cross, VfxGpuShaderReflectionNames(
                                                                                                      VulkanParticleRoles[index])}};
            ShaderCompilerLimits limits;
            limits.maximumSourceBytes = 1024U * 1024U;
            limits.maximumPayloadBytes = 16U * 1024U * 1024U;
            limits.maximumDebugPayloadBytes = 16U * 1024U * 1024U;
            limits.maximumTargets = 1;
            return CompileShaderTargets(request, adapter, {}, limits);
        }

        /** @brief Requires every canonical program before any package publication. */
        Result<VfxGpuVulkanCookFamily> CompileFamily(const std::filesystem::path &sourceRoot, const ShaderCompilerTargetDescriptor &target,
                                                     const ShaderCompilerToolIdentity &cross, const IShaderCompilerAdapter &adapter) {
            using Family = Result<VfxGpuVulkanCookFamily>;
            VfxGpuVulkanCookFamily family;
            family.target = target.requirement;
            for (std::size_t index = 0; index < family.manifests.size(); ++index) {
                auto manifest = MakeVfxGpuShaderManifest(VulkanParticleRoles[index], target.requirement);
                auto compiled = Compile(sourceRoot, index, manifest, target, cross, adapter);
                if (compiled.HasError())
                    return Family::Failure(compiled.ErrorValue());
                family.manifests[index] = std::move(manifest);
                family.compiled[index] = std::move(compiled).Value();
            }
            return Family::Success(std::move(family));
        }

        /** @brief Projects already normalized evidence without altering resource mappings. */
        ShaderReflectionCandidate Candidate(const NormalizedShaderReflection &r) {
            return {r.backend, r.interfaceSchemaVersion, r.bindings, r.parameters, r.stageInterface, r.targetBindings, r.sourceMap};
        }

        /** @brief Requires the complete bound family before allowing output creation. */
        Result<CookedVfxGpuPrograms> Cooked(const VfxGpuVulkanCookFamily &family) {
            using Output = Result<CookedVfxGpuPrograms>;
            CookedVfxGpuPrograms programs;
            auto &ordering = programs.ordering.emplace();
            const std::array outputs{&programs.simulation, &programs.draw, &ordering.sort, &ordering.orderedDraw};
            static_assert(outputs.size() == VulkanParticleRoles.size());
            for (std::size_t index = 0; index < outputs.size(); ++index) {
                const auto &artifacts = family.compiled[index].artifacts;
                if (artifacts.size() != 1 || !artifacts.front().reflection)
                    return Output::Failure(MakeError(ShaderCompilerPipelineErrors::ToolOutputInvalid));
                *outputs[index] = {family.manifests[index], family.target, artifacts.front(),
                                   Candidate(artifacts.front().reflection->reflection)};
            }
            if (auto valid = ValidateCookedVfxGpuPrograms(programs, ShaderTargetBackend::Vulkan); valid.HasError())
                return Output::Failure(valid.ErrorValue());
            return Output::Success(std::move(programs));
        }

        /** @brief Decodes actual written bytes and requires agreement with the genuine compilation output. */
        Result<void> ReadWrittenProgram(const std::filesystem::path &root, std::string_view prefix, CookedVfxGpuProgram &program) {
            auto payload = ReadShaderCookInput(root / (std::string{prefix} + ".horoshdr"), 16U * 1024U * 1024U);
            if (payload.HasError())
                return Result<void>::Failure(payload.ErrorValue());
            auto metadata = ReadShaderCookInput(root / (std::string{prefix} + ".reflection.json"), 16U * 1024U * 1024U);
            if (metadata.HasError())
                return Result<void>::Failure(metadata.ErrorValue());
            auto decoded = DecodeReflectedShaderArtifact(program.manifest, program.target, payload.Value(), metadata.Value());
            if (decoded.HasError())
                return Result<void>::Failure(decoded.ErrorValue());
            if (payload.Value() != program.artifact.payload ||
                decoded.Value().cookedArtifactKey != program.artifact.reflection->cookedArtifactKey)
                return Result<void>::Failure(MakeError(ShaderCompilerPipelineErrors::ToolOutputInvalid));
            program.artifact.payload = std::move(payload).Value();
            program.artifact.reflection = std::make_shared<const ReflectedShaderArtifact>(std::move(decoded).Value());
            program.reflection = Candidate(program.artifact.reflection->reflection);
            return Result<void>::Success();
        }

        /** @brief Revalidates the complete decoded family before the candidate directory becomes public. */
        Result<void> ValidateWritten(const std::filesystem::path &root, const void *context) {
            auto programs = Cooked(*static_cast<const VfxGpuVulkanCookFamily *>(context));
            if (programs.HasError())
                return Result<void>::Failure(programs.ErrorValue());
            auto mutablePrograms = std::move(programs).Value();
            auto &ordering = *mutablePrograms.ordering;
            const std::array inputs{&mutablePrograms.simulation, &mutablePrograms.draw, &ordering.sort, &ordering.orderedDraw};
            for (std::size_t index = 0; index < inputs.size(); ++index)
                if (auto loaded = ReadWrittenProgram(root, VfxGpuVulkanCookPrefixes()[index], *inputs[index]); loaded.HasError())
                    return loaded;
            return ValidateCookedVfxGpuPrograms(mutablePrograms, ShaderTargetBackend::Vulkan);
        }
    }  // namespace

    Result<std::filesystem::path> VfxGpuVulkanCookSourcePath(const std::filesystem::path &repositoryRoot, std::size_t programIndex) {
        using Source = Result<std::filesystem::path>;
        if (!repositoryRoot.is_absolute() || programIndex >= VulkanParticleRoles.size())
            return Source::Failure(MakeError(Render::ShaderCompilerPipelineErrors::InvalidRequest,
                                             "Supply an absolute repository root and one canonical VFX program index."));
        const auto relative = VfxGpuShaderSource(VulkanParticleRoles[programIndex]);
        return Source::Success(repositoryRoot / "assets" / relative);
    }

    Result<void> CookVfxGpuVulkanFamily(const std::filesystem::path &sourceRoot, const std::filesystem::path &destination,
                                        const Application::Internal::AuthenticatedSpirvCookInputs &inputs) {
        using namespace Application::Internal;
        if (auto valid = ValidateVfxGpuVulkanCookPaths(destination, inputs.scratchRoot); valid.HasError())
            return valid;
        auto authenticated = MakeAuthenticatedSpirvCookConfiguration(inputs);
        if (authenticated.HasError())
            return Result<void>::Failure(authenticated.ErrorValue());
        const auto target = VfxGpuVulkanCookDescriptor(authenticated.Value().configuration);
        if (target.HasError())
            return Result<void>::Failure(target.ErrorValue());
        const auto &cross = authenticated.Value().configuration.tools[2].identity;
        auto adapter = Render::ExternalShaderCompilerAdapter::Create(authenticated.Value().configuration,
                                                                     std::make_shared<NativeExternalProcessRunner>());
        if (adapter.HasError())
            return Result<void>::Failure(adapter.ErrorValue());
        auto family = CompileFamily(sourceRoot, target.Value(), cross, adapter.Value());
        if (family.HasError())
            return Result<void>::Failure(family.ErrorValue());
        return PublishVfxGpuVulkanCook(destination, family.Value(), authenticated.Value());
    }

    Result<ShaderCompilerTargetDescriptor> VfxGpuVulkanCookDescriptor(const ShaderCompilerToolchainConfiguration &configuration) {
        using enum Horo::Render::ShaderCompilerTool;
        using Descriptor = Result<ShaderCompilerTargetDescriptor>;
        constexpr std::array roles{Dxc, SpirvTools, SpirvCross};
        if (configuration.tools.size() != roles.size())
            return Descriptor::Failure(MakeError(ShaderCompilerPipelineErrors::ToolMissing));
        for (std::size_t i = 0; i < roles.size(); ++i)
            if (configuration.tools[i].identity.tool != roles[i])
                return Descriptor::Failure(MakeError(ShaderCompilerPipelineErrors::ToolMissing));
        ShaderCompilerTargetDescriptor target{.requirement = VfxGpuVulkanCookTarget(),
                                              .platformTriple = configuration.hostPlatform,
                                              .intermediateEnvironment = ShaderIntermediateEnvironment::Vulkan13SpirV16};
        target.tools = {configuration.tools[0].identity, configuration.tools[1].identity};
        return Descriptor::Success(std::move(target));
    }

    ShaderTargetRequirement VfxGpuVulkanCookTarget() {
        return {.backend = ShaderTargetBackend::Vulkan,
                .payloadFormat = ShaderPayloadFormat::SpirV16,
                .descriptorVersion = 1,
                .interfaceSchemaVersion = 1,
                .maximumBindings = 32,
                .maximumInlineConstantBytes = 128,
                .supportsCompute = true,
                .supportsStorageResources = true};
    }

    std::span<const std::string_view, VulkanParticleRoles.size()> VfxGpuVulkanCookPrefixes() noexcept {
        static constexpr std::array<std::string_view, VulkanParticleRoles.size()> prefixes{"shaders/runtime/vfx-simulation-vulkan",
                                                                                           "shaders/runtime/vfx-gpu-draw-vulkan",
                                                                                           "shaders/runtime/vfx-gpu-sort-vulkan",
                                                                                           "shaders/runtime/vfx-gpu-ordered-draw-vulkan"};
        return prefixes;
    }

    Result<void> ValidateVfxGpuVulkanCookPaths(const std::filesystem::path &destination, const std::filesystem::path &scratch) {
        return ValidateAtomicShaderCookPaths(destination, scratch, ".vfx-gpu-vulkan-package-");
    }

    Result<void> PublishVfxGpuVulkanCook(const std::filesystem::path &destination, const VfxGpuVulkanCookFamily &family,
                                         const Application::Internal::AuthenticatedShaderCookConfiguration &host) {
        if (auto valid = Cooked(family); valid.HasError())
            return Result<void>::Failure(valid.ErrorValue());
        std::array<AtomicShaderCookProgram, VulkanParticleRoles.size()> programs;
        for (std::size_t i = 0; i < programs.size(); ++i)
            programs[i] = {VfxGpuVulkanCookPrefixes()[i], &family.manifests[i], &family.compiled[i]};
        return PublishAtomicShaderCookPackage(destination,
                                              {programs, ".vfx-gpu-vulkan-package-", "vfx-gpu-vulkan-cook-provenance.json", ValidateWritten,
                                               &family},
                                              host);
    }
}  // namespace Horo::Editor::Offline
