#pragma once

/** @file BlackboardDocumentView.h @brief Detached Blackboard schema presentation and frame results. */

#include "BlackboardDocumentIntent.h"
#include "Horo/AI/DecisionIdentityValues.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace Horo::Editor {
    class ILocalizationService;
    struct BlackboardWorkspaceDocument;

    namespace Theme {
        struct Fonts;
    }

    /** @brief Transient input and selection retained across draws of one Blackboard revision. */
    struct BlackboardDocumentDraft final {
        BlackboardDocumentFence fence;
        std::uint64_t diagnosticKeyRequest{};
        AI::BlackboardKeyId selected;
        std::string name;
        std::string numericDefault;
        std::array<std::string, 3> coordinateDefault;
        std::optional<std::size_t> collectionDefaultItem;
        AI::BlackboardKeyDescriptor proposed;
        std::optional<AI::BlackboardKeyId> replacement;
        std::size_t usagePage{};
        std::vector<std::string> rowIds;
    };

    /** @brief Localizable coverage gap and its optional technical detail. */
    struct BlackboardUsageGapRow final {
        const char *captionKey;
        std::optional<Assets::AssetId> asset;
        std::optional<AI::DecisionNodeId> node;
        const std::string *diagnosticCode{};
    };

    /** @brief A source occurrence's display address or a typed coverage gap. */
    using BlackboardUsageRow = std::variant<std::string, BlackboardUsageGapRow>;

    /** @brief Read-only review summary with row access limited to the visible page.
     * @details The host owns the publication. Its row reader borrows that exact report synchronously.
     */
    struct BlackboardUsageReviewView final {
        const std::shared_ptr<const Application::BlackboardUsageReview> &publication;
        BlackboardUsageRow (*readRow)(const Application::BlackboardUsageReview &review, std::size_t index);
        AI::BlackboardKeyId key;
        std::optional<AI::BlackboardKeyId> replacement;
        std::size_t decisionUsages{};
        std::size_t queryUsages{};
        std::size_t schemaBindings{};
        std::size_t gaps{};
        std::size_t decisionRetargets{};
        std::optional<std::size_t> validatedDecisionRoots;
        bool current{};
        bool hasCommitEvidence{};
    };

    /** @brief Active schema, optional review and command-slot state borrowed for a single draw. */
    struct BlackboardDocumentViewFrame final {
        const BlackboardWorkspaceDocument &document;
        const BlackboardUsageReviewView *usageReview{};
        bool commandPending{};
    };

    /** @brief At most one accepted intent and current-frame text input ownership. */
    struct BlackboardDocumentViewOutput final {
        std::optional<BlackboardWorkspaceRequest> request;
        bool textInputOwned{};
    };

    /** @brief Draws the active Blackboard schema using detached authoring evidence.
     * @param draft Transient selection and field state scoped to this view.
     * @param frame Borrowed authoring evidence. A pending command reserves the host's command slot.
     * @param localization Active editor localization service.
     * @param fonts Shared editor font roles.
     * @return First requested action, if admitted to the frame, and the text input latch.
     */
    [[nodiscard]] BlackboardDocumentViewOutput DrawBlackboardDocumentView(BlackboardDocumentDraft &draft,
                                                                          const BlackboardDocumentViewFrame &frame,
                                                                          const ILocalizationService &localization,
                                                                          const Theme::Fonts &fonts);
}  // namespace Horo::Editor
