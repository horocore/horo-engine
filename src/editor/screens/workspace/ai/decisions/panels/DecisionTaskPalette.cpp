#include "DecisionTaskPalette.h"

#include "../../blackboard/BlackboardWorkspaceDocument.h"
#include "Horo/AI/BlackboardUsageInspection.h"
#include "Horo/AI/DecisionAssetValidation.h"
#include "Horo/AI/DecisionGraphCompiler.h"
#include "Horo/AI/DecisionNodeRegistration.h"
#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/Localization/ILocalizationService.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <limits>
#include <ranges>
#include <string_view>

namespace Horo::Editor {
    namespace {
        /** @brief Matches literal metadata text, folding ASCII without changing UTF-8 bytes. */
        bool MatchesTaskLabel(std::string_view label, std::string_view search) {
            const auto fold = [](char value) {
                return value >= 'A' && value <= 'Z' ? static_cast<char>(value + ('a' - 'A')) : value;
            };
            return search.empty() || !std::ranges::search(label, search, {}, fold, fold).empty();
        }

        /** @brief Distinguishes a disabled task from one awaiting authoritative compatibility checks. */
        struct TaskAvailability final {
            const char *diagnostic{};
            bool blocked{};

            [[nodiscard]] bool IsVerifiedCompatible() const noexcept {
                return !blocked && diagnostic == nullptr;
            }
        };

        /** @brief Visible provider and reusable compatibility evidence for the current draw. */
        struct PaletteRow final {
            std::size_t choice{};
            std::optional<TaskAvailability> evidence;
        };

        /** @brief Changes the popup identity when any visible ordinal changes provider, even within the same catalog. */
        void TrackVisiblePaletteRows(DecisionTaskPaletteDraft &draft, std::span<const PaletteRow> rows,
                                     std::span<const DecisionTaskChoice> choices) {
            const auto identities = rows | std::views::transform([choices](const auto &row) {
                return choices[row.choice].type;
            });
            if (std::ranges::equal(identities, draft.visibleTasks))
                return;
            draft.visibleTasks.assign(identities.begin(), identities.end());
            ++draft.visibleRevision;
        }

        /** @brief Displays the first exact compiler incompatibility for a declared Blackboard requirement. */
        const char *BindingDiagnostic(const AI::DecisionBlackboardBindingIssues &issues) {
            if (issues.missingKey)
                return "workspace.decision_graph.task_missing_key";
            if (issues.typeMismatch)
                return "workspace.decision_graph.task_key_type";
            if (issues.accessMismatch)
                return "workspace.decision_graph.task_key_access";
            if (issues.presenceMismatch)
                return "workspace.decision_graph.task_key_presence";
            if (issues.missingDefault)
                return "workspace.decision_graph.task_key_default";
            return nullptr;
        }

        /** @brief Reports family-independent restrictions from the exact authoring generation. */
        const char *TaskAdmissionDiagnostic(DecisionPaletteAdmission admission) noexcept {
            using enum DecisionPaletteAdmission;
            switch (admission) {
                case Allowed:
                    return nullptr;
                case UnsupportedRole:
                    return "workspace.decision_graph.palette_role_unavailable";
                case CapabilitiesUnavailable:
                    return "workspace.decision_graph.palette_capability_unavailable";
                case PortWiringRequired:
                    return "workspace.decision_graph.palette_ports_required";
                case UnsupportedProperties:
                    return "workspace.decision_graph.palette_properties_unavailable";
                case ImplementationUnavailable:
                    return "workspace.decision_graph.palette_implementation_unavailable";
            }
            return "workspace.decision_graph.palette_implementation_unavailable";
        }

        /** @brief Checks the capacity and wiring offered by the active authoring entry point. */
        const char *TaskPlacementDiagnostic(const DecisionTaskPaletteCatalog &catalog, const DecisionTaskChoice &choice) noexcept {
            if (catalog.family != AI::DecisionPlanKind::BehaviorTree && choice.queryOutput)
                return "workspace.decision_graph.palette_query_requires_tree";
            if (catalog.family == AI::DecisionPlanKind::BehaviorTree && choice.version > std::numeric_limits<std::uint16_t>::max())
                return "workspace.decision_canvas.provider_version_mismatch";
            return nullptr;
        }

        /** @brief Reports the first incompatibility against a verified saved Blackboard schema. */
        TaskAvailability InspectTaskSchema(const AI::BlackboardSchema *schema,
                                           std::span<const AI::DecisionBlackboardRequirement> requirements) {
            if (requirements.empty())
                return {};
            if (!schema)
                return {"workspace.decision_graph.task_schema_unverified"};
            const auto keys = schema->Keys();
            for (const auto &requirement : requirements) {
                const auto key = std::ranges::lower_bound(keys, requirement.key, {}, &AI::BlackboardKeyDescriptor::key);
                const auto issues = AI::InspectDecisionBlackboardBinding(requirement, key == keys.end() ? nullptr : &*key);
                if (const auto *reason = BindingDiagnostic(issues))
                    return {reason, true};
            }
            return {};
        }

        /** @brief Uses exact provider and schema evidence without calling a provider or weakening final compiler validation. */
        TaskAvailability InspectPaletteTask(const DecisionTaskPaletteCatalog &catalog, const DecisionTaskChoice &choice) {
            if (const auto *reason = TaskAdmissionDiagnostic(choice.admission))
                return {reason, true};
            if (const auto *reason = TaskPlacementDiagnostic(catalog, choice))
                return {reason, true};
            if (!catalog.providers)
                return {"workspace.decision_canvas.provider_catalog_unavailable"};
            const auto descriptors = catalog.providers->Descriptors();
            const auto descriptor = std::ranges::lower_bound(descriptors, choice.type, {}, &AI::DecisionNodeDescriptor::type);
            if (descriptor == descriptors.end() || descriptor->type != choice.type || descriptor->origin.provider != choice.provider ||
                descriptor->origin.kind != choice.source)
                return {"workspace.decision_canvas.provider_missing", true};
            if (descriptor->origin.version != choice.version)
                return {"workspace.decision_canvas.provider_version_mismatch", true};
            return InspectTaskSchema(catalog.schema, descriptor->requirements);
        }
    }  // namespace

    /** @copydoc DrawDecisionPackageTrustRequired */
    void DrawDecisionPackageTrustRequired(bool required, const EditorGuiContext &context) {
        if (required) {
            Ui::WrappedText(ImGui::GetContentRegionAvail().x,
                            context.localization.Get("editor", "workspace.packages.execution_trust_required"), Theme::Warn(),
                            context.theme.fonts);
        }
    }

    /** @copydoc FindSavedDecisionSchema */
    const BlackboardSchemaDocumentSnapshot *FindSavedDecisionSchema(std::span<const BlackboardWorkspaceDocument> documents,
                                                                    const AI::DecisionGraphSource &source) {
        const BlackboardSchemaDocumentSnapshot *matched{};
        for (const auto &document : documents) {
            const auto &snapshot = document.snapshot;
            if (!snapshot.source || !snapshot.schema || !snapshot.sourceDigest || snapshot.dirty || snapshot.conflict)
                continue;
            if (snapshot.schema->Identity() != source.blackboard || !source.blackboardVersion.Contains(snapshot.schema->Version()))
                continue;
            if (matched)
                return nullptr;
            matched = &snapshot;
        }
        return matched;
    }

    namespace {
        /** @brief Shows only filter values contributed by this family and keeps selection in typed state. */
        template <typename Kind, std::size_t Size>
        void DrawTaskFilter(const ILocalizationService &localization, const Theme::Fonts &fonts, const char *id, const char *label,
                            const std::array<bool, Size> &present, const std::array<const char *, Size> &names,
                            std::optional<Kind> &filter) {
            std::array<std::size_t, Size> choices;
            int count{};
            int selected{};
            for (std::size_t index = 0; index < Size; ++index) {
                if (present[index]) {
                    choices[static_cast<std::size_t>(count++)] = index;
                    if (filter == static_cast<Kind>(index))
                        selected = count;
                }
            }
            if (selected == 0)
                filter.reset();
            if (count == 0)
                return;
            Ui::FieldLabel(localization.Get("editor", label).c_str(), fonts);
            const Ui::ComboItemSource items{.label = [&](int row) {
                const auto *key = row == 0 ? "workspace.decision_graph.task_filter_all" : names[choices[static_cast<std::size_t>(row - 1)]];
                return localization.Get("editor", key).c_str();
            }};
            if (Ui::ComboControl(id, &selected, count + 1, items, fonts))
                filter = selected == 0 ? std::nullopt : std::optional{static_cast<Kind>(choices[static_cast<std::size_t>(selected - 1)])};
        }

        /** @brief Projects capability and provider origin values from the existing admitted task choices. */
        void DrawTaskMetadataFilters(const ILocalizationService &localization, const Theme::Fonts &fonts,
                                     std::span<const DecisionTaskChoice> choices, DecisionTaskPaletteDraft &draft) {
            constexpr auto CapabilityCount = static_cast<std::size_t>(AI::AiCapability::Count);
            constexpr auto OriginCount = static_cast<std::size_t>(AI::DecisionDescriptorSourceKind::Count);
            constexpr auto RoleCount = static_cast<std::size_t>(AI::DecisionNodeRole::Count);
            constexpr std::array CapabilityLabels{"workspace.decision_graph.task_filter_behavior",
                                                  "workspace.decision_graph.task_filter_navigation",
                                                  "workspace.decision_graph.task_filter_perception"};
            constexpr std::array OriginLabels{"workspace.decision_graph.task_filter_native", "workspace.decision_graph.task_filter_package",
                                              "workspace.decision_graph.task_filter_script"};
            constexpr std::array RoleLabels{"workspace.decision_graph.task_filter_role_task",
                                            "workspace.decision_graph.task_filter_role_condition",
                                            "workspace.decision_graph.task_filter_role_service"};
            AI::AiCapabilitySet capabilities;
            std::array<bool, OriginCount> origins{};
            std::array<bool, RoleCount> roles{};
            for (const auto &choice : choices) {
                capabilities = capabilities.Union(choice.capabilities);
                const auto origin = static_cast<std::size_t>(choice.source);
                if (origin < origins.size())
                    origins[origin] = true;
                const auto role = static_cast<std::size_t>(choice.role);
                if (role < roles.size())
                    roles[role] = true;
            }
            std::array<bool, CapabilityCount> present{};
            for (std::size_t index = 0; index < present.size(); ++index)
                present[index] = capabilities.Contains(static_cast<AI::AiCapability>(index));
            DrawTaskFilter(localization, fonts, "##DecisionTaskCapability", "workspace.decision_graph.task_filter_capability", present,
                           CapabilityLabels, draft.capability);
            if (std::ranges::count(origins, true) > 1)
                DrawTaskFilter(localization, fonts, "##DecisionTaskOrigin", "workspace.decision_graph.task_filter_origin", origins,
                               OriginLabels, draft.origin);
            else
                draft.origin.reset();
            if (std::ranges::count(roles, true) > 1)
                DrawTaskFilter(localization, fonts, "##DecisionTaskRole", "workspace.decision_graph.task_filter_role", roles, RoleLabels,
                               draft.role);
            else
                draft.role.reset();
        }

        /** @brief Applies exact descriptor filters without changing the catalog or the current selected type. */
        bool MatchesTaskMetadata(const DecisionTaskChoice &choice, const DecisionTaskPaletteDraft &draft) noexcept {
            return (!draft.capability || choice.capabilities.Contains(*draft.capability)) &&
                   (!draft.origin || choice.source == *draft.origin) && (!draft.role || choice.role == *draft.role);
        }
    }  // namespace

    /** @copydoc DrawDecisionTaskPalette(const DecisionTaskPaletteCatalog &, DecisionTaskPaletteDraft &, const ILocalizationService &, const
     * Theme::Fonts &, bool &) */
    const DecisionTaskChoice *DrawDecisionTaskPalette(const DecisionTaskPaletteCatalog &catalog, DecisionTaskPaletteDraft &draft,
                                                      const ILocalizationService &localization, const Theme::Fonts &fonts,
                                                      bool &textInputOwned) {
        if (draft.catalogRevision != catalog.revision) {
            draft.catalogRevision = catalog.revision;
            draft.selected = {};
        }
        const auto choices = catalog.choices;
        if (choices.empty()) {
            draft.capability.reset();
            draft.origin.reset();
            draft.role.reset();
            TrackVisiblePaletteRows(draft, {}, choices);
            return nullptr;
        }

        const auto text = [&](std::string_view key) -> const std::string & {
            return localization.Get("editor", key);
        };
        Ui::FieldLabel(text("workspace.decision_graph.palette_registered_nodes").c_str(), fonts);
        static_cast<void>(Ui::InputTextControl("##DecisionTaskSearch", draft.search.data(), draft.search.size(), fonts,
                                               {.hint = text("workspace.source_edit.find").c_str()}));
        textInputOwned = textInputOwned || ImGui::IsItemActive();
        DrawTaskMetadataFilters(localization, fonts, choices, draft);
        static_cast<void>(Ui::CheckboxControl(text("workspace.decision_graph.task_filter_verified_compatible").c_str(),
                                              &draft.verifiedCompatibleOnly, fonts));

        constexpr auto Maximum = AI::DecisionNodeGeneration::MaximumNodes;
        std::array<PaletteRow, Maximum> visible;
        const std::string_view search(draft.search.begin(), std::ranges::find(draft.search, '\0'));
        int count = 0;
        int selection = 0;
        for (std::size_t index = 0; index < std::min(choices.size(), Maximum); ++index) {
            if (!MatchesTaskMetadata(choices[index], draft) || !MatchesTaskLabel(choices[index].label, search))
                continue;
            PaletteRow row{.choice = index};
            if (draft.verifiedCompatibleOnly) {
                row.evidence = InspectPaletteTask(catalog, choices[index]);
                if (!row.evidence->IsVerifiedCompatible())
                    continue;
            }
            visible[static_cast<std::size_t>(count++)] = row;
            if (choices[index].type == draft.selected)
                selection = count;
        }
        TrackVisiblePaletteRows(draft, std::span{visible}.first(static_cast<std::size_t>(count)), choices);
        if (count == 0) {
            Ui::WrappedText(ImGui::GetContentRegionAvail().x, text("workspace.source_edit.no_match"), Theme::Text(), fonts);
            return nullptr;
        }
        const auto &placeholder = text("workspace.decision_graph.select_task");
        const auto choice = [&](int row) -> const DecisionTaskChoice & {
            return choices[visible[static_cast<std::size_t>(row - 1)].choice];
        };
        const auto availability = [&](int row) {
            if (row == 0)
                return TaskAvailability{};
            auto &entry = visible[static_cast<std::size_t>(row - 1)];
            if (!entry.evidence)
                entry.evidence = InspectPaletteTask(catalog, choices[entry.choice]);
            return *entry.evidence;
        };
        auto selectedAvailability = availability(selection);
        if (selectedAvailability.blocked)
            selection = 0;
        const Ui::ComboItemSource items{
            .label =
                [&](int row) {
            return row == 0 ? placeholder.c_str() : choice(row).label.c_str();
        },
            .enabled =
                [&](int row) {
            return !availability(row).blocked;
        },
            .disabledTooltip = [&](int row) -> const char * {
            const auto *diagnostic = availability(row).diagnostic;
            return diagnostic ? text(diagnostic).c_str() : nullptr;
        },
        };
        // A popup can reuse row ordinals only for the same catalog and ordered visible providers.
        std::array<char, std::numeric_limits<std::uint64_t>::digits10 + 1> revisionId;
        const auto revision = std::to_chars(revisionId.data(), revisionId.data() + revisionId.size(), catalog.revision);
        ImGui::PushID(revisionId.data(), revision.ptr);
        const auto visibility = std::to_chars(revisionId.data(), revisionId.data() + revisionId.size(), draft.visibleRevision);
        ImGui::PushID(revisionId.data(), visibility.ptr);
        const bool changed = Ui::ComboControl("##DecisionTaskChoice", &selection, count + 1, items, fonts);
        ImGui::PopID();
        ImGui::PopID();
        if (changed) {
            draft.selected = selection == 0 ? AI::DecisionNodeTypeId{} : choice(selection).type;
            selectedAvailability = availability(selection);
        }
        if (selectedAvailability.diagnostic)
            Ui::WrappedText(ImGui::GetContentRegionAvail().x, text(selectedAvailability.diagnostic), Theme::Muted(), fonts);
        return selection == 0 ? nullptr : &choice(selection);
    }

    /** @copydoc DrawDecisionTaskPalette(const DecisionTaskPaletteCatalog &, DecisionTaskPaletteDraft &, const EditorGuiContext &, bool &)
     */
    const DecisionTaskChoice *DrawDecisionTaskPalette(const DecisionTaskPaletteCatalog &catalog, DecisionTaskPaletteDraft &draft,
                                                      const EditorGuiContext &context, bool &textInputOwned) {
        return DrawDecisionTaskPalette(catalog, draft, context.localization, context.theme.fonts, textInputOwned);
    }
}  // namespace Horo::Editor
