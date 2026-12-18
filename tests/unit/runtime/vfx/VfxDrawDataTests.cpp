#include "Horo/Runtime/Render/RenderGraphExecutionErrors.h"
#include "Horo/Runtime/Render/VfxDrawData.h"
#include "support/AllocationProbe.h"

#include <algorithm>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <limits>
#include <numbers>

using namespace Horo;
using namespace Horo::Render;

TEST_CASE("VFX billboard uniforms retain camera alignment rotation and linear color", "[vfx][draw][uniform]") {
    const VfxRenderInstance particle{.particle = 7,
                                     .position = {2, 3, 4},
                                     .size = {4, 2},
                                     .rotation = std::numbers::pi_v<float> / 2,
                                     .packedColor = 0x80402010};
    const VfxDrawView view{.right = {0, 0, -1}, .up = {0, 1, 0}};
    const auto packed = PackVfxDrawInstance(particle, VfxPrimitiveTopology::CameraFacingBillboard, view);
    REQUIRE(packed.HasValue());
    const auto &matrix = packed.Value().clipFromLocal;
    CHECK(matrix[0] == Catch::Approx(0).margin(0.00001));
    CHECK(matrix[1] == Catch::Approx(4));
    CHECK(matrix[2] == Catch::Approx(0).margin(0.00001));
    CHECK(matrix[6] == Catch::Approx(2));
    CHECK(matrix[8] == Catch::Approx(1));
    CHECK(matrix[12] == 2);
    CHECK(matrix[13] == 3);
    CHECK(matrix[14] == 4);
    CHECK(matrix[15] == 1);
    CHECK(packed.Value().linearColor[0] == Catch::Approx(128.0F / 255));
    CHECK(packed.Value().linearColor[1] == Catch::Approx(64.0F / 255));
    CHECK(packed.Value().linearColor[2] == Catch::Approx(32.0F / 255));
    CHECK(packed.Value().linearColor[3] == Catch::Approx(16.0F / 255));
}

TEST_CASE("VFX mesh uniforms preserve authored geometry depth and selected clip projection", "[vfx][draw][uniform]") {
    const VfxRenderInstance particle{.particle = 1, .position = {2, 3, 4}, .size = {4, 2}, .packedColor = 0xffffffff};
    VfxDrawView view{.right = {0, 0, -1}, .up = {0, 1, 0}};
    view.viewProjection.values[10] = 0.5F;
    const auto packed = PackVfxDrawInstance(particle, VfxPrimitiveTopology::InstancedMesh, view);
    REQUIRE(packed.HasValue());
    CHECK(packed.Value().clipFromLocal[0] == 4);
    CHECK(packed.Value().clipFromLocal[5] == 2);
    CHECK(packed.Value().clipFromLocal[10] == 0.5F);
    CHECK(packed.Value().clipFromLocal[14] == 2);
    CHECK((packed.Value().linearColor == std::array<float, 4>{1, 1, 1, 1}));
}

TEST_CASE("VFX draw packing rejects invalid views payloads and unsupported topology", "[vfx][draw][malformed]") {
    VfxRenderInstance particle{.particle = 1, .size = {1, 1}};
    VfxDrawView view;
    SECTION("parallel camera basis") {
        view.up = view.right;
    }
    SECTION("nonfinite projection") {
        view.viewProjection.values[0] = std::numeric_limits<float>::quiet_NaN();
    }
    SECTION("nonfinite position") {
        particle.position.x = std::numeric_limits<float>::infinity();
    }
    SECTION("negative extent") {
        particle.size.y = -1;
    }
    SECTION("invalid identity") {
        particle.particle = 0;
    }
    SECTION("overflow after finite composition") {
        particle.position.x = std::numeric_limits<float>::max();
        view.viewProjection.values[0] = 2;
    }
    CHECK(PackVfxDrawInstance(particle, VfxPrimitiveTopology::CameraFacingBillboard, view).HasError());
    CHECK(PackVfxDrawInstance({.particle = 1, .size = {1, 1}}, VfxPrimitiveTopology::RibbonStrip, {}).HasError());
}

TEST_CASE("VFX instance uniform preparation does not allocate routine frame storage", "[vfx][draw][allocation]") {
    const VfxRenderInstance particle{.particle = 1, .size = {1, 1}, .packedColor = 0xffffffff};
    bool valid = true;
    std::size_t requests{};
    {
        Tests::AllocationProbe::ScopedMeasurement measurement;
        for (std::size_t index = 0; index < MaximumVfxDrawInstances; ++index)
            valid = PackVfxDrawInstance(particle, VfxPrimitiveTopology::CameraFacingBillboard, {}).HasValue() && valid;
        requests = measurement.Snapshot().requests;
    }
    CHECK(valid);
    CHECK(requests == 0);
}

TEST_CASE("Ribbon segments pack actual trail length and camera-facing width", "[vfx][ribbon]") {
    const VfxRenderInstance segment{.particle = 2, .position = {2, 0, 0}, .size = {0.5F, 4}, .ribbonAxis = {0, 4, 0}};
    const auto packed = PackVfxDrawInstance(segment, VfxPrimitiveTopology::RibbonStrip, {});
    REQUIRE(packed.HasValue());
    CHECK(packed.Value().clipFromLocal[0] == 0.5F);
    CHECK(packed.Value().clipFromLocal[5] == 4);
    CHECK(packed.Value().clipFromLocal[12] == 2);
}

TEST_CASE("Planar flipbooks use row-major cells and clamp the last frame without altering quad geometry", "[vfx][draw][atlas]") {
    VfxRenderInstance particle{.particle = 1, .size = {2, 3}, .packedColor = 0xff8040ff, .atlasColumns = 4, .atlasRows = 2};
    for (unsigned frame = 0; frame <= 8; ++frame) {
        particle.lifetimeFraction = static_cast<float>(frame) / 8;
        const auto result = PackVfxDrawInstance(particle, VfxPrimitiveTopology::CameraFacingBillboard, {});
        REQUIRE(result.HasValue());
        const auto &matrix = result.Value().clipFromLocal;
        CHECK(matrix[0] == 2);
        CHECK(matrix[5] == 3);
        CHECK(matrix[8] == 0.25F);
        CHECK(matrix[9] == 0.5F);
        CHECK(matrix[10] == (std::min(frame, 7U) % 4) * 0.25F);
        CHECK(matrix[11] == (std::min(frame, 7U) / 4) * 0.5F);
    }
    CHECK(PackVfxDrawInstance(particle, VfxPrimitiveTopology::InstancedMesh, {}).HasError());
    particle.atlasColumns = 0;
    CHECK(PackVfxDrawInstance(particle, VfxPrimitiveTopology::CameraFacingBillboard, {}).HasError());
}

TEST_CASE("Soft particle depth uses the selected view and preserves authored opacity without depth", "[vfx][draw][depth]") {
    VfxRenderInstance particle{.particle = 1, .position = {0.5F, 0.5F, 0.5F}, .packedColor = 0xff804080, .softDepthRange = 0.25F};
    constexpr auto quad = VfxPrimitiveTopology::CameraFacingBillboard;
    const auto original = PackVfxDrawInstance(particle, quad, {});
    REQUIRE(original.HasValue());
    const auto alpha = original.Value().linearColor[3];
    CHECK(alpha == Catch::Approx(128.0 / 255));
    std::array depth{1.0F, 0.625F, 1.0F, 1.0F};
    VfxDrawView view{.sceneDepth = depth, .depthWidth = 2, .depthHeight = 2};
    REQUIRE(PackVfxDrawInstance(particle, quad, view).Value().linearColor[3] == alpha * 0.5F);
    view.reverseDepth = true;
    CHECK(PackVfxDrawInstance(particle, quad, view).Value().linearColor[3] == 0);
    depth[1] = 0.375F;
    CHECK(PackVfxDrawInstance(particle, quad, view).Value().linearColor[3] == alpha * 0.5F);
    view.depthWidth = 3;
    CHECK(PackVfxDrawInstance(particle, quad, view).HasError());
}
