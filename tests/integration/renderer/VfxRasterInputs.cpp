#include "Horo/Runtime/Render/VfxDrawData.h"
#include "Horo/Vfx/VfxSpawnPreparation.h"

#include <array>
#include <iomanip>
#include <iostream>
#include <limits>

/** @brief Emit the exact production matrix and color for each offscreen raster fixture. */
int main() {
    using namespace Horo::Render;
    std::cout << std::setprecision(std::numeric_limits<float>::max_digits10);
    using Topology = VfxPrimitiveTopology;
    using enum Horo::Vfx::ParticleCookTier;

    struct Fixture {
        VfxPrimitiveTopology topology;
        Horo::Vfx::ParticleCookTier tier;
        float age{0.625F};
        float depth{0.75F};
        bool reverseDepth{};
    };

    constexpr auto billboard = Topology::CameraFacingBillboard;
    constexpr std::array fixtures{Fixture{Topology::InstancedMesh, Standard}, Fixture{billboard, Standard},
                                  Fixture{Topology::RibbonStrip, Standard},   Fixture{billboard, Compact},
                                  Fixture{billboard, Standard, 0, 1},         Fixture{billboard, Standard, 0.25F, 0.875F},
                                  Fixture{billboard, Standard, 1, 1},         Fixture{billboard, Standard, 0.5F, 0.25F, true},
                                  Fixture{billboard, Standard, 0, 0.5F}};
    for (const auto &fixture : fixtures) {
        const std::array samples{fixture.depth};
        VfxDrawView view{.sceneDepth = samples, .depthWidth = 1, .depthHeight = 1};
        view.reverseDepth = fixture.reverseDepth;
        VfxRenderInstance input{.particle = 1, .position = {0, 0, 0.5F}, .size = {1, 1}, .packedColor = 0x804020ff};
        if (fixture.topology == billboard) {
            input.atlasRows = 2;
            input.atlasColumns = 2;
            input.lifetimeFraction = fixture.age;
            const Horo::Vfx::VfxExtractionBudget budget{.materialTier = fixture.tier};
            input.softDepthRange = budget.ResolveSoftDepthRange(0.5F);
        }
        if (fixture.topology == Topology::RibbonStrip) {
            input.size.x = 0.25F;
            input.ribbonAxis = {1.5F, 0, 0};
        }
        const auto packed = PackVfxDrawInstance(input, fixture.topology, view);
        if (packed.HasError())
            return 1;
        for (const auto component : packed.Value().clipFromLocal)
            std::cout << component << ' ';
        for (const auto component : packed.Value().linearColor)
            std::cout << component << ' ';
        std::cout << '\n';
    }
}
