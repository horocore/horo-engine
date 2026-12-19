#include "Horo/Runtime/Render/ShaderArtifact.h"
#include "Horo/Runtime/Render/ShaderReflectionErrors.h"
#include "VfxGpuVulkanReflection.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>

#ifndef HORO_VFX_GPU_REFLECTION_FIXTURE_PATH
#error "Supply the immutable actual captured SPIR-V/JSON fixture directory."
#endif
namespace {
    using namespace Horo;
    using namespace Horo::Render;
    constexpr auto Role = VfxGpuProgramRole::Simulation;

    std::vector<std::uint8_t> Read(std::string_view name) {
        std::ifstream input(std::filesystem::path{HORO_VFX_GPU_REFLECTION_FIXTURE_PATH} / name, std::ios::binary | std::ios::ate);
        REQUIRE(input.good());
        const auto size = input.tellg();
        REQUIRE(size > 0);
        REQUIRE(size <= 1024 * 1024);
        std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
        input.seekg(0);
        input.read(reinterpret_cast<char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        REQUIRE(input.good());
        return bytes;
    }

    ShaderTargetRequirement Target() {
        return {.backend = ShaderTargetBackend::Vulkan,
                .payloadFormat = ShaderPayloadFormat::SpirV16,
                .descriptorVersion = 1,
                .interfaceSchemaVersion = 1,
                .maximumBindings = 32,
                .maximumInlineConstantBytes = 128,
                .supportsCompute = true,
                .supportsStorageResources = true};
    }

    struct Capture {
        std::vector<std::uint8_t> spirv{Read("compute.spv")};
        std::vector<std::uint8_t> json{Read("compute.json")};
        ShaderManifest manifest{MakeVfxGpuShaderManifest(Role, Target())};
    };

    Result<NormalizedShaderReflection> Normalize(const Capture &capture, std::string json) {
        const std::array stages{ShaderArtifactStage{ShaderStage::Compute, "SimulateParticles", capture.spirv}};
        auto payload = PackageShaderArtifactStages(ShaderTargetBackend::Vulkan, ShaderPayloadFormat::SpirV16, stages, 1024 * 1024);
        REQUIRE(payload.HasValue());
        CompiledShaderArtifact compiled{.backend = ShaderTargetBackend::Vulkan,
                                        .payloadFormat = ShaderPayloadFormat::SpirV16,
                                        .payload = std::move(payload).Value()};
        const std::array<SpirvReflectionStage, 1> reflection{{{ShaderStage::Compute, "SimulateParticles", std::move(json)}}};
        return NormalizeVfxGpuVulkanReflection(capture.manifest, Target(), reflection, VfxGpuShaderReflectionNames(Role), compiled);
    }

    std::string Text(const Capture &capture) {
        return {capture.json.begin(), capture.json.end()};
    }

    std::string Replace(std::string value, std::string_view from, std::string_view to) {
        const auto position = value.find(from);
        REQUIRE(position != std::string::npos);
        value.replace(position, from.size(), to);
        return value;
    }
}  // namespace

// Genuine validated Vulkan1.3 SPIR-V/Cross JSON captured on the Metal producer's intermediate route.
// This exercises parser/proof reuse, not a claim that the new Vulkan producer or native device ran.
TEST_CASE("Canonical Vulkan VFX reflection consumes actual captured SPIR-V and JSON without MSL", "[renderer][vfx][vulkan][reflection]") {
    const Capture capture;
    const auto result = Normalize(capture, Text(capture));
    REQUIRE(result.HasValue());
    CHECK(result.Value().backend == ShaderTargetBackend::Vulkan);
    REQUIRE(result.Value().bindings.size() == 5);
    REQUIRE(result.Value().parameters.size() == 6);
    REQUIRE(result.Value().targetBindings.size() == 5);
    for (std::size_t i = 0; i < 5; ++i) {
        CHECK(result.Value().targetBindings[i].nativeSpace == 0);
        CHECK(result.Value().targetBindings[i].nativeBinding == i);
    }
    for (std::size_t i = 0; i < 6; ++i)
        CHECK(result.Value().parameters[i].byteOffset == i * 16);
}

TEST_CASE("Vulkan VFX rejects contradictory actual layout access workgroup and entry evidence", "[renderer][vfx][vulkan][reflection]") {
    const Capture capture;
    const auto original = Text(capture);
    const std::array changes{std::pair{"\"array_stride\" : 4", "\"array_stride\" : 8"},
                             std::pair{"\"readonly\" : true", "\"readonly\" : false"},
                             std::pair{"\"binding\" : 2", "\"binding\" : 0"},
                             std::pair{"\"set\" : 0", "\"set\" : 1"},
                             std::pair{"SimulateParticles", "ForeignParticles"},
                             std::pair{"64,", "32,"},
                             std::pair{"\"offset\" : 16", "\"offset\" : 20"},
                             std::pair{"\"type\" : \"uvec4\"", "\"type\" : \"vec4\""}};
    for (const auto &[from, to] : changes) {
        const auto result = Normalize(capture, Replace(original, from, to));
        REQUIRE(result.HasError());
        CHECK(result.ErrorValue().code.Value() == ShaderReflectionErrors::InvalidReflection.code.Value());
    }
    CHECK(Normalize(capture, Replace(original, "{", "{\"textures\":[],")).HasError());
}

TEST_CASE("Vulkan VFX rejects mismatched packaged binary independently of valid JSON", "[renderer][vfx][vulkan][reflection]") {
    Capture capture;
    const auto original = Text(capture);
    // Corrupt an actual SPIR-V header, never author a positive native module.
    capture.spirv[0] ^= 1;
    CHECK(Normalize(capture, original).HasError());
}

TEST_CASE("Vulkan VFX requires exact ordinal-zero Cross names for genuine unnamed SPIR-V runtime members",
          "[renderer][vfx][vulkan][reflection]") {
    const Capture capture;
    const auto original = Text(capture);
    // The genuine module has no OpMemberName for either ByteAddressBuffer struct.
    // Cross actually emits _m0 for the single ordinal-zero runtime array proved by ProveSpirv.
    REQUIRE(Normalize(capture, original).HasValue());
    for (const auto name : {"_m1", "word", "value"})
        CHECK(Normalize(capture, Replace(original, "\"name\" : \"_m0\"", std::string{"\"name\" : \""} + name + "\"")).HasError());
}

namespace {
    std::string JsonCapture(std::string_view file) {
        const auto bytes = Read(file);
        return {bytes.begin(), bytes.end()};
    }

    Result<NormalizedShaderReflection> NormalizeOrdering(VfxGpuProgramRole role, std::string json, std::vector<std::uint8_t> module = {}) {
        const bool compute = role == VfxGpuProgramRole::Sort;
        const auto stage = compute ? ShaderStage::Compute : ShaderStage::Vertex;
        const auto manifest = MakeVfxGpuShaderManifest(role, Target());
        const auto &entry = manifest.entryPoints.front().name;
        const auto vertex = role == VfxGpuProgramRole::Draw ? "direct.spv" : "ordered.spv";
        if (module.empty())
            module = Read(compute ? "sort.spv" : vertex);
        std::vector<ShaderArtifactStage> stages{{stage, entry, std::move(module)}};
        std::vector<SpirvReflectionStage> reflection{{stage, entry, std::move(json)}};
        if (!compute) {
            stages.push_back({ShaderStage::Fragment, "VfxGpuPSMain", Read("particle.spv")});
            reflection.push_back({ShaderStage::Fragment, "VfxGpuPSMain", JsonCapture("particle.json")});
        }
        auto payload = PackageShaderArtifactStages(ShaderTargetBackend::Vulkan, ShaderPayloadFormat::SpirV16, stages, 1024 * 1024);
        REQUIRE(payload.HasValue());
        CompiledShaderArtifact compiled{.backend = ShaderTargetBackend::Vulkan,
                                        .payloadFormat = ShaderPayloadFormat::SpirV16,
                                        .payload = std::move(payload).Value()};
        CHECK(VfxGpuNativePayload(compiled, role, stage).HasValue());
        const auto wrong = role == VfxGpuProgramRole::OrderedDraw ? VfxGpuProgramRole::Draw : VfxGpuProgramRole::OrderedDraw;
        CHECK(VfxGpuNativePayload(compiled, wrong, stage).HasError());
        return NormalizeVfxGpuVulkanReflection(manifest, Target(), reflection, VfxGpuShaderReflectionNames(role), compiled);
    }
}  // namespace

TEST_CASE("Vulkan particle ordering uses a shared view and a single writable permutation", "[renderer][vfx][vulkan][reflection]") {
    using enum VfxGpuProgramRole;
    for (const auto role : {Sort, OrderedDraw}) {
        CAPTURE(role);
        const auto json = JsonCapture(role == Sort ? "sort.json" : "ordered.json");
        const auto result = NormalizeOrdering(role, json);
        REQUIRE(result.HasValue());
        const auto &bindings = result.Value().bindings;
        REQUIRE(bindings.size() == 3);
        CHECK(bindings[0].access == ShaderResourceAccess::ReadOnly);
        CHECK(bindings[1].kind == ShaderResourceKind::UniformBuffer);
        CHECK(bindings[2].access == (role == Sort ? ShaderResourceAccess::ReadWrite : ShaderResourceAccess::ReadOnly));
        REQUIRE(result.Value().parameters.size() == 6);
        CHECK(result.Value().parameters[0].matrixStride == 16);
        CHECK(NormalizeOrdering(role, Replace(json, "OrderedSlots", "ForeignSlots")).HasError());
        CHECK(NormalizeOrdering(role, Replace(json, "\"binding\" : 2", "\"binding\" : 1")).HasError());
    }
    CHECK(NormalizeOrdering(Sort, Replace(JsonCapture("sort.json"), "128,", "64,")).HasError());
}

TEST_CASE("Vulkan direct particle draw accepts the camera cross product emitted by DXC", "[renderer][vfx][vulkan][reflection]") {
    const auto direct = NormalizeOrdering(VfxGpuProgramRole::Draw, JsonCapture("direct.json"));
    REQUIRE(direct.HasValue());
    CHECK(direct.Value().bindings.size() == 2);
}

TEST_CASE("Vulkan sort rejects altered shared capacity and barrier semantics even with original Cross JSON",
          "[renderer][vfx][vulkan][reflection]") {
    // Change only a literal operand in a four-word OpConstant instruction.
    for (const auto literal : {2048u, 264u}) {
        CAPTURE(literal);
        auto module = Read("sort.spv");
        bool changed = false;
        for (std::size_t offset = 5 * sizeof(std::uint32_t); offset + 16 <= module.size(); offset += 4) {
            if (module[offset] != 43 || module[offset + 1] || module[offset + 2] != 4 || module[offset + 3])
                continue;
            const auto operand = module.begin() + static_cast<std::ptrdiff_t>(offset + 12);
            const std::array<std::uint8_t, 4> expected{static_cast<std::uint8_t>(literal & 255), static_cast<std::uint8_t>(literal >> 8), 0,
                                                       0};
            if (std::equal(expected.begin(), expected.end(), operand)) {
                *operand ^= 1;
                changed = true;
                break;
            }
        }
        REQUIRE(changed);
        CHECK(NormalizeOrdering(VfxGpuProgramRole::Sort, JsonCapture("sort.json"), std::move(module)).HasError());
    }
}
