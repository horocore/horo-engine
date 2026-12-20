#include "InspectorBehaviorCard.h"

#include "Horo/Editor/Localization/LocalizedGui.h"
#include "Horo/Gameplay/BehaviorDescriptor.h"
#include "InspectorAction.h"
#include "InspectorComponentCard.h"
#include "editor/gameplay/ReplicationInspectorProjection.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <iterator>
#include <variant>

namespace Horo::Editor::InspectorPanelDetail {
    namespace {
        struct BehaviorFieldVisitor {
            Gameplay::BehaviorField &field;
            const std::span<const char *const, 2> enabledEntries;
            const EditorGuiContext &context;

            bool operator()(bool &fieldVal) const {
                if (int selected = fieldVal ? 1 : 0;
                    Ui::DrawComboPropRow(field.name.c_str(), "value", selected, enabledEntries, context.theme.fonts)) {
                    fieldVal = selected != 0;
                    return true;
                }
                return false;
            }

            bool operator()(double &fieldVal) const {
                auto draft = static_cast<float>(fieldVal);
                if (const auto [changed, committed] = Ui::DrawFloatPropRow(field.name.c_str(), "value", draft, context.theme.fonts);
                    committed) {
                    fieldVal = static_cast<double>(draft);
                    return true;
                }
                return false;
            }

            bool operator()(std::int64_t &fieldVal) const {
                auto draft = static_cast<float>(fieldVal);
                const auto [changed, committed] =
                    Ui::DrawFloatPropRow(field.name.c_str(), "value", draft, context.theme.fonts, Ui::FloatPropertyOptions{.speed = 1.0F});
                if (committed) {
                    fieldVal = static_cast<std::int64_t>(draft);
                    return true;
                }
                return false;
            }

            bool operator()(Math::Vec3 &fieldVal) const {
                std::array draft{fieldVal.x, fieldVal.y, fieldVal.z};
                if (const auto edit = Ui::DrawFloat3PropRow(field.name.c_str(), "value", draft, context.theme.fonts); edit.committed) {
                    fieldVal = {draft[0], draft[1], draft[2]};
                    return true;
                }
                return false;
            }

            bool operator()(const std::string &fieldVal) const {
                Ui::DrawPropRow(field.name.c_str(), fieldVal.c_str(), context.theme.fonts);
                return false;
            }

            template <typename T> bool operator()([[maybe_unused]] const T &) const noexcept {
                return false;
            }
        };

        /** @brief Renders a single behavior field through its existing typed control. */
        bool DrawBehaviorField(Gameplay::BehaviorField &field, const std::span<const char *const, 2> enabledEntries,
                               const EditorGuiContext &context) {
            ImGui::PushID(field.name.c_str());
            const bool fieldCommitted = std::visit(BehaviorFieldVisitor{field, enabledEntries, context}, field.value);
            ImGui::PopID();
            return fieldCommitted;
        }

        constexpr GuiLocalizationScope ReplicationText{"workspace.inspector.replication"};

        /** @brief Describe recipient and authority rules without reading values or linking wire IDs to similarly named properties. */
        void DrawReplicationField(const ReplicationInspectorField &field, const EditorGuiContext &context) {
            constexpr std::array conditions{"always", "initial", "owner_only", "skip_owner", "simulated", "custom"};
            constexpr std::array requirements{"required", "optional"};
            static_assert(conditions.size() == static_cast<std::size_t>(Network::ReplicationCondition::Count));
            static_assert(requirements.size() == static_cast<std::size_t>(Network::ReplicationFieldRequirement::Count));
            const auto text = [&](const char *key) -> const std::string & {
                return ReplicationText.Text(context.localization, key);
            };
            const auto condition = static_cast<std::size_t>(field.condition);
            const auto requirement = static_cast<std::size_t>(field.requirement);
            auto summary =
                std::format("{} {} · {} · {} · {}", text("field"), field.id.Value(),
                            text(requirement < requirements.size() ? requirements[requirement] : "unavailable"),
                            text(field.writePolicy == Network::ReplicationWritePolicy::AuthorityServerOnly ? "server" : "unavailable"),
                            text(condition < conditions.size() ? conditions[condition] : "unavailable"));
            if (field.condition == Network::ReplicationCondition::Custom && field.customCondition)
                summary += std::format(" {}", field.customCondition->Value());
            std::format_to(std::back_inserter(summary), "\n{} {} · {} {} · {} {}.{}\n{} {} · {} {}", text("value_type"),
                           field.valueType.Value(), text("codec"), field.codec.Value(), text("introduced"), field.introducedVersion.major,
                           field.introducedVersion.minor, text("max_bytes"), field.limits.maximumEncodedBytes, text("max_elements"),
                           field.limits.maximumElementCount);
            Ui::Hint(summary.c_str(), context.theme.fonts);
        }

        /** @brief Retired IDs reserve wire identities and have no current value, condition or authoring action. */
        void DrawReplicationFields(const ReplicationInspectorSchema &schema, const EditorGuiContext &context) {
            for (const auto &field : schema.fields)
                DrawReplicationField(field, context);
            for (const auto id : schema.tombstonedFields) {
                const auto line = std::format("{} {}", ReplicationText.Text(context.localization, "retired_field"), id.Value());
                Ui::Hint(line.c_str(), context.theme.fonts);
            }
        }

        /** @brief Gameplay versions select the attachment. Wire compatibility is independent and comes only from the publication. */
        std::optional<ProjectPath> DrawBehaviorReplication(const ReplicationInspectorProjection &projection,
                                                           const Gameplay::BehaviorComponent &attached,
                                                           const Gameplay::BehaviorDescriptor &descriptor,
                                                           const EditorGuiContext &context) {
            if (projection.stale || projection.duplicate || !attached.typeId.IsValid() || descriptor.typeId != attached.typeId ||
                descriptor.schemaVersion != attached.schemaVersion)
                return std::nullopt;
            const ProjectPath *source = nullptr;
            std::size_t matchingSchemas{};
            for (const auto &schema : projection.schemas) {
                if (schema.kind != ReplicationInspectorOwner::Behavior || schema.typeId != attached.typeId.Value())
                    continue;
                ++matchingSchemas;
                const auto &fonts = context.theme.fonts;
                const auto heading = std::format("{} {} · {}.{}", ReplicationText.Text(context.localization, "schema"), schema.id.Value(),
                                                 schema.version.major, schema.version.minor);
                ImGui::PushTextWrapPos(0.0F);
                Ui::FieldLabel(heading.c_str(), fonts);
                ImGui::PopTextWrapPos();
                const auto &range = schema.compatibility;
                const auto details = std::format("{} · {} · {} {}.{}–{}.{}", schema.module,
                                                 ReplicationText.Text(context.localization, schema.scripted ? "scripted" : "native"),
                                                 ReplicationText.Text(context.localization, "compatible"), range.minimum.major,
                                                 range.minimum.minor, range.maximum.major, range.maximum.minor);
                Ui::Hint(details.c_str(), fonts);
                DrawReplicationFields(schema, context);
                if (schema.scripted && schema.scriptSource)
                    source = &*schema.scriptSource;
            }
            if (matchingSchemas != 1 || !source)
                return std::nullopt;

            ImGui::PushID(source->String().c_str());
            const bool open =
                InspectorFields::DrawAction(ReplicationText.Text(context.localization, "open_script").c_str(), context.theme.fonts, true);
            ImGui::PopID();
            if (open)
                return *source;
            return std::nullopt;
        }

        /** @brief Healthy publications with no project-level warnings need no diagnostics card. */
        bool HasDiagnostics(const ReplicationInspectorProjection &projection) noexcept {
            return projection.stale || projection.failed || projection.duplicate || projection.overflow || !projection.diagnostics.empty();
        }

        /** @brief Unresolved declarations belong to the project inventory and cannot identify the selected attachment. */
        void DrawDeclarationProblem(const Network::ReplicationDeclarationDiagnostic &diagnostic, const EditorGuiContext &context) {
            constexpr std::array problems{"malformed",   "duplicate",     "missing_module", "unknown_schema",
                                          "wrong_owner", "wrong_version", "wrong_field"};
            static_assert(problems.size() == static_cast<std::size_t>(Network::ReplicationDeclarationProblem::Count));
            const auto problem = static_cast<std::size_t>(diagnostic.problem);
            const auto text = [&](const char *key) -> const std::string & {
                return ReplicationText.Text(context.localization, key);
            };
            auto line =
                std::format("{} · {} · {} {}", text(diagnostic.blocking ? "blocking" : "omitted"),
                            text(problem < problems.size() ? problems[problem] : "unavailable"), text("schema"), diagnostic.schema.Value());
            if (!diagnostic.owner.value.empty())
                line += std::format(" · {}", diagnostic.owner.value);
            if (diagnostic.field)
                line += std::format(" · {} {}", text("field"), diagnostic.field->Value());
            if (diagnostic.expectedVersion.IsValid())
                line += std::format(" · {} {}.{}", text("expected"), diagnostic.expectedVersion.major, diagnostic.expectedVersion.minor);
            if (diagnostic.registeredVersion)
                line += std::format(" · {} {}.{}", text("registered"), diagnostic.registeredVersion->major,
                                    diagnostic.registeredVersion->minor);
            if (diagnostic.blocking)
                Ui::ErrorText(line.c_str(), context.theme.fonts);
            else
                Ui::Hint(line.c_str(), context.theme.fonts);
        }

    }  // namespace

    /** @copydoc DrawReplicationDiagnostics */
    void DrawReplicationDiagnostics(const ReplicationInspectorProjection *projection, const EditorGuiContext &context) {
        if (!projection || !HasDiagnostics(*projection))
            return;
        const auto &fonts = context.theme.fonts;
        Ui::Card card({.id = "##ProjectReplication"});
        card.DrawTitleBar({.id = "title", .title = ReplicationText.Text(context.localization, "project").c_str(), .fonts = fonts});
        if (!card.BeginBody())
            return;
        if (projection->stale) {
            Ui::ErrorText(ReplicationText.Text(context.localization, "stale").c_str(), fonts);
            if (!projection->rejectedLuaCandidate)
                return;
            Ui::Hint(ReplicationText.Text(context.localization, "rejected_lua").c_str(), fonts);
        } else if (projection->duplicate || projection->failed)
            Ui::ErrorText(ReplicationText.Text(context.localization, projection->duplicate ? "duplicate" : "failed").c_str(), fonts);
        if (projection->overflow)
            Ui::ErrorText(ReplicationText.Text(context.localization, "overflow").c_str(), fonts);
        for (const auto &diagnostic : projection->diagnostics)
            DrawDeclarationProblem(diagnostic, context);
    }

    /** @copydoc DrawBehaviorCard */
    BehaviorCardResult DrawBehaviorCard(const Gameplay::BehaviorComponent &attached, const Gameplay::BehaviorDescriptor *descriptor,
                                        const std::span<const char *const, 2> enabledEntries, const EditorGuiContext &context,
                                        const std::span<const std::string> customFields,
                                        const ReplicationInspectorProjection *replication) {
        const bool missing = descriptor == nullptr;
        const std::string sectionText =
            missing ? context.localization.Get("editor", "workspace.inspector.behavior_missing") + " — " + attached.typeId.Value()
                    : descriptor->displayName;
        BehaviorCardResult result{.edited = attached};
        Ui::Card card(Ui::CardProps{.id = "##BehaviorCard"});
        const ComponentTitleBarResult header =
            DrawComponentTitleBar(card, sectionText.c_str(),
                                  {.enabled = result.edited.enabled, .canReset = false, .canToggleEnabled = true, .canRemove = true},
                                  context);
        result.removeRequested = header.removeRequested;
        if (header.toggleEnabledRequested) {
            result.edited.enabled = !result.edited.enabled;
            result.committed = true;
        }
        if (!card.BeginBody())
            return result;

        ImGui::BeginDisabled(!result.edited.enabled);
        if (int enabled = result.edited.enabled ? 1 : 0;
            Ui::DrawComboPropRow(context.localization.Get("editor", "workspace.inspector.behavior_enabled").c_str(), "enabled", enabled,
                                 enabledEntries, context.theme.fonts)) {
            result.edited.enabled = enabled != 0;
            result.committed = true;
        }
        if (!missing) {
            for (Gameplay::BehaviorField &field : result.edited.fields)
                if (std::ranges::find(customFields, field.name) == customFields.end())
                    result.committed |= DrawBehaviorField(field, enabledEntries, context);
        }
        ImGui::EndDisabled();
        if (replication && descriptor)
            result.openScript = DrawBehaviorReplication(*replication, attached, *descriptor, context);
        return result;
    }
}  // namespace Horo::Editor::InspectorPanelDetail
