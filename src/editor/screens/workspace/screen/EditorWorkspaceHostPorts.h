#pragma once

/** @file EditorWorkspaceHostPorts.h @brief Capabilities retained by an active workspace after host composition. */

#include "Horo/Foundation/Result.h"

#include <filesystem>
#include <functional>
#include <memory>

namespace Horo::Assets {
    class AssetImporterCatalogSnapshot;
}

namespace Horo::Editor {
    struct DiagnosticSourceRequest;
    struct SourceOpenResult;

    /** @brief Host presentation adapter for one already-validated source-open result. */
    using SourceOpenNavigator = std::function<bool(const SourceOpenResult &)>;
    /** @brief Platform navigation capability for one validated diagnostic source location. */
    using DiagnosticSourceNavigator = std::function<bool(const DiagnosticSourceRequest &)>;
    /** @brief Obtains an immutable import catalog for the supplied native project root. */
    using AssetImporterCatalogAcquisition =
        std::function<Result<std::shared_ptr<const Assets::AssetImporterCatalogSnapshot>>(const std::filesystem::path &)>;
}  // namespace Horo::Editor
