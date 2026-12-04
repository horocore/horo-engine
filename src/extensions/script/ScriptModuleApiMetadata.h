#pragma once

/** @file ScriptModuleApiMetadata.h @brief Inert script import data shared by the host and authoring tools. */

#include "Horo/Extensions/ScriptExportDescriptor.h"
#include "Horo/Foundation/ErrorCode.h"

#include <optional>
#include <string>

namespace Horo::Extensions {
    /** @brief Immutable authoring metadata for an exact declared Lua or JavaScript import. */
    struct ScriptModuleApiMetadata final {
        std::string alias;                                /**< Local alias accepted by the runtime import function. */
        std::optional<ScriptExportDescriptor> descriptor; /**< Current schema with callable functions filtered by admission. */
        std::optional<Error> unavailable;                 /**< Reason this import has no active schema. */
    };
}  // namespace Horo::Extensions
