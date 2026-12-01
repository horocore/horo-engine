#pragma once

/** @file SourceFileOpenRequest.h @brief Project source opening and close decisions for workspace callers. */

#include <cstdint>
#include <filesystem>

namespace Horo::Editor {
    /** @brief Caller that requested one source-open operation. */
    enum class SourceOpenOrigin : std::uint8_t {
        AssetActivation,
        DiagnosticNavigation,
        Command,
    };

    /** @brief Whether an open request may use the explicit external-editor fallback. */
    enum class SourceOpenMode : std::uint8_t {
        EmbeddedOnly,
        AllowExternalFallback,
    };

    /** @brief One typed source-open request shared by asset, diagnostic, and command callers. */
    struct SourceOpenRequest final {
        std::filesystem::path path;                                 /**< Absolute or project-relative candidate path. */
        SourceOpenOrigin origin{SourceOpenOrigin::Command};         /**< Request source for host telemetry/routing. */
        SourceOpenMode mode{SourceOpenMode::AllowExternalFallback}; /**< Whether fallback may be selected. */
        std::uint32_t line{};                                       /**< One-based diagnostic line, or zero when not addressed. */
        std::uint32_t column{};                                     /**< One-based diagnostic column, or zero when not addressed. */
    };

    /** @brief Explicit host decision for a revision-fenced dirty source close. */
    enum class SourceCloseDecision : std::uint8_t {
        Cancel,
        Save,
        Discard
    };
}  // namespace Horo::Editor
