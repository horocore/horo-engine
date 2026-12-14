#include "editor/screens/workspace/panels/global_dock/panes/physics/GlobalDockPhysicsPane.h"

#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorTheme.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "editor/screens/workspace/panels/global_dock/GlobalDockPaneChrome.h"
#include "editor/screens/workspace/panels/global_dock/GlobalDockPaneLayout.h"

#include <algorithm>
#include <array>
#include <format>
#include <string>

namespace Horo::Editor {
    namespace {
        using Category = PhysicsPaneCategory;
        using Endpoint = PhysicsPaneEndpoint;
        using Tone = GlobalDockTone;
        constexpr std::array Categories{"bodies",     "shapes",  "contacts", "constraints",
                                        "broadphase", "queries", "pipeline", "character.controllers"};
        static_assert(Categories.size() == static_cast<std::size_t>(Category::Count));

        /** @brief Resolve against the active catalog, including after a locale switch. */
        const std::string &Label(const EditorGuiContext &context, std::string_view key) {
            return GlobalDockPhysicsPane::kTextScope.Text(context.localization, key);
        }

        /** @brief Use the current dock width and font role for all wrapped evidence. */
        void Line(const EditorGuiContext &context, std::string_view text, Tone tone = Tone::Neutral) {
            DrawGlobalDockWrappedText(std::max(1.F, ImGui::GetContentRegionAvail().x), text, tone, context.theme.fonts);
        }

        /** @brief Retain exact technical values when the localized caption changes. */
        std::string Detail(const PhysicsDebugTableRow &row, const EditorGuiContext &context) {
            const auto &label = Label(context, row.detailKey);
            return row.value.empty() ? label : std::format("{} {}", label, row.value);
        }

        /** @brief Keep the age visible even if movement is absent after spawn or teleport. */
        void DrawCharacterDetails(const CharacterPaneDetails &details, const EditorGuiContext &context) {
            Line(context, std::format("{} {} · {} {} · {} {}", Label(context, "character.source"), details.sourceTick,
                                      Label(context, "character.age"), details.age, Label(context, "character.state_revision"),
                                      details.stateRevision));
            Line(context, std::format("{} {} / {} (+{})", Label(context, "character.probes"), details.probes, details.probeCapacity,
                                      details.omittedProbes));
            if (!details.contacts)
                return;
            Line(context, std::format("{} {} (+{})", Label(context, "character.contacts"), *details.contacts, details.omittedContacts));
            if (details.slopeDegrees)
                Line(context, std::format("{} {:.3f}°", Label(context, "character.slope"), *details.slopeDegrees));
            if (details.platform)
                Line(context, std::format("{} {}", Label(context, "character.platform"), *details.platform));
            if (details.truncated)
                Line(context, Label(context, "character.truncated"), Tone::Warning);
        }

        /** @brief Stable column meanings for each category. */
        std::array<const char *, 2> Columns(Category category) {
            switch (category) {
                case Category::Body:
                    return {"body", "related"};
                case Category::Shape:
                    return {"shape", "body"};
                case Category::Constraint:
                    return {"constraint", "bodies"};
                case Category::Query:
                    return {"body", "shape"};
                case Category::Character:
                    return {"character.owner", "character.controller"};
                case Category::Pipeline:
                    return {"commands", "events"};
                default:
                    return {"first", "second"};
            }
        }
    }  // namespace

    /** @copydoc GlobalDockPhysicsPane::Draw */
    void GlobalDockPhysicsPane::Draw(const ImVec2 &origin, float width, const EditorGuiContext &context) {
        const auto metrics = ResolveGlobalDockPaneMetrics();
        const float height = std::max(1.F, ImGui::GetWindowPos().y + ImGui::GetWindowHeight() - origin.y);
        const auto regions = ResolveGlobalDockPaneRegions(origin, width, height, {.hasToolbar = true});
        DrawGlobalDockToolbarSurface(regions.toolbarOrigin, regions.toolbarWidth, metrics.toolbarHeight);
        const ImVec2 search{regions.toolbarOrigin.x + metrics.toolbarPaddingX,
                            regions.toolbarOrigin.y + (metrics.toolbarHeight - metrics.controlHeight) * 0.5F};
        static_cast<void>(DrawGlobalDockSearchControl(search, std::max(1.F, regions.toolbarWidth - 2 * metrics.toolbarPaddingX),
                                                      "##PhysicsSearch", m_search, Label(context, "search"), context.theme.fonts));
        ImGui::SetCursorScreenPos(regions.contentOrigin);
        if (ImGui::BeginChild("##PhysicsDebugger", {regions.contentWidth, regions.contentHeight}, false,
                              ImGuiWindowFlags_NoSavedSettings)) {
            std::array<const char *, Categories.size()> items{};
            std::ranges::transform(Categories, items.begin(), [&](const char *key) {
                return Label(context, key).c_str();
            });
            ImGui::SetNextItemWidth(std::max(1.F, ImGui::GetContentRegionAvail().x));
            if (Ui::ComboControl("PhysicsCategory", &m_category, items.data(), static_cast<int>(items.size()), context.theme.fonts,
                                 {.height = GlobalDockLayout::ControlHeight,
                                  .componentSize = Ui::ComponentSize::Small,
                                  .surface = Ui::ComboControlSurface::BottomDockToolbar}))
                ClearSelection();
            const auto category = static_cast<Category>(m_category);
            const auto frame = m_read ? m_read() : nullptr;
            if (!frame || !frame->observation) {
                m_source.reset();
                ClearSelection();
                Line(context, Label(context, "disconnected"));
            } else if (frame->observation->stamp != frame->current || !frame->current.world || !frame->current.tick ||
                       !frame->current.revision) {
                ClearSelection();
                Line(context, Label(context, "stale"), Tone::Warning);
            } else if (category >= Category::Count || !frame->observation->sections[m_category].available) {
                ClearSelection();
                Line(context, Label(context, "unavailable"));
            } else {
                if (m_source.lock() != frame->observation) {
                    m_source = frame->observation;
                    if (category == Category::Character && m_controller)
                        m_selected = frame->observation->sections[m_category].FindCharacter(*m_controller);
                    else
                        ClearSelection();
                }
                DrawRecords(*frame, category, context);
            }
        }
        ImGui::EndChild();
    }

    /** @copydoc GlobalDockPhysicsPane::DrawRecords */
    void GlobalDockPhysicsPane::DrawRecords(const EditorPhysicsDebugFrame &frame, Category category, const EditorGuiContext &context) {
        const auto &section = frame.observation->sections[static_cast<std::size_t>(category)];
        Line(context,
             std::format("{} {} · {} {} · {} {} · {} {}", Label(context, "world"), frame.current.world, Label(context, "tick"),
                         frame.current.tick, Label(context, "revision"), frame.current.revision, Label(context, "records"),
                         section.rows.size()),
             Tone::Accent);
        if (section.truncated || section.dropped)
            Line(context,
                 std::format("{} {} · {} {}", Label(context, "truncated"), section.truncated, Label(context, "dropped"), section.dropped),
                 Tone::Warning);
        m_ordinals.clear();
        bool visible = false;
        for (std::size_t ordinal = 0; ordinal < section.rows.size(); ++ordinal) {
            const auto &row = section.rows[ordinal];
            const auto matches = [&](std::string_view value) {
                return GlobalDockContainsCaseInsensitive(value, m_search.data());
            };
            if (!matches(row.primary) && !matches(row.secondary) && !matches(row.value) && !matches(Label(context, row.detailKey)) &&
                !(row.character && row.character->platform && matches(*row.character->platform)))
                continue;
            const auto slot = m_ordinals.size();
            m_ordinals.push_back(ordinal);
            if (slot == m_rows.size())
                m_rows.emplace_back().cells.resize(3);
            auto &cells = m_rows[slot].cells;
            const auto color = m_selected == ordinal ? Theme::Accent() : Theme::Text();
            cells[0] = {row.primary, color};
            cells[1] = {row.secondary, color};
            cells[2] = {Detail(row, context), color};
            visible |= m_selected == ordinal;
        }
        if (!visible)
            ClearSelection();
        if (m_ordinals.empty()) {
            Line(context, Label(context, section.rows.empty() ? "empty" : "no_match"));
            return;
        }
        DrawSelection(frame, category, context);
        const auto keys = Columns(category);
        std::array<Ui::TableColumn, 3> columns{};
        const std::array labels{keys[0], keys[1], "details"};
        const auto width = std::max(1.F, ImGui::GetContentRegionAvail().x);
        const auto minWidth = ImGui::GetFontSize() * 12.F;
        float required = 0;
        for (std::size_t i = 0; i < columns.size(); ++i) {
            auto &column = columns[i];
            column.id = labels[i];
            column.label = Label(context, labels[i]);
            column.width = std::max(minWidth, ImGui::CalcTextSize(column.label.c_str()).x + 2 * ImGui::GetFontSize());
            required += column.width;
        }
        ImGui::SetNextWindowContentSize({std::max(required, width), 0});
        if (ImGui::BeginChild("##PhysicsTableArea",
                              {width, std::max(4 * ResolveGlobalDockPaneMetrics().tableRowHeight, ImGui::GetContentRegionAvail().y)}, false,
                              ImGuiWindowFlags_HorizontalScrollbar)) {
            const auto action = Ui::DrawTable({.id = "##PhysicsRecords"}, columns,
                                              std::span<const Ui::TableRow>{m_rows}.first(m_ordinals.size()), context.theme.fonts);
            if (action.activatedRow && *action.activatedRow < m_ordinals.size()) {
                ClearSelection();
                m_selected = m_ordinals[*action.activatedRow];
                if (const auto &details = section.rows[*m_selected].character)
                    m_controller = details->key;
            }
        }
        ImGui::EndChild();
    }

    /** @copydoc GlobalDockPhysicsPane::DrawSelection */
    void GlobalDockPhysicsPane::DrawSelection(const EditorPhysicsDebugFrame &frame, Category category, const EditorGuiContext &context) {
        if (!m_selected)
            return;
        const auto &selected = frame.observation->sections[static_cast<std::size_t>(category)].rows[*m_selected];
        Line(context, std::format("{} · {} · {}", selected.primary, selected.secondary, Detail(selected, context)), Tone::Accent);
        if (selected.character)
            DrawCharacterDetails(*selected.character, context);
        if (Ui::TextLink("PhysicsCloseDetails", Label(context, "close").c_str(), context.theme.fonts.sansCompact, Theme::TextPx::Label())) {
            ClearSelection();
            return;
        }
        if (!frame.requestedSelection || category == Category::Pipeline || category == Category::Character)
            return;
        const auto action = [&](Endpoint endpoint, const char *label) {
            if (Ui::TextLink(label, Label(context, label).c_str(), context.theme.fonts.sansCompact, Theme::TextPx::Label()))
                *frame.requestedSelection = PhysicsPaneNavigation{m_source, category, *m_selected, endpoint};
        };
        if (category == Category::Contact || category == Category::Broadphase) {
            action(Endpoint::First, "select_first");
            action(Endpoint::Second, "select_second");
        } else
            action(Endpoint::Row, "select");
    }
}  // namespace Horo::Editor
