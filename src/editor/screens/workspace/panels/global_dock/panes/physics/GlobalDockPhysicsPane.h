#pragma once

/** @file GlobalDockPhysicsPane.h
 * @brief Owner-independent debugger for bounded Physics observations.
 */
#include "Horo/Editor/EditorUiTable.h"
#include "Horo/Editor/Localization/LocalizedGui.h"
#include "editor/physics/debug/PhysicsDebugPresentation.h"

#include <array>
#include <functional>
#include <utility>

struct ImVec2;

namespace Horo::Editor {
    struct EditorGuiContext;

    /** @brief Draws one observed category and optional source navigation without accessing a live world. */
    class GlobalDockPhysicsPane : public LocalizedGui {
    public:
        /** @brief Catalog scope for this embedded dock surface. */
        static constexpr GuiLocalizationScope kTextScope{"workspace.global_dock.physics"};

        /** @brief Creates a pane with its required localization scope. */
        GlobalDockPhysicsPane() : LocalizedGui(kTextScope) {}

        /** @brief Attach an owner-lane observation source. Empty on detach. */
        void Attach(std::function<std::shared_ptr<const EditorPhysicsDebugFrame>()> read) {
            m_read = std::move(read);
            m_source.reset();
            ClearSelection();
            m_rows.clear();
            m_ordinals.clear();
        }

        /** @brief Borrows the current handoff for this frame only. */
        void Draw(const ImVec2 &contentOrigin, float contentWidth, const EditorGuiContext &context);

    private:
        /** @brief Render a scrollable category with stable source ordinals. */
        void DrawRecords(const EditorPhysicsDebugFrame &frame, PhysicsPaneCategory category, const EditorGuiContext &context);
        /** @brief Show the selected record and offer only unambiguous source actions. */
        void DrawSelection(const EditorPhysicsDebugFrame &frame, PhysicsPaneCategory category, const EditorGuiContext &context);
        std::array<char, 256> m_search{};
        int m_category{};
        std::function<std::shared_ptr<const EditorPhysicsDebugFrame>()> m_read;
        std::weak_ptr<const PhysicsDebugPresentation> m_source;

        /** @brief Clear the current row and its cross-tick identity together. */
        void ClearSelection() noexcept {
            m_selected.reset();
            m_controller.reset();
        }

        std::optional<CharacterPaneKey> m_controller;
        std::optional<std::size_t> m_selected;
        std::vector<Ui::TableRow> m_rows;
        std::vector<std::size_t> m_ordinals;
    };
}  // namespace Horo::Editor
