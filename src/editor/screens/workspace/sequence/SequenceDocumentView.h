#pragma once

/** @file SequenceDocumentView.h @brief Borrowed Sequence document presentation and timeline update intent. */

#include "Horo/Editor/EditorSurfaceIdentity.h"
#include "Horo/Editor/SequenceTimelineState.h"

#include <optional>

namespace Horo::Cinematic {
    class SequenceAsset;
}

namespace Horo::Editor {
    class ILocalizationService;

    namespace Theme {
        struct Fonts;
    }

    /** @brief Source and transient state borrowed from one open Sequence document for the current draw. */
    struct SequenceDocumentFrame final {
        DocumentInstanceId document;
        const Cinematic::SequenceAsset &asset;
        const SequenceTimelineState &timeline;
    };

    /** @brief Requests a transient timeline update for the document presented in the frame. */
    struct SequenceTimelineIntent final {
        DocumentInstanceId document;
        SequenceTimelineState timeline;
    };

    /** @brief Draws the shared Sequence timeline with localized workspace labels.
     * @param frame Active document instance and its immutable source and timeline evidence.
     * @param localization Workspace localization service. @param fonts Shared editor typography.
     * @return The transient timeline update when interacted with, otherwise no intent. */
    [[nodiscard]] std::optional<SequenceTimelineIntent> DrawSequenceDocumentView(const SequenceDocumentFrame &frame,
                                                                                 const ILocalizationService &localization,
                                                                                 const Theme::Fonts &fonts);
}  // namespace Horo::Editor
