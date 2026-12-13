#pragma once

/** @file GameAgentInspection.h @brief Game panel diagnostics and Play inspection presentation. */

#include "Horo/Editor/Localization/LocalizedGui.h"
#include "editor/gameplay/EditorPlayInspection.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace Horo::Editor {
    namespace Theme {
        struct Fonts;
    }

    /** @brief Message scope shared by the Game panel and its Play inspection controls. */
    inline constexpr GuiLocalizationScope kGameTextScope{"workspace.game"};

    /** @brief Presentation services borrowed for a single Game inspection draw. */
    struct GameInspectionDrawContext final {
        const ILocalizationService &localization;
        const Theme::Fonts &fonts;
    };

    /** @brief Navigation chosen from one displayed Play Decision problem. */
    enum class GameDecisionProblemAction : std::uint8_t {
        None,
        OpenGraph,
        SelectObject
    };

    /** @brief Play Decision problem and current navigation availability. */
    struct GameDecisionProblemView final {
        const EditorPlayDecisionProblem &problem;
        bool graphUnavailable{};
        bool objectAvailable{};
    };

    /** @brief Draws an exact Play Decision problem and returns at most one navigation choice.
     * @param view Current diagnostic and navigation availability.
     * @param canRequestAction Whether the host's command slot is still available.
     * @param context Borrowed message catalog and fonts.
     * @return First navigation choice requested by the user, or None.
     */
    [[nodiscard]] GameDecisionProblemAction DrawGameDecisionProblem(const GameDecisionProblemView &view, bool canRequestAction,
                                                                    const GameInspectionDrawContext &context);

    /** @brief Draws the active Scene's read-only policy in a bounded disclosure independent of agent selection.
     * @param policy Current Scene policy. @param context Borrowed message catalog and fonts.
     */
    void DrawGameAiPolicy(const EditorPlayAiPolicy &policy, const GameInspectionDrawContext &context);

    /** @brief The exact reload capability and status projected for this Game inspection draw. */
    struct GameDecisionReloadView final {
        const EditorPlayDecisionReloadRequest *request{};
        const EditorPlayDecisionReloadOutcome *outcome{};
    };

    /** @brief Visibility evidence and optional debugger command from one inspection draw. */
    struct GameAgentInspectionResult final {
        std::optional<AI::AgentHandle> visibleAgent;          /**< Exact generation whose inspector child was visible. */
        std::optional<EditorPlayDecisionDebugCommand> action; /**< The first admitted control activated this frame. */
        std::optional<EditorPlayDecisionReloadRequest> reload;
    };

    /** @brief Owns transient Game Play inspection preferences for one panel instance. */
    class GameAgentInspection final {
    public:
        /** @brief Displays and compares the bounded history for the selected Play agent.
         * @param history Tick-ordered snapshots for the selected generation, borrowed for this call.
         * @param debug Debug state, if available. Only the exact visible agent generation may use it.
         * @param canRequestAction Whether the host's command slot is still available.
         * @param context Borrowed message catalog and fonts.
         * @param reload Borrowed capability and status for the current reloadable selection.
         * @return Exact visibility evidence and at most one Decision command.
         */
        [[nodiscard]] GameAgentInspectionResult Draw(std::span<const EditorPlayAgentInspection> history,
                                                     const EditorPlayDecisionDebugState *debug, bool canRequestAction,
                                                     const GameInspectionDrawContext &context, GameDecisionReloadView reload = {});

    private:
        AI::AgentHandle inspectedAgent_;
        std::string inspectionFilter_;
        std::uint64_t comparisonTick_{};
        bool inspectionOpen_{};
    };
}  // namespace Horo::Editor
