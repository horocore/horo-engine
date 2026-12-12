#include "InspectorComponentCard.h"
#include "InspectorComponentWidgets.h"
#include "definitions/character/CharacterGeometryFields.h"
#include "definitions/character/CharacterMovementFields.h"

#include <algorithm>
#include <array>
#include <span>

namespace Horo::Editor::InspectorComponentWidgets {
    using namespace InspectorPanelDetail;

    namespace {
        /** @brief Accumulates semantic edit events while every shared control is still drawn. */
        void Merge(Ui::PropertyEditResult &target, const Ui::PropertyEditResult &value) noexcept {
            target.changed |= value.changed;
            target.committed |= value.committed;
        }

        /** @brief Uses the existing shared localized boolean row without a raw ImGui checkbox. */
        [[nodiscard]] bool Boolean(const char *key, bool &value, const EditorGuiContext &context) {
            const std::array entries{context.localization.Get("editor", "workspace.value.off").c_str(),
                                     context.localization.Get("editor", "workspace.value.on").c_str()};
            int selected = value ? 1 : 0;
            const bool changed =
                Ui::DrawComboPropRow(context.localization.Get("editor", key).c_str(), key, selected, entries, context.theme.fonts);
            if (changed)
                value = selected != 0;
            return changed;
        }

        /** @brief Draws capsule dimensions in canonical meters, independent of visual hierarchy scale. */
        [[nodiscard]] Ui::PropertyEditResult Capsule(Runtime::PhysicsCapsuleCollider &shape, bool crouched,
                                                     const EditorGuiContext &context) {
            const char *radius = crouched ? "workspace.inspector.character.crouched_radius" : "workspace.inspector.character.radius";
            const char *height =
                crouched ? "workspace.inspector.character.crouched_half_height" : "workspace.inspector.character.half_height";
            Ui::PropertyEditResult result;
            Merge(result, Ui::DrawFloatPropRow(context.localization.Get("editor", radius).c_str(), radius, shape.radiusMeters,
                                               context.theme.fonts));
            Merge(result, Ui::DrawFloatPropRow(context.localization.Get("editor", height).c_str(), height,
                                               shape.cylindricalHalfHeightMeters, context.theme.fonts));
            return result;
        }

        /** @brief Draws finite geometry/basis fields and an explicit optional crouched capsule. */
        [[nodiscard]] Ui::PropertyEditResult Geometry(Runtime::CharacterSceneGeometry &geometry, const EditorGuiContext &context) {
            auto result = InspectorFields::Draw(geometry, context);
            if (bool crouched = geometry.crouchedCapsule.has_value(); Boolean("workspace.inspector.character.crouch", crouched, context)) {
                if (crouched)
                    geometry.crouchedCapsule =
                        Runtime::PhysicsCapsuleCollider{geometry.capsule.radiusMeters, geometry.capsule.cylindricalHalfHeightMeters * 0.5F};
                else
                    geometry.crouchedCapsule.reset();
                result.changed = true;
                result.committed = true;
            }
            if (geometry.crouchedCapsule)
                Merge(result, Capsule(*geometry.crouchedCapsule, true, context));
            return result;
        }

        /** @brief Keeps unresolved IDs visible while offering only project-owned surfaces and explicit inheritance. */
        [[nodiscard]] bool Surface(std::optional<Physics::SurfaceMaterialId> &value, const Physics::SurfaceCatalogSnapshot *catalog,
                                   const EditorGuiContext &context) {
            const bool available = catalog && catalog->IsValid();
            const auto entries = available ? catalog->Entries() : std::span<const Physics::SurfaceCatalogEntry>{};
            const auto found = value ? std::ranges::find(entries, *value, &Physics::SurfaceCatalogEntry::id) : entries.end();
            const bool missing = value && found == entries.end();
            const int count = static_cast<int>(entries.size());
            const int unresolved = count + 1;
            int selected{};
            if (value)
                selected = missing ? unresolved : static_cast<int>(found - entries.begin()) + 1;
            const auto &inherit = context.localization.Get("editor", "workspace.inspector.character.surface_inherit");
            const auto retained = missing ? value->ToString() : std::string{};
            std::string disambiguated;
            const Ui::ComboItemSource source{.label = [&](int row) {
                if (row == 0)
                    return inherit.c_str();
                if (row == unresolved)
                    return retained.c_str();
                const auto &entry = entries[static_cast<std::size_t>(row - 1)];
                if (std::ranges::none_of(entries, [&](const auto &other) {
                    return entry.id != other.id && entry.displayName == other.displayName;
                }))
                    return entry.displayName.c_str();
                disambiguated = entry.displayName + " (" + entry.id.ToString() + ")";
                return disambiguated.c_str();
            }, .enabled = [unresolved](int row) {
                return row != unresolved;
            }};
            const auto identity = [&](int row) {
                if (row == 0)
                    return std::string{"inherit"};
                return row == unresolved ? retained : entries[static_cast<std::size_t>(row - 1)].id.ToString();
            };
            constexpr auto key = "workspace.inspector.character.surface";
            const bool changed = Ui::DrawComboPropRow(context.localization.Get("editor", key).c_str(), key, selected,
                                                      count + 1 + (missing ? 1 : 0), source, context.theme.fonts, identity);
            if (changed && selected >= 0 && selected <= count) {
                if (selected == 0)
                    value.reset();
                else
                    value = entries[static_cast<std::size_t>(selected - 1)].id;
                return true;
            }
            if (!available || missing) {
                const auto message =
                    available ? "workspace.inspector.character.surface_missing" : "workspace.inspector.character.surface_unavailable";
                Ui::Hint(context.localization.Get("editor", message).c_str(), context.theme.fonts);
            }
            return false;
        }

        /** @brief Keeps bounded invalid UUID/decimal text visible while only the reducer admits complete typed bindings. */
        [[nodiscard]] Ui::PropertyEditResult Bindings(InspectorCharacterBindings &bindings, const EditorGuiContext &context) {
            constexpr std::array keys{"workspace.inspector.character.profile",         "workspace.inspector.character.query",
                                      "workspace.inspector.character.material",        "workspace.inspector.character.slot",
                                      "workspace.inspector.character.required_layer",  "workspace.inspector.character.required_profile",
                                      "workspace.inspector.character.excluded_object", "workspace.inspector.character.excluded_body",
                                      "workspace.inspector.character.contacts"};
            Ui::PropertyEditResult result;
            for (std::size_t index = 0; index < keys.size(); ++index) {
                Ui::DrawPropRow(context.localization.Get("editor", keys[index]).c_str(), "", context.theme.fonts);
                result.changed |=
                    Ui::InputTextControl(keys[index], bindings.text[index], 65, context.theme.fonts, {.error = !bindings.valid});
                result.committed |= ImGui::IsItemDeactivatedAfterEdit();
            }
            return result;
        }
    }  // namespace

    /** @copydoc DrawCharacter */
    InspectorCharacterEdit DrawCharacter(std::optional<Runtime::CharacterControllerComponent> &character,
                                         InspectorCharacterBindings &bindings, const EditorGuiContext &context,
                                         const Physics::SurfaceCatalogSnapshot *surfaces) {
        if (!character)
            return {};
        Ui::Card card(Ui::CardProps{.id = "##CharacterControllerCard"});
        const auto header = DrawComponentTitleBar(card, context.localization.Get("editor", "workspace.inspector.character.title").c_str(),
                                                  {.enabled = character->enabled}, context);
        if (header.resetRequested) {
            character = Runtime::CharacterControllerComponent{.id = character->id,
                                                              .enabled = character->enabled,
                                                              .collision = character->collision};
            bindings.text[8] = "16";
        }
        if (header.toggleEnabledRequested)
            character->enabled = !character->enabled;
        Ui::PropertyEditResult edit{header.resetRequested || header.toggleEnabledRequested,
                                    header.resetRequested || header.toggleEnabledRequested};
        const bool cancelled = IsInspectorCardEscapeRequested();
        if (card.BeginBody()) {
            if (Surface(character->collision.defaultSurface, surfaces, context)) {
                edit.changed = true;
                edit.committed = true;
            }
            Merge(edit, Geometry(character->geometry, context));
            Merge(edit, InspectorFields::Draw(character->movement, context));
            Merge(edit, Bindings(bindings, context));
            card.Finish();
        }
        return {.changed = edit.changed,
                .committed = edit.committed,
                .cancelRequested = cancelled,
                .removeRequested = header.removeRequested};
    }
}  // namespace Horo::Editor::InspectorComponentWidgets
