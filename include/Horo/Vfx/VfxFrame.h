#pragma once

/** @file VfxFrame.h @brief Immutable scene VFX output and publication policy. */

#include "Horo/Runtime/Render/RenderWorldSnapshot.h"

#include <cstdint>

namespace Horo::Vfx {
    /** @brief Host-projected preference for tagged particle output at the immutable extraction cutoff.
     * @details Only Present permits tagged flashes. Unknown values suppress them while ordinary output and simulation continue.
     */
    enum class VfxFlashPolicy : std::uint8_t {
        Present,
        Suppress
    };

    /** @brief Typed frame-hot outcome; failure/overrun builds no heap-backed diagnostic. */
    enum class VfxExtractionStatus : std::uint8_t {
        Complete,
        BudgetExceeded,
        FramesRetained,
        InvalidFrame,
        ThreadViolation,
        InvalidParticleData,
        ShutDown
    };

    /** @brief Full frame admission/omission evidence. A batch is never partially packed. */
    struct VfxExtractionReport final {
        VfxExtractionStatus status{VfxExtractionStatus::Complete};
        std::uint32_t admittedBatches{};
        std::uint32_t admittedInstances{};
        std::uint32_t reservedDrawCalls{};
        std::uint32_t omittedBatches{};
        std::uint64_t omittedInstances{};
        Render::VfxBatchId firstOmitted{};
    };

    /** @brief Retained immutable values plus non-allocating overload report. */
    struct VfxExtractionOutcome final {
        Render::RenderWorldSnapshot snapshot;
        VfxExtractionReport report;
    };
}  // namespace Horo::Vfx
