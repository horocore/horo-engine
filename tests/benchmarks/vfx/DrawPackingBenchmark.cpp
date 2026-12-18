#include "Horo/Runtime/Render/VfxDrawData.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
    using namespace Horo::Render;

    /** @brief Time the public packer separately from simulation, scheduling, GPU upload and rasterization. */
    void Measure(std::size_t count, VfxPrimitiveTopology topology, const char *name) {
        constexpr std::array depth{0.25F, 0.5F, 0.75F, 1.0F};
        const VfxDrawView view{.sceneDepth = depth, .depthWidth = 2, .depthHeight = 2};
        std::vector<VfxRenderInstance> input(count);
        std::vector<VfxPackedDrawInstance> output(count);
        for (std::size_t i = 0; i < count; ++i) {
            input[i] = {.particle = i + 1, .position = {0, 0, 0.5F}, .size = {0.5F, 1}, .rotation = 0.25F, .packedColor = 0x804020ff};
            if (topology == VfxPrimitiveTopology::RibbonStrip)
                input[i].ribbonAxis = {0, 1, 0};
            if (topology == VfxPrimitiveTopology::CameraFacingBillboard) {
                input[i].atlasRows = 4;
                input[i].atlasColumns = 4;
                input[i].lifetimeFraction = static_cast<float>(i % 16) / 16;
                input[i].softDepthRange = 0.5F;
            }
        }
        constexpr std::size_t warmup = 20;
        std::array<double, 120> times{};
        double checksum{};
        for (std::size_t frame = 0; frame < times.size() + warmup; ++frame) {
            const auto begin = std::chrono::steady_clock::now();
            for (std::size_t i = 0; i < count; ++i) {
                const auto packed = PackVfxDrawInstance(input[i], topology, view);
                if (packed.HasError())
                    throw std::runtime_error("VFX draw packing failed");
                output[i] = packed.Value();
            }
            const auto elapsed = std::chrono::steady_clock::now() - begin;
            if (frame >= warmup)
                times[frame - warmup] = std::chrono::duration<double, std::micro>(elapsed).count();
            for (const auto &instance : output)
                checksum += instance.linearColor[3] * instance.clipFromLocal[0];
        }
        std::ranges::sort(times);
        std::cout << name << ',' << count << ',' << times[59] << ',' << times[113] << ',' << checksum << '\n';
    }
}  // namespace

int main() {
    std::cout << "mode,instances,p50_us,p95_us,checksum\n";
    for (const auto count : {128U, 1024U, 8192U}) {
        Measure(count, VfxPrimitiveTopology::InstancedMesh, "mesh");
        Measure(count, VfxPrimitiveTopology::CameraFacingBillboard, "flipbook_depth");
        Measure(count, VfxPrimitiveTopology::RibbonStrip, "ribbon");
    }
}
