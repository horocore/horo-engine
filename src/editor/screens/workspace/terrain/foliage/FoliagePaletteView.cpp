#include "FoliagePaletteView.h"

#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorTheme.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "editor/screens/workspace/terrain/foliage/FoliagePaletteModel.h"

namespace Horo::Editor {
    namespace {
        /** @brief Draws selectable rows for the exact owner-captured type catalogue. */
        void DrawTypes(const FoliagePaletteFrame &frame, FoliagePaletteIntent &intent, const EditorGuiContext &context) {
            const auto *selected = frame.palette->Active();
            const auto items = frame.palette->Items();
            if (items.empty()) {
                Ui::WrappedText(ImGui::GetContentRegionAvail().x, kFoliagePaletteText.Text(context.localization, "foliage.empty"),
                                Theme::Muted(), context.theme.fonts);
                return;
            }
            for (std::size_t index = 0; index < items.size(); ++index) {
                const auto &item = items[index];
                const bool active = selected && selected->source.type == item.source.type;
                ImGui::PushID(static_cast<int>(index));
                Ui::WrappedText(ImGui::GetContentRegionAvail().x, item.label, Theme::Text(), context.theme.fonts);
                const auto &label = kFoliagePaletteText.Text(context.localization, active ? "foliage.selected" : "foliage.select_type");
                if (Ui::Button({.label = label.c_str(),
                                .variant = active ? Ui::ButtonVariant::Primary : Ui::ButtonVariant::Secondary,
                                .enabled = frame.canEdit,
                                .style = {.width = Ui::StyleWidth::FillAvailable}}))
                    intent = {FoliagePaletteAction::ChooseType, &item};
                ImGui::PopID();
                ImGui::Spacing();
            }
        }

        /** @brief Offers transient asset creation only when workspace admission allows it. */
        void DrawCreation(const FoliagePaletteFrame &frame, FoliagePaletteIntent &intent, const EditorGuiContext &context) {
            if (Ui::Button({.label = kFoliagePaletteText.Text(context.localization, "foliage.create_type").c_str(),
                            .enabled = frame.canCreate}))
                intent = {FoliagePaletteAction::CreateType};
            if (Ui::Button({.label = kFoliagePaletteText.Text(context.localization, "foliage.create_layers").c_str(),
                            .variant = Ui::ButtonVariant::Secondary,
                            .enabled = frame.canCreate}))
                intent = {FoliagePaletteAction::CreateLayers};
        }
    }  // namespace

    /** @copydoc DrawFoliagePaletteIcon */
    void DrawFoliagePaletteIcon(ImDrawList *draw, const ImVec2 &position, const ImVec2 &size, ImU32 color) {
        const ImVec2 tip{position.x + size.x * .5F, position.y + size.y * .15F};
        draw->AddTriangle(tip, {position.x + size.x * .2F, position.y + size.y * .7F},
                          {position.x + size.x * .8F, position.y + size.y * .7F}, color);
        draw->AddLine({tip.x, position.y + size.y * .55F}, {tip.x, position.y + size.y * .9F}, color);
    }

    /** @copydoc DrawFoliagePalette */
    FoliagePaletteIntent DrawFoliagePalette(const ImVec2 &position, const ImVec2 &size, const FoliagePaletteFrame &frame,
                                         const EditorGuiContext &context) {
        FoliagePaletteIntent intent;
        ImGui::SetCursorScreenPos(position);
        ImGui::BeginChild("##foliage_palette", size);
        Ui::SectionTitle(kFoliagePaletteText.Text(context.localization, "panel.foliage_palette").c_str(), context.theme.fonts);
        if (frame.palette) {
            Ui::WrappedText(ImGui::GetContentRegionAvail().x, kFoliagePaletteText.Text(context.localization, "foliage.authoring_hint"),
                            Theme::Muted(), context.theme.fonts);
            if (Ui::Button({.label = kFoliagePaletteText.Text(context.localization, "foliage.refresh").c_str(),
                            .variant = Ui::ButtonVariant::Secondary,
                            .enabled = frame.canEdit}))
                intent = {FoliagePaletteAction::Refresh};
            DrawCreation(frame, intent, context);
            DrawTypes(frame, intent, context);
        } else {
            Ui::WrappedText(ImGui::GetContentRegionAvail().x, kFoliagePaletteText.Text(context.localization, "foliage.choose_terrain"),
                            Theme::Muted(), context.theme.fonts);
        }
        ImGui::EndChild();
        return intent;
    }
}  // namespace Horo::Editor
