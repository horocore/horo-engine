#pragma once

/** @file DecisionGraphCanvas.h @brief Native Decision canvas presentation and frame interaction. */

#include "Horo/Editor/EditorSurfaceIdentity.h"
#include "DecisionGraphLayoutTypes.h"
#include "../panels/DecisionDocumentIntents.h"

#include <memory>
#include <optional>
#include <span>

namespace Horo::AI {
    class DecisionBlackboardProviderMetadata;
}  // namespace Horo::AI

namespace Horo::Editor::Theme {
    struct Fonts;
}  // namespace Horo::Editor::Theme

namespace Horo::Editor {
    class ILocalizationService;
    struct DecisionGraphWorkspaceDocument;

    /** @brief Canvas selection and at most one validated edit intent for the ordinary Decision route. */
    struct DecisionCanvasInteraction final {
        std::optional<AI::DecisionNodeId> node;
        std::optional<AI::DecisionNodeId> transition;
        std::optional<AI::DecisionNodeId> revealed; /**< Focus destination confirmed in the visible native canvas. */
        std::optional<StateMachineEditRequest> edit;
        std::optional<DecisionGraphLayoutRequest> layout;
    };

    /** @brief Workspace-owned presentation adapter. Vendor types stay in the implementation. */
    class DecisionGraphCanvas final {
    public:
        DecisionGraphCanvas();
        ~DecisionGraphCanvas();
        DecisionGraphCanvas(const DecisionGraphCanvas &) = delete;
        DecisionGraphCanvas &operator=(const DecisionGraphCanvas &) = delete;

        /** @brief Renders one immutable graph using its revision-correlated native presentation session.
         * @param document Exact authored document.
         * @param localization Localized Editor graph labels.
         * @param fonts Font roles for the current Editor frame.
         * @param providers Current detached Project provider catalog, when available.
         * @return Typed selection and edit intents owned by this frame.
         */
        [[nodiscard]] DecisionCanvasInteraction Draw(const DecisionGraphWorkspaceDocument &document,
                                                     const ILocalizationService &localization, const Theme::Fonts &fonts,
                                                     const std::shared_ptr<const AI::DecisionBlackboardProviderMetadata> &providers = {});
        /** @brief Reveals one stable selected node in the exact current document revision. */
        void RequestFocus(DecisionGraphDocumentFence fence, AI::DecisionNodeId node);
        /** @brief Retires presentation sessions for closed document instances. */
        void Retain(std::span<const DecisionGraphWorkspaceDocument> documents);

    private:
        struct Impl;
        std::unique_ptr<Impl> state_;
    };
}  // namespace Horo::Editor
