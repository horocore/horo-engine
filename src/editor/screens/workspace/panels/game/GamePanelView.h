#pragma once

/** @file GamePanelView.h @brief Game panel drawing from borrowed Play presentation state. */

#include "editor/screens/workspace/panels/game/GameAgentInspection.h"
#include "editor/screens/workspace/panels/game/GameViewportPresentation.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>

struct ImVec2;
struct ImDrawList;

namespace Horo::Editor {
    struct EditorPlayCaptionPreview;

    /** @brief Synchronous caption overlay supplied by the desktop Play composition. */
    struct GameMirrorCaptionOverlay final {
        const EditorPlayCaptionPreview *preview{};
        void (*draw)(ImDrawList &, const ImVec2 &, const ImVec2 &, const Theme::Fonts &, const EditorPlayCaptionPreview &){};
    };

    /** @brief Play and editor presentation data borrowed for one Game panel draw. */
    struct GamePanelFrame final {
        EditorPlayState state{EditorPlayState::Idle};
        EditorPlayViewSource source{EditorPlayViewSource::AuthoredCamera};
        bool simulatorAvailable{};
        std::string_view playError;
        std::optional<GameDecisionProblemView> decisionProblem;
        const EditorPlayAiPolicy *aiPolicy{};
        std::span<const EditorPlayAgentInspection> agentHistory;
        const EditorPlayDecisionDebugState *debug{};
        GameDecisionReloadView decisionReload;
        const std::string *inputMappingLabel{}; /**< Current localized name, present when the Input Mapping panel has a route. */
        bool canRequestDecisionAction{};        /**< Whether the workspace has a command slot for Decision actions. */
        GameMirrorCaptionOverlay captions;
    };

    /** @brief Logical ImGui texture binding and normalized coordinates for one draw. */
    struct GamePanelImage final {
        std::uintptr_t textureId{};
        float u0{};
        float v0{};
        float u1{1.0F};
        float v1{1.0F};
    };

    /** @brief Borrowed access to the already bound Game viewport, available only during the draw. */
    class GamePanelViewport {
    public:
        /** @brief Publishes the Game extent before reading the matching logical image.
         * @param extent Desired width and height in framebuffer pixels.
         * @return Logical image, or an empty texture identity if no image can be drawn.
         */
        [[nodiscard]] virtual GamePanelImage RequestImage(GameViewportPixelExtent extent) noexcept = 0;

        /** @brief Reports whether an admitted authored or simulator texture is ready to present. */
        [[nodiscard]] virtual bool IsReady() const noexcept = 0;

    protected:
        ~GamePanelViewport() = default;
    };

    /** @brief Requests the existing Input Mapping panel from paused Play. */
    struct GameOpenInputMapping final {};

    /** @brief One Game action to be routed by the workspace adapter. */
    using GamePanelAction = std::variant<std::monostate, GameOpenInputMapping, GameDecisionProblemAction, EditorPlayDecisionDebugCommand,
                                         EditorPlayDecisionReloadRequest>;

    /** @brief Visibility evidence and the action, if any, selected by the Game panel. */
    struct GamePanelResult final {
        std::optional<AI::AgentHandle> visibleAgent;
        GamePanelAction action;
    };

    /** @brief Draws the Game surfaces and remaining viewport area inside the panel's ImGui child.
     * @param size Available logical panel size.
     * @param frame Current Play presentation inputs.
     * @param viewport Bound viewport access, null when the editor has no renderer for this panel.
     * @param agentInspection Persistent inspection UI state owned by the panel.
     * @param context Borrowed localization catalog and fonts.
     * @return Exact inspector visibility and at most one action. Opening Input Mapping consumes the frame's action before Decision
     * controls.
     */
    [[nodiscard]] GamePanelResult DrawGamePanel(const ImVec2 &size, const GamePanelFrame &frame, GamePanelViewport *viewport,
                                                GameAgentInspection &agentInspection, const GameInspectionDrawContext &context);
}  // namespace Horo::Editor
