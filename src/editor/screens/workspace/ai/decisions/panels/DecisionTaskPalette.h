#pragma once

#include "DecisionTaskPaletteTypes.h"

#include <span>

namespace Horo::AI {
    struct DecisionGraphSource;
}  // namespace Horo::AI

namespace Horo::Editor::Theme {
    struct Fonts;
}

namespace Horo::Editor {
    class ILocalizationService;
    struct BlackboardSchemaDocumentSnapshot;
    struct BlackboardWorkspaceDocument;
    struct EditorGuiContext;

    /** @brief Finds the uniquely open, clean schema admitted by the Decision graph.
     * @param documents Current Blackboard document projections.
     * @param source Graph declaring the schema identity and version range.
     * @return Borrowed saved schema snapshot or null for absent, dirty, conflicting or ambiguous evidence.
     */
    [[nodiscard]] const BlackboardSchemaDocumentSnapshot *FindSavedDecisionSchema(std::span<const BlackboardWorkspaceDocument> documents,
                                                                                  const AI::DecisionGraphSource &source);

    /** @brief Shows the host's exact current activation denial without adding a descriptor or granting trust. */
    void DrawDecisionPackageTrustRequired(bool required, const EditorGuiContext &context);

    /** @brief Draws the themed search and picker for the current model's registered task choices.
     * @param catalog Family-admitted choices and their optional saved schema and provider evidence.
     * @param draft Document-owned transient search and selection.
     * @param localization Labels for the visible controls and diagnostics.
     * @param fonts Editor theme fonts.
     * @param textInputOwned Set when the search owns keyboard input. Earlier ownership is retained.
     * @return Borrowed current descriptor choice, or null when no visible choice is selected.
     */
    [[nodiscard]] const DecisionTaskChoice *DrawDecisionTaskPalette(const DecisionTaskPaletteCatalog &catalog,
                                                                    DecisionTaskPaletteDraft &draft,
                                                                    const ILocalizationService &localization,
                                                                    const Theme::Fonts &fonts, bool &textInputOwned);

    /** @brief Draws the registered task picker with fonts and localization from the GUI context.
     * @param catalog Family-admitted choices and their optional saved schema and provider evidence.
     * @param draft Document-owned transient search and selection.
     * @param context Supplies editor theme fonts and localization.
     * @param textInputOwned Set when the search owns keyboard input. Earlier ownership is retained.
     * @return Borrowed current descriptor choice, or null when no visible choice is selected.
     */
    [[nodiscard]] const DecisionTaskChoice *DrawDecisionTaskPalette(const DecisionTaskPaletteCatalog &catalog,
                                                                    DecisionTaskPaletteDraft &draft, const EditorGuiContext &context,
                                                                    bool &textInputOwned);
}  // namespace Horo::Editor
