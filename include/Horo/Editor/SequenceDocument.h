#pragma once

/** @file SequenceDocument.h
 * @brief Immutable sequence documents and transient timeline presentation.
 */

#include "Horo/Cinematic/SequenceAsset.h"
#include "Horo/Editor/EditorSurfaceIdentity.h"
#include "Horo/Editor/SequenceTimelineModel.h"
#include "Horo/Foundation/Sha256.h"

#include <filesystem>
#include <string_view>

namespace Horo::Editor {
    /** @brief Explicit default suffix for versioned cinematic sequence JSON sources. */
    inline constexpr std::string_view SequenceDocumentExtension = ".hsequence";

    /** @brief Workspace-owned immutable source snapshot; no scene/runtime or presentation state. */
    struct SequenceDocument final {
        DocumentIdentity identity;
        Cinematic::SequenceAsset asset;
        Sha256Digest revision; /**< Exact source bytes admitted for this session. */

        /** @brief Opens a bounded validated sequence document at an admitted project path.
         * @param identity Sequence document identity. @param absolutePath Canonical regular source file.
         * @return Immutable document or the original typed source/schema error. */
        [[nodiscard]] static Result<SequenceDocument> Open(const DocumentIdentity &identity, const std::filesystem::path &absolutePath);
    };
}  // namespace Horo::Editor
