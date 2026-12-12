#include "EnvironmentQueryAuthoringView.h"

#include "Horo/AI/BuiltinQuerySchema.h"
#include "Horo/AI/EnvironmentQueryGameplayRegistry.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/Localization/ILocalizationService.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <limits>
#include <type_traits>
#include <utility>
#include <variant>

namespace Horo::Editor {
    namespace {
        /** @brief Borrows the authored stage and descriptor for one draw after a revision change. */
        struct RetainedGameplayStage final {
            const AI::QueryAssetStage &stage;
            const AI::QueryTestDescriptor &descriptor;
        };

        /** @brief Retains selection only when the exact native test stage is still admitted in the same document. */
        std::optional<RetainedGameplayStage> FindRetainedGameplayStage(const EnvironmentQueryAuthoringFrame &frame,
                                                                       DocumentInstanceId previousDocument, AI::QueryStageId selectedStage,
                                                                       AI::QueryTestId selectedTest) {
            if (frame.fence.instance != previousDocument || !selectedStage.IsValid() || !frame.schema)
                return std::nullopt;
            const auto stages = frame.query.Stages();
            const auto stage = std::ranges::find(stages, selectedStage, &AI::QueryAssetStage::id);
            if (stage == stages.end() || stage->kind != AI::QueryStageKind::Test || stage->test != selectedTest)
                return std::nullopt;
            const auto *descriptor = frame.schema->Find(stage->test);
            if (!descriptor || !AI::IsGameplayPointTest(*descriptor) || !stage->descriptorVersion.Contains(descriptor->origin.version))
                return std::nullopt;
            return RetainedGameplayStage{*stage, *descriptor};
        }

        /** @brief Correlates the emitted action to the form's exact document and recovery evidence. */
        EnvironmentQueryEditRequest MakeEditRequest(const EnvironmentQueryAuthoringFrame &frame, EnvironmentQueryEditAction action) {
            return {.fence = frame.fence, .action = action, .recovery = frame.recovery};
        }

        /** @brief Keeps unknown contributed stages distinguishable from executable stage families. */
        std::string_view StageLabel(AI::QueryStageKind kind) {
            using enum AI::QueryStageKind;
            switch (kind) {
                case Generator:
                    return "workspace.environment_query.generator";
                case Test:
                    return "workspace.environment_query.test";
                default:
                    return "workspace.environment_query.unknown";
            }
        }

        /** @brief Displays authored stage order and emits a move scoped to one pair of adjacent tests. */
        std::optional<EnvironmentQueryStageMove> DrawStageOrder(const EnvironmentQueryAuthoringFrame &frame,
                                                                const ILocalizationService &localization, const Theme::Fonts &fonts) {
            const auto text = [&](std::string_view key) -> const std::string & {
                return localization.Get("editor", key);
            };
            const auto &earlier = text("workspace.environment_query.stage_run_earlier");
            const auto &later = text("workspace.environment_query.stage_run_later");
            const auto stages = frame.query.Stages();
            const bool editable = frame.point && frame.schema && !frame.conflict;
            std::optional<EnvironmentQueryStageMove> move;
            std::array<char, 64> scope{};
            const auto end =
                std::format_to_n(scope.data(), scope.size(), "##EqsStageOrder/{}/{}", frame.fence.instance.Value(), frame.fence.revision);
            ImGui::PushID(scope.data(), end.out);
            for (std::size_t index = 0; index < stages.size(); ++index) {
                const auto &stage = stages[index];
                const auto name = std::format("{} / {} ({})", text(StageLabel(stage.kind)), stage.displayName, stage.id.Value());
                Ui::WrappedText(ImGui::GetContentRegionAvail().x, name, Theme::Text(), fonts);
                if (!editable || stage.kind != AI::QueryStageKind::Test)
                    continue;
                std::array<char, std::numeric_limits<std::uint64_t>::digits10 + 1> identity{};
                const auto converted = std::to_chars(identity.data(), identity.data() + identity.size(), stage.id.Value());
                ImGui::PushID(identity.data(), converted.ptr);
                const auto button = [&](const std::string &label, AI::QueryStageId neighbor) {
                    if (Ui::Button({.label = label.c_str(),
                                    .variant = Ui::ButtonVariant::Secondary,
                                    .enabled = neighbor.IsValid(),
                                    .font = fonts.sans,
                                    .componentSize = Ui::ComponentSize::Small}))
                        move = EnvironmentQueryStageMove{stage.id, neighbor};
                };
                const auto eligible = [&](std::size_t neighbor) {
                    return neighbor < stages.size() && stages[neighbor].kind == AI::QueryStageKind::Test ? stages[neighbor].id
                                                                                                         : AI::QueryStageId{};
                };
                button(earlier, index > 0 ? eligible(index - 1) : AI::QueryStageId{});
                button(later, eligible(index + 1));
                ImGui::PopID();
            }
            ImGui::PopID();
            return move;
        }

        /** @brief Current localized names shared by all point controls in an editor section. */
        struct PointContextLabels final {
            std::string heading;
            std::string querier;
            std::string origin;
            std::string target;
        };

        /** @brief Resolves point labels once for the generator or distance-test controls. */
        PointContextLabels LocalizePointContexts(const ILocalizationService &localization) {
            return {localization.Get("editor", "workspace.environment_query.center_context"),
                    localization.Get("editor", "workspace.environment_query.context_querier"),
                    localization.Get("editor", "workspace.environment_query.context_world_origin"),
                    localization.Get("editor", "workspace.environment_query.context_target")};
        }

        /** @brief Projects installed context identities into the shared editor dropdown. */
        void DrawPointContextChoice(const PointContextLabels &labels, const Theme::Fonts &fonts, AI::QueryContextId &selected,
                                    std::span<const AI::QueryPointContextOption> contexts) {
            if (contexts.empty())
                return;
            const auto querier = AI::BuiltinQueryContextId(AI::BuiltinQueryContext::QuerierLocation);
            const auto origin = AI::BuiltinQueryContextId(AI::BuiltinQueryContext::WorldOrigin);
            const auto target = AI::BuiltinQueryContextId(AI::BuiltinQueryContext::TargetLocation);
            std::array<std::array<char, std::numeric_limits<std::uint64_t>::digits10 + 2>,
                       AI::EnvironmentQuerySchemaLimits::DescriptorContexts>
                unknown;
            std::array<const char *, AI::EnvironmentQuerySchemaLimits::DescriptorContexts> entries;
            for (std::size_t index = 0; index < contexts.size(); ++index) {
                const auto &context = contexts[index];
                if (context.id == querier)
                    entries[index] = labels.querier.c_str();
                else if (context.id == origin)
                    entries[index] = labels.origin.c_str();
                else if (context.id == target)
                    entries[index] = labels.target.c_str();
                else if (!context.displayName.empty())
                    entries[index] = context.displayName.c_str();
                else {
                    auto &buffer = unknown[index];
                    const auto rendered = std::to_chars(buffer.data(), buffer.data() + buffer.size() - 1, context.id.Value());
                    *rendered.ptr = '\0';
                    entries[index] = buffer.data();
                }
            }
            const auto found = std::ranges::find(contexts, selected, &AI::QueryPointContextOption::id);
            auto index = found == contexts.end() ? 0 : static_cast<int>(found - contexts.begin());
            if (Ui::DrawComboPropRow(labels.heading.c_str(), "##center_context", index, std::span{entries}.first(contexts.size()), fonts))
                selected = contexts[static_cast<std::size_t>(index)].id;
        }

        /** @brief Keeps a retired channel visible until the author explicitly chooses an enabled replacement. */
        void DrawQueryChannelChoice(const std::string &label, const Theme::Fonts &fonts, Physics::PhysicsQueryChannelId &channel,
                                    const std::span<const PhysicsQueryChannelChoice> channels) {
            if (channels.empty()) {
                Ui::FieldLabel(label.c_str(), fonts);
                return;
            }
            const auto count = static_cast<int>(channels.size());
            const auto selected = std::ranges::find(channels, channel, &PhysicsQueryChannelChoice::id);
            int index = static_cast<int>(selected - channels.begin());
            const bool missing = selected == channels.end();
            const auto missingLabel = missing ? channel.ToString() : std::string{};
            const Ui::ComboItemSource source{.label = [&](const int entry) {
                return entry == count ? missingLabel.c_str() : channels[entry].name.c_str();
            }, .enabled = [count](const int entry) {
                return entry < count;
            }};
            const auto identity = [&](const int entry) {
                return entry == count ? missingLabel : channels[entry].id.ToString();
            };
            if (Ui::DrawComboPropRow(label.c_str(), "##query_channel", index, count + missing, source, fonts, identity))
                channel = channels[index].id;
        }
    }  // namespace

    /** @copydoc EnvironmentQueryAuthoringView::EnvironmentQueryAuthoringView */
    EnvironmentQueryAuthoringView::EnvironmentQueryAuthoringView(const ILocalizationService &localization,
                                                                 const Theme::Fonts &fonts) noexcept
        : m_localization(localization), m_fonts(fonts) {}

    /** @copydoc EnvironmentQueryAuthoringView::Fields::IsValid */
    bool EnvironmentQueryAuthoringView::Fields::IsValid() const {
        const auto positiveUint32 = [](std::uint64_t value) {
            return value > 0 && value <= std::numeric_limits<std::uint32_t>::max();
        };
        const bool generatorValid =
            !authoredPoints.empty() ? authoredPoints.size() <= AI::MaximumBuiltinAuthoredQueryPoints
            : navigationSurface
                ? positiveUint32(surfaceRadius) && surfaceMaximum > 0 && surfaceMaximum <= AI::EnvironmentQuerySchemaLimits::MaximumResults
                : positiveUint32(step) && outer <= AI::MaximumQueryLatticeOuterSteps && (!annulus || inner <= outer);
        return generatorValid && maximum > 0 && maximum <= AI::EnvironmentQuerySchemaLimits::MaximumResults &&
               (!navigation || IsPathScoringValid()) && std::ranges::all_of(distances, [positiveUint32](const Distance &distance) {
            return positiveUint32(distance.radius) && positiveUint32(distance.weight) &&
                   (!distance.preferNearer || distance.response.IsValid());
        });
    }

    /** @copydoc EnvironmentQueryAuthoringView::Fields::IsPathScoringValid */
    bool EnvironmentQueryAuthoringView::Fields::IsPathScoringValid() const noexcept {
        return !preferPathCost || (std::isfinite(pathCostCeiling) && pathCostCeiling > 0 && pathCostWeight > 0 &&
                                   pathCostWeight <= std::numeric_limits<std::uint32_t>::max());
    }

    /** @copydoc EnvironmentQueryAuthoringView::Fields::Capture */
    AI::BuiltinPointQuerySettings EnvironmentQueryAuthoringView::Fields::Capture() const {
        AI::BuiltinPointQuerySettings settings{{static_cast<std::uint32_t>(step), static_cast<std::uint32_t>(outer), {}, center},
                                               static_cast<std::uint32_t>(maximum)};
        if (!authoredPoints.empty())
            settings.alternateGenerator = authoredPoints;
        if (navigationSurface)
            settings.alternateGenerator =
                AI::QueryNavigationSurfaceSettings{static_cast<std::uint32_t>(surfaceRadius), static_cast<std::uint32_t>(surfaceMaximum)};
        if (annulus)
            settings.lattice.innerSteps = static_cast<std::uint32_t>(inner);
        settings.distanceTests.reserve(distances.size());
        for (const auto &distance : distances)
            settings.distanceTests.emplace_back(distance.stage,
                                                AI::QueryPointDistanceTest{static_cast<std::uint32_t>(distance.radius),
                                                                           distance.preferNearer,
                                                                           static_cast<std::uint32_t>(distance.weight), distance.center,
                                                                           distance.preferNearer ? distance.response
                                                                                                 : AI::QueryDistanceScoreResponse{}});
        if (visibility)
            settings.visibility.emplace(visibility->stage, queryChannel.Bytes());
        if (navigation)
            settings.navigation.emplace(navigation->stage, preferPathCost ? std::optional{pathCostCeiling} : std::nullopt,
                                        preferPathCost ? static_cast<std::uint32_t>(pathCostWeight) : 1);
        return settings;
    }

    /** @copydoc EnvironmentQueryAuthoringView::DrawProviderStages */
    EnvironmentQueryStageChange EnvironmentQueryAuthoringView::DrawProviderStages(
        Fields &fields, std::span<const PhysicsQueryChannelChoice> channels) const {
        const auto text = [&](std::string_view key) {
            return m_localization.Get("editor", key);
        };
        const auto &fonts = m_fonts;
        const auto button = [&](std::string_view key, bool enabled = true) {
            return Ui::Button({.label = text(key).c_str(), .enabled = enabled, .font = fonts.sans});
        };
        DrawQueryChannelChoice(text("workspace.environment_query.query_channel"), fonts, fields.queryChannel, channels);
        if (fields.visibility) {
            if (button("workspace.environment_query.remove_visibility"))
                return fields.visibility->stage;
        } else if (button("workspace.environment_query.add_visibility",
                          fields.providerRoom && fields.IsValid() &&
                              std::ranges::find(channels, fields.queryChannel, &PhysicsQueryChannelChoice::id) != channels.end())) {
            return EnvironmentQueryVisibilityStageAddition{fields.queryChannel.Bytes()};
        }

        static_cast<void>(Ui::CheckboxControl(text("workspace.environment_query.rank_path_cost").c_str(), &fields.preferPathCost, fonts));
        if (fields.preferPathCost) {
            Ui::FieldLabel(text("workspace.environment_query.path_cost_ceiling").c_str(), fonts);
            ImGui::InputDouble("##path_cost_ceiling", &fields.pathCostCeiling);
            static_cast<void>(Ui::DrawUnsignedPropRow(text("workspace.environment_query.score_weight").c_str(), "##path_weight",
                                                      fields.pathCostWeight, fonts));
        }
        if (fields.navigation) {
            if (button("workspace.environment_query.remove_navigation"))
                return fields.navigation->stage;
        } else {
            if (button("workspace.environment_query.add_navigation",
                       fields.providerRoom && fields.IsValid() && fields.IsPathScoringValid()))
                return EnvironmentQueryNavigationStageAddition{fields.preferPathCost ? std::optional{fields.pathCostCeiling} : std::nullopt,
                                                               fields.preferPathCost ? static_cast<std::uint32_t>(fields.pathCostWeight)
                                                                                     : 1};
        }
        return {};
    }

    /** @copydoc EnvironmentQueryAuthoringView::DrawDistanceResponse */
    void EnvironmentQueryAuthoringView::DrawDistanceResponse(AI::QueryDistanceScoreResponse &response) const {
        const auto text = [&](std::string_view key) {
            return m_localization.Get("editor", key);
        };
        const auto &fonts = m_fonts;
        const auto choice = [&](std::string_view label, const char *id, const auto &labels, auto &selected) {
            const auto active = static_cast<std::size_t>(selected);
            Ui::FieldLabel(text(label).c_str(), fonts);
            if (!ImGui::BeginCombo(id, text(labels[active]).c_str()))
                return;
            for (std::size_t index = 0; index < labels.size(); ++index) {
                if (ImGui::Selectable(text(labels[index]).c_str(), index == active))
                    selected = static_cast<std::remove_cvref_t<decltype(selected)>>(index);
            }
            ImGui::EndCombo();
        };
        constexpr std::array curves{"workspace.environment_query.curve_linear", "workspace.environment_query.curve_smoothstep",
                                    "workspace.environment_query.curve_threshold"};
        constexpr std::array directions{"workspace.environment_query.prefer_farther", "workspace.environment_query.create_prefer_nearer"};
        choice("workspace.environment_query.score_direction", "##direction", directions, response.direction);
        choice("workspace.environment_query.score_curve", "##curve", curves, response.curve);
        if (response.curve == AI::QueryScoreCurve::Threshold) {
            Ui::FieldLabel(text("workspace.environment_query.threshold").c_str(), fonts);
            ImGui::InputDouble("##threshold", &response.threshold);
        } else {
            response.threshold = AI::QueryDistanceScoreResponse{}.threshold;
        }
    }

    /** @copydoc EnvironmentQueryAuthoringView::DrawDistanceStages */
    std::optional<AI::QueryStageId> EnvironmentQueryAuthoringView::DrawDistanceStages(Fields &fields) const {
        std::optional<AI::QueryStageId> remove;
        const auto text = [&](std::string_view key) {
            return m_localization.Get("editor", key);
        };
        const auto &fonts = m_fonts;
        const auto contextLabels = LocalizePointContexts(m_localization);
        for (auto &distance : fields.distances) {
            const auto id = std::format("##query-distance-{}", distance.stage.Value());
            ImGui::PushID(id.c_str());
            Ui::FieldLabel(std::format("{} {}", text("workspace.environment_query.test"), distance.stage.Value()).c_str(), fonts);
            DrawPointContextChoice(contextLabels, fonts, distance.center, distance.centers);
            static_cast<void>(
                Ui::DrawUnsignedPropRow(text("workspace.environment_query.create_radius").c_str(), "##radius", distance.radius, fonts));
            static_cast<void>(
                Ui::CheckboxControl(text("workspace.environment_query.score_distance").c_str(), &distance.preferNearer, fonts));
            if (distance.preferNearer) {
                static_cast<void>(
                    Ui::DrawUnsignedPropRow(text("workspace.environment_query.score_weight").c_str(), "##weight", distance.weight, fonts));
                DrawDistanceResponse(distance.response);
            }
            if (Ui::Button({.label = text("workspace.environment_query.remove_distance_test").c_str(),
                            .variant = Ui::ButtonVariant::Secondary,
                            .font = fonts.sans}))
                remove = distance.stage;
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
                Ui::ShowTooltip(text("workspace.environment_query.remove_distance_test_help").c_str(), &fonts);
            ImGui::PopID();
        }
        return remove;
    }

    /** @copydoc EnvironmentQueryAuthoringView::DrawHistory */
    void EnvironmentQueryAuthoringView::DrawHistory(const EnvironmentQueryAuthoringFrame &frame,
                                                    std::optional<EnvironmentQueryEditRequest> &edit) const {
        using enum EnvironmentQueryEditAction;
        const auto button = [&](std::string_view key, bool enabled) {
            return Ui::Button({.label = m_localization.Get("editor", key).c_str(), .enabled = enabled, .font = m_fonts.sans});
        };
        if (button("workspace.decision_graph.edit_save", frame.dirty))
            edit = MakeEditRequest(frame, Save);
        if (button("workspace.decision_graph.edit_undo", frame.canUndo))
            edit = MakeEditRequest(frame, Undo);
        if (button("workspace.decision_graph.edit_redo", frame.canRedo))
            edit = MakeEditRequest(frame, Redo);
    }

    /** @copydoc EnvironmentQueryAuthoringView::DrawPerceptionSettings */
    void EnvironmentQueryAuthoringView::DrawPerceptionSettings(const EnvironmentQueryAuthoringFrame &frame,
                                                               std::optional<EnvironmentQueryEditRequest> &edit) {
        using AI::QueryPerceptionMatch;
        const auto text = [&](std::string_view key) {
            return m_localization.Get("editor", key);
        };
        const auto &fonts = m_fonts;
        auto &fields = m_fields;
        const auto fence = frame.fence;
        if (fields.fence != fence) {
            fields = {.fence = fence,
                      .maximum = frame.perception->maximumResults,
                      .currentlySensed = frame.perception->match == QueryPerceptionMatch::CurrentlySensed,
                      .widgetId = std::format("##EqsSettings/{}/{}", fence.instance.Value(), fence.revision)};
        }
        ImGui::PushID(fields.widgetId.c_str());
        static_cast<void>(
            Ui::DrawUnsignedPropRow(text("workspace.environment_query.create_limit").c_str(), "##limit", fields.maximum, fonts));
        static_cast<void>(
            Ui::CheckboxControl(text("workspace.environment_query.currently_sensed").c_str(), &fields.currentlySensed, fonts));
        const bool valid = fields.maximum > 0 && fields.maximum <= AI::EnvironmentQuerySchemaLimits::MaximumResults;
        if (Ui::Button({.label = text("workspace.environment_query.edit_apply").c_str(), .enabled = valid, .font = fonts.sans})) {
            edit = MakeEditRequest(frame, EnvironmentQueryEditAction::Apply);
            edit->perception = AI::BuiltinPerceptionQuerySettings{fields.currentlySensed ? QueryPerceptionMatch::CurrentlySensed
                                                                                         : QueryPerceptionMatch::Remembered,
                                                                  static_cast<std::uint32_t>(fields.maximum)};
        }
        DrawHistory(frame, edit);
        ImGui::PopID();
    }

    /** @copydoc EnvironmentQueryAuthoringView::DrawAuthoredPointFields */
    void EnvironmentQueryAuthoringView::DrawAuthoredPointFields(Fields &fields) const {
        const auto &fonts = m_fonts;
        const auto text = [&](std::string_view key) {
            return m_localization.Get("editor", key);
        };
        Ui::FieldLabel(text("workspace.environment_query.point_axes").c_str(), fonts);
        std::optional<std::size_t> remove;
        for (std::size_t index = 0; index < fields.authoredPoints.size(); ++index) {
            ImGui::PushID(static_cast<int>(index));
            const auto point = fields.authoredPoints[index].Millimeters();
            ImS64 axes[3]{point[0], point[1], point[2]};
            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.65F);
            if (ImGui::InputScalarN("##EqsPoint", ImGuiDataType_S64, axes, 3))
                fields.authoredPoints[index] = Math::WorldCoordinate64::FromMillimeters(axes[0], axes[1], axes[2]);
            ImGui::SameLine();
            if (Ui::Button({.label = text("workspace.environment_query.remove_point").c_str(),
                            .enabled = fields.authoredPoints.size() > 1,
                            .font = fonts.sans}))
                remove = index;
            ImGui::PopID();
        }
        if (remove)
            fields.authoredPoints.erase(fields.authoredPoints.begin() + *remove);
        if (Ui::Button({.label = text("workspace.environment_query.add_point").c_str(),
                        .enabled = fields.authoredPoints.size() < AI::MaximumBuiltinAuthoredQueryPoints,
                        .font = fonts.sans}))
            fields.authoredPoints.emplace_back();
    }

    /** @copydoc EnvironmentQueryAuthoringView::DrawPointGeneratorFields */
    void EnvironmentQueryAuthoringView::DrawPointGeneratorFields(Fields &fields, const AI::BuiltinPointQuerySettings &current) const {
        const auto &fonts = m_fonts;
        const auto text = [&](std::string_view key) {
            return m_localization.Get("editor", key);
        };
        const auto number = [&](std::string_view label, const char *id, std::uint64_t &value) {
            static_cast<void>(Ui::DrawUnsignedPropRow(text(label).c_str(), id, value, fonts));
        };
        if (!fields.authoredPoints.empty()) {
            DrawAuthoredPointFields(fields);
        } else if (std::holds_alternative<AI::QueryNavigationSurfaceSettings>(current.alternateGenerator)) {
            number("workspace.environment_query.surface_radius", "##surface_radius", fields.surfaceRadius);
            number("workspace.environment_query.surface_candidates", "##surface_candidates", fields.surfaceMaximum);
        } else {
            number("workspace.environment_query.create_step", "##step", fields.step);
            number("workspace.environment_query.create_outer", "##outer", fields.outer);
            static_cast<void>(Ui::CheckboxControl(text("workspace.environment_query.create_annulus").c_str(), &fields.annulus, fonts));
            if (fields.annulus)
                number("workspace.environment_query.create_inner", "##inner", fields.inner);
            DrawPointContextChoice(LocalizePointContexts(m_localization), fonts, fields.center, current.latticeCenters);
        }
    }

    /** @copydoc EnvironmentQueryAuthoringView::DrawPointSettings */
    void EnvironmentQueryAuthoringView::DrawPointSettings(const EnvironmentQueryAuthoringFrame &frame,
                                                          std::optional<EnvironmentQueryEditRequest> &edit) {
        using enum EnvironmentQueryEditAction;
        const auto text = [&](std::string_view key) {
            return m_localization.Get("editor", key);
        };
        const auto &fonts = m_fonts;
        const auto &current = *frame.point;
        const auto channels = frame.channels;
        auto &fields = m_fields;
        const auto *surface = std::get_if<AI::QueryNavigationSurfaceSettings>(&current.alternateGenerator);
        const auto fence = frame.fence;
        if (fields.fence != fence) {
            const auto selected = FindRetainedGameplayStage(frame, fields.fence.instance, fields.gameplayStage, fields.gameplayTest);
            fields = {.fence = fence,
                      .step = current.lattice.stepMillimeters,
                      .outer = current.lattice.outerSteps,
                      .inner = current.lattice.innerSteps.value_or(0),
                      .maximum = current.maximumResults,
                      .annulus = current.lattice.innerSteps.has_value(),
                      .center = current.lattice.center,
                      .newDistanceRadius = surface ? surface->radiusMillimeters : current.lattice.stepMillimeters,
                      .visibility = current.visibility,
                      .navigation = current.navigation,
                      .queryChannel = current.visibility ? Physics::PhysicsQueryChannelId::FromBytes(current.visibility->channel)
                                                         : (channels.empty() ? Physics::PhysicsQueryChannelId{} : channels.front().id),
                      .preferPathCost = current.navigation && current.navigation->maximumScoredCost.has_value(),
                      .pathCostCeiling = current.navigation ? current.navigation->maximumScoredCost.value_or(100) : 100,
                      .pathCostWeight = current.navigation ? current.navigation->scoreWeight : 1,
                      .providerRoom = frame.query.Stages().size() < AI::EnvironmentQuerySchemaLimits::Stages,
                      .widgetId = std::format("##EqsSettings/{}/{}", fence.instance.Value(), fence.revision)};
            if (selected)
                SelectGameplayQueryTest(fields, selected->descriptor, &selected->stage);
            if (const auto *points = std::get_if<std::vector<Math::WorldCoordinate64>>(&current.alternateGenerator)) {
                fields.authoredPoints = *points;
                fields.newDistanceRadius = 1000;
            }
            if (surface) {
                fields.navigationSurface = true;
                fields.surfaceRadius = surface->radiusMillimeters;
                fields.surfaceMaximum = surface->maximumCandidates;
            }
            fields.distances.reserve(current.distanceTests.size());
            for (const auto &entry : current.distanceTests)
                fields.distances.emplace_back(entry.stage, entry.test.radiusMillimeters, entry.test.preferNearer, entry.test.scoreWeight,
                                              entry.test.center, entry.centers, entry.test.response);
        }
        ImGui::PushID(fields.widgetId.c_str());
        const auto number = [&](std::string_view label, const char *id, std::uint64_t &value) {
            static_cast<void>(Ui::DrawUnsignedPropRow(text(label).c_str(), id, value, fonts));
        };
        DrawPointGeneratorFields(fields, current);
        number("workspace.environment_query.create_limit", "##limit", fields.maximum);
        const auto remove = DrawDistanceStages(fields);
        const bool roomForStage = frame.query.Stages().size() < AI::EnvironmentQuerySchemaLimits::Stages;
        if (roomForStage)
            number("workspace.environment_query.new_distance_radius", "##new_distance_radius", fields.newDistanceRadius);
        auto change = DrawProviderStages(fields, channels);
        const bool valid = fields.IsValid();
        auto gameplay = DrawGameplayQueryTests(frame, fields, valid);
        if (!std::holds_alternative<std::monostate>(gameplay))
            change = std::move(gameplay);
        const auto button = [&](std::string_view key, bool enabled) {
            return Ui::Button({.label = text(key).c_str(), .enabled = enabled, .font = fonts.sans});
        };
        const bool add = button("workspace.environment_query.add_distance_test",
                                valid && roomForStage && fields.newDistanceRadius > 0 &&
                                    fields.newDistanceRadius <= std::numeric_limits<std::uint32_t>::max());
        if (const bool apply = button("workspace.environment_query.edit_apply", valid);
            apply || add || remove || !std::holds_alternative<std::monostate>(change)) {
            if (remove)
                change = *remove;
            else if (add)
                change = AI::QueryPointDistanceTest{static_cast<std::uint32_t>(fields.newDistanceRadius)};
            edit = MakeEditRequest(frame, Apply);
            edit->settings = valid ? std::optional{fields.Capture()} : std::nullopt;
            edit->stageChange = std::move(change);
        }
        DrawHistory(frame, edit);
        ImGui::PopID();
    }

    /** @copydoc EnvironmentQueryAuthoringView::DrawRecoveryAndConflict */
    std::optional<EnvironmentQueryEditRequest> EnvironmentQueryAuthoringView::DrawRecoveryAndConflict(
        const EnvironmentQueryAuthoringFrame &frame) const {
        using enum EnvironmentQueryEditAction;
        const auto button = [&](std::string_view key, bool enabled) {
            return Ui::Button({.label = m_localization.Get("editor", key).c_str(), .enabled = enabled, .font = m_fonts.sans});
        };
        if (frame.recovery) {
            const bool restore = button("workspace.decision_graph.restore_recovery", !frame.dirty && !frame.conflict);
            ImGui::SameLine();
            const bool discard = button("workspace.decision_graph.discard_recovery", true);
            if (restore || discard)
                return MakeEditRequest(frame, restore ? RestoreRecovery : DiscardRecovery);
        }
        if (frame.conflict) {
            if (button("workspace.decision_graph.reload_external", true))
                return MakeEditRequest(frame, ReloadExternal);
            if (button("workspace.decision_graph.merge_external", frame.dirty))
                return MakeEditRequest(frame, MergeExternal);
            if (button("workspace.decision_graph.keep_local", frame.dirty))
                return MakeEditRequest(frame, KeepLocal);
        }
        return {};
    }

    /** @copydoc EnvironmentQueryAuthoringView::Draw */
    EnvironmentQueryAuthoringOutput EnvironmentQueryAuthoringView::Draw(const EnvironmentQueryAuthoringFrame &frame) {
        const auto text = [&](std::string_view key) {
            return m_localization.Get("editor", key);
        };
        const auto label = [&](std::string_view value, const auto &color) {
            Ui::WrappedText(ImGui::GetContentRegionAvail().x, value, color, m_fonts);
        };
        if (!frame.query.DisplayName().empty())
            label(frame.query.DisplayName(), Theme::Text());
        const auto move = DrawStageOrder(frame, m_localization, m_fonts);
        EnvironmentQueryAuthoringOutput output;
        if (frame.perception)
            DrawPerceptionSettings(frame, output.edit);
        else if (frame.point)
            DrawPointSettings(frame, output.edit);
        else
            label(text("workspace.environment_query.read_only"), Theme::Muted());
        if (move) {
            auto edit = MakeEditRequest(frame, EnvironmentQueryEditAction::Apply);
            edit.stageChange = *move;
            output.edit = std::move(edit);
        }

        if (frame.hasDiagnostic)
            label(text(frame.conflict ? "workspace.environment_query.edit_conflict" : "workspace.environment_query.edit_refused"),
                  Theme::Warn());
        if (auto recovery = DrawRecoveryAndConflict(frame))
            return {.edit = std::move(recovery), .skipPreview = true};
        return output;
    }
}  // namespace Horo::Editor
