#pragma once

/** @file DisjointAudioDSPStorage.h
 * @brief Callback storage checks for validated single-output nodes that reject in-place processing.
 */

#include "Horo/Audio/AudioDSPNode.h"

namespace Horo::Audio::DspDetail {
    /** @brief Check the entire admitted plane capacity against a writable storage region. */
    inline bool Overlaps(const AudioPlanarBlockView &block, const void *address, const std::size_t bytes) noexcept {
        if (bytes == 0)
            return false;
        const auto start = reinterpret_cast<std::uintptr_t>(address);
        for (const auto *plane : block.planes) {
            const auto base = reinterpret_cast<std::uintptr_t>(plane);
            if (base < start + bytes && start < base + block.capacityFrames * sizeof(AudioSample))
                return true;
        }
        return false;
    }

    /** @brief Check only bound state bytes. Read-only input ports may share planes with each other. */
    inline bool Aliased(const AudioDSPProcessContext &context, const std::size_t stateBytes) noexcept {
        const auto &output = context.outputs.front().block;
        if (Overlaps(output, context.stateStorage.data(), stateBytes))
            return true;
        for (const auto &input : context.inputs) {
            if (Overlaps(input.block, context.stateStorage.data(), stateBytes))
                return true;
            for (const auto *plane : input.block.planes)
                if (Overlaps(output, plane, input.block.capacityFrames * sizeof(AudioSample)))
                    return true;
        }
        return false;
    }
}  // namespace Horo::Audio::DspDetail
