#pragma once

/** @file BuildDiagnosticNavigation.h @brief Build Output navigation exchanged with the workspace host. */

#include <cstdint>
#include <filesystem>
#include <string_view>
#include <variant>

namespace Horo::Editor {
    /** @brief Native source location requested by a selected diagnostic. */
    struct DiagnosticSourceRequest {
        std::filesystem::path absolutePath;
        std::uint32_t line{};
        std::uint32_t column{};
    };

    /** @brief Build Output source stage for committed Play Decision problems. */
    inline constexpr std::string_view PlayDecisionDiagnosticStage = "ai.decision_play";

    /** @brief Identifies the exact Play Decision diagnostic selected in Build Output. */
    struct BuildOutputPlayDecisionLink {
        std::uint64_t sequence{};
    };

    /** @brief A selected diagnostic destination, or no navigation for this frame. */
    using BuildOutputNavigation = std::variant<std::monostate, DiagnosticSourceRequest, BuildOutputPlayDecisionLink>;
}  // namespace Horo::Editor
