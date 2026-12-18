#include "Horo/Runtime/Render/VfxDrawData.h"
#include "Horo/Vfx/VfxSpawnPreparation.h"

#include <array>
#include <iomanip>
#include <iostream>
#include <limits>

/** @brief Emit the exact production matrix and color for each offscreen raster fixture. */
int main() {
    using namespace Horo::Render;
    constexpr std::array depth{0.75F};
    const VfxDrawView view{.sceneDepth = depth, .depthWidth = 1, .depthHeight = 1};
    std::cout << std::setprecision(std::numeric_limits<float>::max_digits10);
    using Topology = VfxPrimitiveTopology;
    using enum Horo::Vfx::ParticleCookTier;

    struct Fixture {
        VfxPrimitiveTopology topology;
        Horo::Vfx::ParticleCookTier tier;
    };

    constexpr std::array fixtures{Fixture{Topology::InstancedMesh, Standard}, Fixture{Topology::CameraFacingBillboard, Standard},
                                  Fixture{Topology::RibbonStrip, Standard}, Fixture{Topology::CameraFacingBillboard, Compact}};
    for (const auto &[topology, tier] : fixtures) {
        VfxRenderInstance input{.particle = 1, .position = {0, 0, 0.5F}, .size = {1, 1}, .packedColor = 0x804020ff};
        if (topology == VfxPrimitiveTopology::CameraFacingBillboard) {
            input.atlasRows = 2;
            input.atlasColumns = 2;
            input.lifetimeFraction = 0.625F;
            const Horo::Vfx::VfxExtractionBudget budget{.materialTier = tier};
            input.softDepthRange = budget.ResolveSoftDepthRange(0.5F);
        }
        if (topology == VfxPrimitiveTopology::RibbonStrip) {
            input.size.x = 0.25F;
            input.ribbonAxis = {1.5F, 0, 0};
        }
        const auto packed = PackVfxDrawInstance(input, topology, view);
        if (packed.HasError())
            return 1;
        for (const auto component : packed.Value().clipFromLocal)
            std::cout << component << ' ';
        for (const auto component : packed.Value().linearColor)
            std::cout << component << ' ';
        std::cout << '\n';
    }
}
