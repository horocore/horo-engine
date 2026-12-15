#include "../../docking/WorkspacePathText.h"
#include "../AuthoredAiSourceInventory.h"
#include "EditorPlayState.h"
#include "EnvironmentQueryChannelChoice.h"
#include "EnvironmentQueryWorkspaceSource.h"
#include "EnvironmentQueryWorkspaceState.h"
#include "Horo/AI/AIErrors.h"
#include "Horo/AI/EnvironmentQueryContexts.h"
#include "Horo/AI/EnvironmentQueryExecution.h"
#include "Horo/AI/EnvironmentQueryGameplay.h"
#include "Horo/AI/EnvironmentQueryGenerators.h"
#include "Horo/AI/EnvironmentQueryPerception.h"
#include "Horo/AI/EnvironmentQuerySourceCodec.h"
#include "Horo/Application/ProjectAssetImportCommitter.h"
#include "Horo/Assets/AssetCookInputSnapshot.h"
#include "Horo/Assets/AssetRegistry.h"
#include "Horo/Assets/AssetSourcePublication.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "Horo/Editor/WorldSourceGeometry.h"
#include "Horo/Foundation/JobSystem.h"
#include "Horo/Runtime/Scene/RuntimeSceneDefinition.h"
#include "Horo/Runtime/Scene/RuntimeSceneView.h"
#include "editor/document/EditorViewportSceneExtractor.h"
#include "editor/gameplay/EditorPlaySessionController.h"
#include "editor/project_model/EditorViewportModel.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "editor/screens/workspace/EditorWorkspaceView.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/ai/WorkspaceAiPresentation.h"
#include "editor/screens/workspace/ai/queries/EnvironmentQueryWorkspaceDocument.h"
#include "editor/screens/workspace/commands/WorkspaceAiAuthoringRequests.h"
#include "editor/screens/workspace/gameplay/PlayWorkspaceInspection.h"
#include "editor/screens/workspace/scene/EditorWorkspaceSceneDocumentState.h"
#include "preview/EnvironmentQueryPreviewNavigation.h"
#include "preview/EnvironmentQueryPreviewPhysics.h"

#include <algorithm>
#include <array>
#include <format>
#include <set>
#include <utility>
#include <variant>

namespace Horo::Editor {
    namespace {
        using AI::EnvironmentQuerySourceCodec;
        using EnvironmentQueryWorkspaceSource::CaptureQuerySource;
        using EnvironmentQueryWorkspaceSource::DescriptorAvailability;
        using EnvironmentQueryWorkspaceSource::RegisteredQueryDocument;

        /** @brief Uses the secondary selection only when it is unambiguous and distinct from the querier. */
        std::optional<SceneObjectId> PreviewSelectionTarget(std::span<const SceneObjectId> selected, SceneObjectId querier) {
            if (selected.size() != 2 || selected.front() == selected.back())
                return {};
            if (selected.front() == querier)
                return selected.back();
            if (selected.back() == querier)
                return selected.front();
            return {};
        }

        /** @brief Checks whether the installed native stages need a distinct preview target. */
        bool NeedsPreviewTarget(const AI::BuiltinPointQuerySettings &settings) {
            const auto target = AI::BuiltinQueryContextId(AI::BuiltinQueryContext::TargetLocation);
            return (std::holds_alternative<std::monostate>(settings.alternateGenerator) && settings.lattice.center == target) ||
                   std::ranges::any_of(settings.distanceTests, [target](const AI::QueryPointDistanceStageSettings &stage) {
                return stage.test.center == target;
            });
        }

        /** @brief Captures one live editor Scene object and its canonical global location. */
        struct PreviewQueryActor final {
            Runtime::EntityRef entity;
            Math::WorldCoordinate64 point;
        };

        /** @brief Resolves one authored identity in the same pinned Scene used for query admission. */
        Result<PreviewQueryActor> CapturePreviewActor(const Runtime::RuntimeSceneView &scene, SceneObjectId object) {
            using Captured = Result<PreviewQueryActor>;
            const auto entity = scene.Find(Runtime::SceneObjectId{object.value});
            if (!entity)
                return Captured::Failure(MakeError(AI::AIErrors::EnvironmentQueryContextStale));
            const auto transforms = ResolveSceneObjectWorldTransforms(scene, object);
            if (transforms.HasError())
                return Captured::Failure(transforms.ErrorValue());
            const auto location = Math::TryTransformPoint(transforms.Value().localToWorld, {});
            if (location.HasError())
                return Captured::Failure(location.ErrorValue());
            // Ordinary Scene coordinates use the canonical origin. Admission excludes Partitioned World sessions.
            const auto point = WorldSourceViewportGlobal({}, location.Value());
            if (point.HasError())
                return Captured::Failure(point.ErrorValue());
            return Captured::Success({*entity, point.Value()});
        }

        /** @brief Captures all requested preview inputs before the worker receives its detached snapshot. */
        Result<std::shared_ptr<const AI::QueryContextSnapshot>> CaptureLatticePreviewContext(const AI::EnvironmentQueryPlan &plan,
                                                                                             const AI::QuerySchemaRegistry &schema,
                                                                                             const Runtime::RuntimeSceneView &scene,
                                                                                             const EnvironmentQueryPreviewScene &pin,
                                                                                             const AI::QueryContextProviderAccess &access) {
            using Captured = Result<std::shared_ptr<const AI::QueryContextSnapshot>>;
            const auto querier = CapturePreviewActor(scene, pin.anchor);
            if (querier.HasError())
                return Captured::Failure(querier.ErrorValue());
            // A freshly opened saved document can have revision zero. Each preview captures its own execution context.
            AI::QueryContextCaptureSource source{.querier = querier.Value().entity,
                                                 .querierLocation = querier.Value().point,
                                                 .availableCapabilities = access.capabilities,
                                                 .executionRevision = std::max<std::uint64_t>(1, pin.document.value)};
            if (pin.target) {
                const auto target = CapturePreviewActor(scene, *pin.target);
                if (target.HasError())
                    return Captured::Failure(target.ErrorValue());
                source.target = target.Value().entity;
                source.targetLocation = target.Value().point;
            }
            const AI::QueryContextProviderRegistry empty;
            AI::QueryContextCapture capture;
            return capture.Capture(plan, schema, access.registry ? *access.registry : empty, scene, source);
        }

        struct LatticePreviewDistance final {
            AI::BuiltinPointDistanceQuery test;
            Math::WorldCoordinate64 center;
        };

        struct LatticePreviewNavigation final {
            AI::QueryStageId stage;
        };

        using LatticePreviewTest = std::variant<LatticePreviewDistance, AI::QueryStageId, LatticePreviewNavigation>;

        /** @brief One test in authored order and its stable scoring sample slot. */
        struct LatticePreviewStage final {
            LatticePreviewTest test;
            std::size_t sampleSlot{};
        };

        /** @brief Detached native test programs and their canonical query ranking rules. */
        struct LatticePreviewScoring final {
            AI::QueryScoringPlan plan;
            std::vector<LatticePreviewStage> tests;
            std::optional<AI::QueryPointVisibilityStageSettings> visibility;
            std::optional<AI::QueryPointNavigationStageSettings> navigation;
        };

        /** @brief Admits every authored preview test before a worker can observe the Scene capture. */
        Result<LatticePreviewScoring> CaptureLatticePreviewScoring(const AI::EnvironmentQueryPlan &plan,
                                                                   const AI::QuerySchemaRegistry &schema,
                                                                   const AI::QueryContextSnapshot &contexts,
                                                                   const AI::BuiltinPointQuerySettings &settings) {
            using Output = Result<LatticePreviewScoring>;
            const auto authored = plan.Stages().subspan(1);
            const auto &visibility = settings.visibility;
            const auto &navigation = settings.navigation;
            std::vector<LatticePreviewStage> tests;
            std::vector<AI::QueryScoreRule> rules;
            tests.reserve(authored.size());
            rules.reserve(authored.size());
            for (const auto &stage : authored) {
                if (visibility && stage.id == visibility->stage) {
                    rules.push_back({.stage = stage.id, .requiredFilterValue = true});
                    tests.push_back({stage.id});
                    continue;
                }
                if (navigation && stage.id == navigation->stage) {
                    AI::QueryScoreRule rule{.stage = stage.id, .requiredFilterValue = true};
                    if (navigation->maximumScoredCost)
                        rule.score = AI::QueryScoreRange{.maximum = *navigation->maximumScoredCost,
                                                         .weight = static_cast<double>(navigation->scoreWeight),
                                                         .direction = AI::QueryScoreDirection::Lower};
                    rules.push_back(rule);
                    tests.push_back({LatticePreviewNavigation{stage.id}});
                    continue;
                }
                auto test = AI::BuiltinPointDistanceQuery::Capture(stage, schema);
                if (test.HasError())
                    return Output::Failure(test.ErrorValue());
                const auto *captured = contexts.Find(test.Value().Settings().center);
                const auto *center = captured ? std::get_if<Math::WorldCoordinate64>(&captured->value) : nullptr;
                if (!center)
                    return Output::Failure(MakeError(AI::AIErrors::EnvironmentQueryContextMissing));
                rules.push_back(test.Value().Rule());
                tests.push_back({LatticePreviewDistance{std::move(test).Value(), *center}});
            }
            auto scoring = AI::QueryScoringPlan::Capture(plan, schema, rules, AI::QueryScoreTieBreak::StableIndex);
            if (scoring.HasError())
                return Output::Failure(scoring.ErrorValue());
            // The score reducer expects samples in stable stage ID order.
            std::ranges::sort(rules, {}, &AI::QueryScoreRule::stage);
            for (std::size_t index = 0; index < tests.size(); ++index) {
                const auto slot = std::ranges::lower_bound(rules, authored[index].id, {}, &AI::QueryScoreRule::stage);
                tests[index].sampleSlot = static_cast<std::size_t>(slot - rules.begin());
            }
            return Output::Success({std::move(scoring).Value(), std::move(tests), visibility, navigation});
        }

        /** @brief Evaluates one bounded set of native stages without consulting mutable Scene state. */
        Result<void> EvaluateLatticeTests(std::span<const LatticePreviewStage> tests, const Math::WorldCoordinate64 &point, bool visible,
                                          const AI::QueryTestSample *path, std::span<AI::QueryTestSample> facts) {
            for (const auto &test : tests) {
                auto &fact = facts[test.sampleSlot];
                if (const auto *stage = std::get_if<AI::QueryStageId>(&test.test)) {
                    fact = {.stage = *stage, .filter = visible, .metric = visible ? 1.0 : 0.0};
                    continue;
                }
                if (const auto *navigation = std::get_if<LatticePreviewNavigation>(&test.test)) {
                    if (!path || path->stage != navigation->stage)
                        return Result<void>::Failure(MakeError(AI::AIErrors::EnvironmentQueryContextInvalid));
                    fact = *path;
                    continue;
                }
                const auto &distance = std::get<LatticePreviewDistance>(test.test);
                const auto evaluated = distance.test.Evaluate(distance.center, point);
                if (evaluated.HasError())
                    return Result<void>::Failure(evaluated.ErrorValue());
                fact = evaluated.Value();
            }
            return Result<void>::Success();
        }

        struct LatticePreviewCandidates final {
            std::vector<AI::QueryGeneratedItem> items;
            std::size_t invalidCoordinates{};
            EnvironmentQueryPreviewPhysics::Visibility clear{};
        };

        std::size_t PreviewCandidateIndex(std::size_t sample, std::size_t total, std::size_t count) noexcept {
            return sample * (total - 1) / std::max<std::size_t>(1, count - 1);
        }

        /** @brief Finds the evaluation slot of an index produced by the same even sample with at least two points. */
        std::size_t PreviewEvaluationIndex(std::size_t candidate, std::size_t total, std::size_t evaluated) noexcept {
            const auto interval = total - 1;
            // Round up to reverse the floor in PreviewCandidateIndex.
            return (candidate * (evaluated - 1) + interval - 1) / interval;
        }

        void CapturePreviewPoints(std::span<const AI::QueryGeneratedItem> items, std::span<Math::WorldCoordinate64> points) {
            for (std::size_t index = 0; index < points.size(); ++index)
                points[index] = std::get<Math::WorldCoordinate64>(items[PreviewCandidateIndex(index, items.size(), points.size())]);
        }

        Result<LatticePreviewCandidates> GenerateLatticePreview(const AI::EnvironmentQueryPlan &plan,
                                                                const AI::QueryContextSnapshot &contexts,
                                                                AI::QueryGeneratorProvenance origin) {
            using Candidates = Result<LatticePreviewCandidates>;
            constexpr auto limit = AI::EnvironmentQuerySchemaLimits::MaximumResults;
            LatticePreviewCandidates candidates{.items = std::vector<AI::QueryGeneratedItem>(limit)};
            const auto generated = AI::GenerateBuiltinQueryCandidates(plan, contexts, {origin, limit, candidates.items});
            if (generated.HasError())
                return Candidates::Failure(generated.ErrorValue());
            candidates.items.resize(generated.Value().itemCount);
            candidates.invalidCoordinates = generated.Value().invalidCoordinateCount;
            return Candidates::Success(std::move(candidates));
        }

        Result<LatticePreviewCandidates> CaptureVisibilityPreview(LatticePreviewCandidates candidates,
                                                                  const AI::QueryContextSnapshot &contexts,
                                                                  const AI::QueryPointVisibilityStageSettings &visibility,
                                                                  const Runtime::RuntimeSceneView &scene, SceneObjectId anchor,
                                                                  bool navigation, const EnvironmentQueryPreviewPhysics *physics) {
            using Candidates = Result<LatticePreviewCandidates>;
            if (!physics || !physics->capture)
                return Candidates::Failure(MakeError(AI::AIErrors::EnvironmentQueryContextCapabilityUnavailable));
            const auto querier = scene.Find(Runtime::SceneObjectId{anchor.value});
            if (!querier)
                return Candidates::Failure(MakeError(AI::AIErrors::EnvironmentQueryContextStale));
            if (candidates.items.empty())
                return Candidates::Success(std::move(candidates));
            const auto *location = contexts.Find(AI::BuiltinQueryContextId(AI::BuiltinQueryContext::QuerierLocation));
            const auto *eye = location ? std::get_if<Math::WorldCoordinate64>(&location->value) : nullptr;
            if (!eye)
                return Candidates::Failure(MakeError(AI::AIErrors::EnvironmentQueryContextMissing));

            std::array<Math::WorldCoordinate64, AI::MaximumQueryPhysicsVisibilityRays> points;
            const auto &items = candidates.items;
            const auto count =
                std::min({points.size(), items.size(), navigation ? EnvironmentQueryPreviewNavigation::MaximumPaths : points.size()});
            const auto sample = std::span{points}.first(count);
            CapturePreviewPoints(items, sample);
            auto clear = physics->capture(scene, {*querier, visibility.stage, *eye, sample,
                                                  Physics::PhysicsQueryChannelId::FromBytes(visibility.channel)});
            if (clear.HasError())
                return Candidates::Failure(clear.ErrorValue());
            candidates.clear = clear.Value();
            return Candidates::Success(std::move(candidates));
        }

        /** @brief Retains a selected point and all of its stage contributions under the preview sample cap. */
        void RecordLatticePreviewSample(AI::QueryDebugSnapshot &snapshot, const LatticePreviewScoring &scoring,
                                        const AI::QueryCandidateScore &score, Math::WorldCoordinate64 point,
                                        std::span<const AI::QueryTestSample> facts) {
            snapshot.candidates.push_back({.index = score.itemIndex, .point = point, .score = score});
            for (const auto &test : scoring.tests)
                if (const auto stage = scoring.plan.DescribeSample(facts[test.sampleSlot]))
                    snapshot.stages.push_back({score.itemIndex, *stage});
        }

        /** @brief Keeps a replacement point and its stage rows in the original sample's ordered slots. */
        void ReplaceLatticePreviewSample(AI::QueryDebugSnapshot &snapshot, std::vector<AI::QueryDebugCandidate>::iterator old,
                                         const LatticePreviewScoring &scoring, const AI::QueryCandidateScore &score,
                                         Math::WorldCoordinate64 point, std::span<const AI::QueryTestSample> facts) {
            const auto oldStages = std::ranges::equal_range(snapshot.stages, old->index, {}, &AI::QueryDebugStage::candidateIndex);
            const auto stageOffset = oldStages.begin() - snapshot.stages.begin();
            snapshot.stages.erase(oldStages.begin(), oldStages.end());
            const auto stageTail = snapshot.stages.end() - snapshot.stages.begin();
            const auto candidateOffset = old - snapshot.candidates.begin();
            snapshot.candidates.erase(old);
            RecordLatticePreviewSample(snapshot, scoring, score, point, facts);
            std::rotate(snapshot.candidates.begin() + candidateOffset, snapshot.candidates.end() - 1, snapshot.candidates.end());
            std::rotate(snapshot.stages.begin() + stageOffset, snapshot.stages.begin() + stageTail, snapshot.stages.end());
        }

        std::string_view QueryPreviewStatusKey(const AI::QueryScoreStatus status) noexcept {
            using enum AI::QueryScoreStatus;
            switch (status) {
                case Eligible:
                    return "workspace.environment_query.preview_passed";
                case Filtered:
                    return "workspace.environment_query.preview_filtered";
                case MissingSample:
                    return "workspace.environment_query.preview_missing_sample";
                case ProviderUnavailable:
                    return "workspace.environment_query.preview_provider_unavailable";
                case ProviderFailed:
                    return "workspace.environment_query.preview_provider_failed";
                case Incomparable:
                    return "workspace.environment_query.preview_incomparable";
                case InvalidScore:
                    return "workspace.environment_query.preview_invalid_score";
            }
            return "workspace.environment_query.preview_invalid_score";
        }

        /** @brief Summarizes the evaluated population independently of the visible sample and ranked prefix. */
        void DrawQueryOutcomeCounts(const AI::QueryDebugSnapshot &snapshot, const ILocalizationService &localization,
                                    const Theme::Fonts &fonts) {
            std::string summary;
            for (std::size_t index = 0; index < snapshot.outcomeCounts.size(); ++index) {
                const auto count = snapshot.outcomeCounts[index];
                if (!count)
                    continue;
                if (!summary.empty())
                    summary += " / ";
                const auto key = QueryPreviewStatusKey(static_cast<AI::QueryScoreStatus>(index));
                summary += std::format("{} {}", localization.Get("editor", key), count);
            }
            if (!summary.empty())
                Ui::WrappedText(ImGui::GetContentRegionAvail().x, summary, Theme::Muted(), fonts);
        }

        /** @brief Shows every retained test fact for a candidate, using disclosure for multi-stage results. */
        void DrawQueryPreviewCandidate(const AI::QueryDebugSnapshot &snapshot, const AI::QueryDebugCandidate &candidate,
                                       const ILocalizationService &localization, const Theme::Fonts &fonts) {
            const auto stages = std::ranges::equal_range(snapshot.stages, candidate.index, {}, &AI::QueryDebugStage::candidateIndex);
            const auto title = [&] {
                if (candidate.actor)
                    return std::format("#{}  {}", candidate.index, localization.Get("editor", "workspace.environment_query.live_actor"));
                if (!candidate.point)
                    return std::format("#{}", candidate.index);
                const auto point = candidate.point->Millimeters();
                return std::format("#{}  ({}, {}, {})", candidate.index, point[0], point[1], point[2]);
            }();
            const auto text = [&](std::string_view key) {
                return localization.Get("editor", key);
            };
            const auto label = [&](std::string_view value, const auto &color) {
                Ui::WrappedText(ImGui::GetContentRegionAvail().x, value, color, fonts);
            };
            const auto drawTest = [&](const AI::QueryDebugStage &stage, std::string_view prefix) {
                const bool passed = stage.score.status == AI::QueryScoreStatus::Eligible;
                const auto status = text(QueryPreviewStatusKey(stage.score.status));
                label(std::format("{}{} {} / {} / {} {:.3f}", prefix, text("workspace.environment_query.test"), stage.score.stage.Value(),
                                  status, text("workspace.environment_query.preview_contribution"), stage.score.contribution),
                      passed ? Theme::Text() : Theme::Warn());
            };
            if (stages.empty()) {
                label(title, Theme::Text());
                return;
            }
            if (stages.size() == 1) {
                drawTest(stages.front(), title + " / ");
                return;
            }
            const auto id = std::format("##query-preview-{}-{}", snapshot.query.Value(), candidate.index);
            Ui::Card card({.id = id.c_str(), .defaultExpanded = false});
            card.DrawTitleBar({.id = "##stages", .title = title.c_str(), .fonts = fonts});
            if (card.BeginBody())
                for (const auto &stage : stages)
                    drawTest(stage, {});
        }

        bool UsesGameplayPointTests(const EnvironmentQueryWorkspaceDocument &document) noexcept {
            if (!document.query || !document.settings)
                return false;
            const auto &settings = *document.settings;
            const auto builtinStages =
                1 + settings.distanceTests.size() + settings.visibility.has_value() + settings.navigation.has_value();
            return document.query->Stages().size() > builtinStages;
        }

        /** @brief Presents only committed evidence for the selected saved Play query. */
        void DrawLiveQueryPreview(const EditorWorkspaceViewModel &viewModel, const EnvironmentQueryWorkspaceDocument &document,
                                  const ILocalizationService &localization, const Theme::Fonts &fonts) {
            const auto text = [&](std::string_view key) {
                return localization.Get("editor", key);
            };
            const auto label = [&](std::string_view value, const auto &color) {
                Ui::WrappedText(ImGui::GetContentRegionAvail().x, value, color, fonts);
            };
            const auto &live = viewModel.PlayInspection().queryInspection;
            if (viewModel.PlayInspection().queryDocument != document.identity.instance || document.dirty || document.conflict) {
                label(text("workspace.environment_query.live_select"), Theme::Muted());
                return;
            }
            if (!live.snapshot) {
                label(text(live.admitted ? "workspace.environment_query.live_waiting" : "workspace.environment_query.live_unavailable"),
                      Theme::Muted());
                return;
            }
            const auto &snapshot = *live.snapshot;
            label(std::format("{} {}", text("workspace.environment_query.live_tick"), snapshot.observedTick), Theme::Text());
            if (snapshot.stale)
                label(text("workspace.environment_query.preview_stale"), Theme::Warn());
            if (const auto &failure = snapshot.failure; failure && !snapshot.stale) {
                label(std::format("{} {} / {} {} / {}", text("workspace.environment_query.failure_stage"), failure->stage.Value(),
                                  text("workspace.environment_query.failure_provider"), failure->provider.Value(),
                                  text(QueryPreviewStatusKey(failure->reason))),
                      Theme::Warn());
            }
            label(std::format("{} {} / {} {} / {} {}", text("workspace.environment_query.preview_generated"), snapshot.generated,
                              text("workspace.environment_query.preview_shown"), snapshot.candidates.size(),
                              text("workspace.environment_query.preview_ranked"), snapshot.winnerCount),
                  Theme::Text());
            DrawQueryOutcomeCounts(snapshot, localization, fonts);
            if (snapshot.reusedCachedResult && !snapshot.stale)
                label(text("workspace.environment_query.live_reused_summary"), Theme::Muted());
            for (const auto &winner : snapshot.winners) {
                const auto score = static_cast<double>(winner.scoreKey) / AI::QueryScoringPlan::ScoreKeyScale;
                label(std::format("{} #{} / {:.3f}", text("workspace.environment_query.live_winner"), winner.itemIndex, score),
                      Theme::Text());
            }
            for (const auto &candidate : snapshot.candidates)
                DrawQueryPreviewCandidate(snapshot, candidate, localization, fonts);
        }

        /** @brief Evaluates the native generator and admitted tests through canonical scoring using frozen inputs only. */
        Result<AI::QueryDebugSnapshot> EvaluateLatticePreview(const AI::EnvironmentQueryPlan &plan, const AI::QueryContextSnapshot &context,
                                                              const LatticePreviewScoring &scoring,
                                                              const AI::QueryGeneratorProvenance &provenance,
                                                              std::optional<LatticePreviewCandidates> captured,
                                                              const EnvironmentQueryPreviewNavigation::Evaluate &navigation,
                                                              const CancellationToken &cancel) {
            using Preview = Result<AI::QueryDebugSnapshot>;
            const auto cancelled = [] {
                return Preview::Failure(MakeError(Assets::AssetSourceErrors::Cancelled));
            };
            if (cancel.IsCancellationRequested())
                return cancelled();
            auto generated = captured ? Result<LatticePreviewCandidates>::Success(std::move(*captured))
                                      : GenerateLatticePreview(plan, context, provenance);
            if (generated.HasError())
                return Preview::Failure(generated.ErrorValue());
            const auto &candidates = generated.Value();
            const auto total = candidates.items.size();
            auto evaluated = scoring.visibility ? std::min(total, candidates.clear.size()) : total;
            std::vector<AI::QueryTestSample> paths;
            if (scoring.navigation) {
                evaluated = std::min(evaluated, EnvironmentQueryPreviewNavigation::MaximumPaths);
                std::array<Math::WorldCoordinate64, EnvironmentQueryPreviewNavigation::MaximumPaths> storage;
                const auto points = std::span{storage}.first(evaluated);
                CapturePreviewPoints(candidates.items, points);
                auto tested = navigation(points, cancel);
                if (tested.HasError())
                    return Preview::Failure(tested.ErrorValue());
                paths = std::move(tested).Value();
                if (paths.size() != evaluated)
                    return Preview::Failure(MakeError(AI::AIErrors::EnvironmentQueryContextInvalid));
            }
            AI::QueryDebugSnapshot snapshot{.query = plan.Id(),
                                            .generator = provenance.stage,
                                            .terminalStatus = AI::QueryExecutionStatus::Completed,
                                            .generated = total,
                                            .evaluated = evaluated,
                                            .invalidCoordinates = candidates.invalidCoordinates};
            const auto samples = std::min(evaluated, AI::QueryDebugCaptureSettings::MaximumSamples);
            snapshot.candidates.reserve(samples);
            snapshot.stages.reserve(samples * scoring.tests.size());
            std::vector<AI::QueryCandidateScore> scores;
            scores.reserve(evaluated);
            std::array<AI::QueryTestSample, AI::EnvironmentQuerySchemaLimits::Stages> scratch;
            auto facts = std::span{scratch}.first(scoring.tests.size());
            const auto testPoint = [&](const std::size_t index, const Math::WorldCoordinate64 &point) {
                const bool visible = scoring.visibility && candidates.clear[index];
                const auto *path = paths.empty() ? nullptr : &paths[index];
                return EvaluateLatticeTests(scoring.tests, point, visible, path, facts);
            };
            for (std::size_t index = 0; index < evaluated; ++index) {
                if (cancel.IsCancellationRequested())
                    return cancelled();
                const auto candidate = PreviewCandidateIndex(index, total, evaluated);
                const auto &point = std::get<Math::WorldCoordinate64>(candidates.items[candidate]);
                if (const auto tested = testPoint(index, point); tested.HasError())
                    return Preview::Failure(tested.ErrorValue());
                scores.push_back(scoring.plan.Evaluate(static_cast<std::uint32_t>(candidate), 0, facts));
                snapshot.RecordOutcome(scores.back().status);
                const auto sampled = snapshot.candidates.size();
                if (sampled < samples && index == PreviewCandidateIndex(sampled, evaluated, samples))
                    RecordLatticePreviewSample(snapshot, scoring, scores.back(), point, facts);
            }
            const auto winners = scoring.plan.SelectBest(scores, plan.ResultSchema().maximumResults);
            if (winners.HasError())
                return Preview::Failure(winners.ErrorValue());
            snapshot.winnerCount = winners.Value().size();
            const auto retained = winners.Value().first(std::min(snapshot.winnerCount, AI::QueryDebugCaptureSettings::MaximumSamples));
            snapshot.winners.assign(retained.begin(), retained.end());
            if (!retained.empty()) {
                const auto &winner = retained.front();
                const auto next = std::ranges::lower_bound(snapshot.candidates, winner.itemIndex, {}, &AI::QueryDebugCandidate::index);
                if (next != snapshot.candidates.end() && next->index != winner.itemIndex) {
                    // The endpoint samples bound every evaluated ID. Replace an interior row to preserve that coverage.
                    const auto old = next + 1 == snapshot.candidates.end() ? next - 1 : next;
                    const auto ordinal = PreviewEvaluationIndex(winner.itemIndex, total, evaluated);
                    const auto &point = std::get<Math::WorldCoordinate64>(candidates.items[winner.itemIndex]);
                    if (const auto tested = testPoint(ordinal, point); tested.HasError())
                        return Preview::Failure(tested.ErrorValue());
                    ReplaceLatticePreviewSample(snapshot, old, scoring, winner, point, facts);
                }
            }
            if (cancel.IsCancellationRequested())
                return cancelled();
            return Preview::Success(std::move(snapshot));
        }

        struct PointPreviewProgram final {
            AI::EnvironmentQueryPlan plan;
            std::shared_ptr<const AI::QueryContextSnapshot> contexts;
            LatticePreviewScoring scoring;
            AI::QueryGeneratorProvenance origin;
        };

        /** @brief Queues read-only ranking after any owner-lane inputs have been detached. */
        Result<EnvironmentQueryPreviewResultWork> QueuePreviewRanking(JobSystem &jobs, PointPreviewProgram program,
                                                                      std::optional<LatticePreviewCandidates> candidates,
                                                                      EnvironmentQueryPreviewNavigation::Evaluate navigation) {
            using Work = Result<EnvironmentQueryPreviewResultWork>;
            auto output = std::make_shared<std::shared_ptr<const AI::QueryDebugSnapshot>>();
            auto job = jobs.SubmitResult({.priority = JobPriority::Background, .resource = JobResource::Cpu},
                                         [program = std::move(program), candidates = std::move(candidates),
                                          navigation = std::move(navigation), output](const CancellationToken &cancel) mutable {
                auto evaluated = EvaluateLatticePreview(program.plan, *program.contexts, program.scoring, program.origin,
                                                        std::move(candidates), navigation, cancel);
                if (evaluated.HasError())
                    return Result<void>::Failure(std::move(evaluated).ErrorValue());
                *output = std::make_shared<const AI::QueryDebugSnapshot>(std::move(evaluated).Value());
                return Result<void>::Success();
            });
            if (job.HasError())
                return Work::Failure(std::move(job).ErrorValue());
            return Work::Success({std::move(job).Value(), std::move(output)});
        }

        /** @brief Rechecks the exact saved recipe and identity sidecar after ranking has finished. */
        Result<JobHandle> QueuePreviewSourceVerification(JobSystem &jobs, Assets::AssetCookInputSnapshot input) {
            return jobs.SubmitResult({.priority = JobPriority::Background, .resource = JobResource::Io},
                                     [input = std::move(input)](const CancellationToken &cancel) {
                if (auto verified = input.VerifyUnchanged(cancel); verified.HasError()) {
                    if (cancel.IsCancellationRequested())
                        return JobCancelled();
                    return Result<void>::Failure(
                        WithCause(MakeError(Assets::AssetSourceErrors::Conflict), std::move(verified).ErrorValue()));
                }
                return Result<void>::Success();
            });
        }

        /** @brief Admits one bounded detached point batch before any owner-lane Physics access. */
        Result<LatticePreviewCandidates> ReadPreviewSurface(const EnvironmentQueryPreviewNavigation::SurfaceSamples &samples,
                                                            const AI::QueryNavigationSurfaceSettings settings,
                                                            const CancellationToken &cancel) {
            using Candidates = Result<LatticePreviewCandidates>;
            if (cancel.IsCancellationRequested())
                return Candidates::Failure(MakeError(Assets::AssetSourceErrors::Cancelled));
            if (samples.invalidCoordinates > settings.maximumCandidates ||
                samples.points.size() > settings.maximumCandidates - samples.invalidCoordinates)
                return Candidates::Failure(MakeError(AI::AIErrors::EnvironmentQueryLimitExceeded));
            return Candidates::Success({{samples.points.begin(), samples.points.end()}, samples.invalidCoordinates});
        }

        /** @brief Exact query and result namespaces from current pinned source pairs. */
        struct QueryNamespace final {
            std::set<AI::QueryId> queries;
            std::set<AI::QueryResultSchemaId> results;
            std::optional<AI::EnvironmentQueryAsset> selected;
        };

        /** @brief Captures all registered query IDs and one optional duplication source, with bounded exact inputs. */
        Result<QueryNamespace> CaptureQueryNamespace(const std::filesystem::path &root, const Assets::AssetRegistrySnapshot &registry,
                                                     std::optional<Assets::AssetId> selected = {}) {
            using Namespace = Result<QueryNamespace>;
            const auto inventory =
                AuthoredAiSources::Capture(root, registry, AI::EnvironmentQuerySourceAssetType, EnvironmentQuerySourceCodec::MaximumBytes);
            if (inventory.HasError())
                return Namespace::Failure(inventory.ErrorValue());

            QueryNamespace names;
            for (const auto &file : inventory.Value().Sources()) {
                auto query = EnvironmentQuerySourceCodec::Decode(file.bytes);
                if (query.HasError())
                    return Namespace::Failure(query.ErrorValue());
                if (!names.queries.insert(query.Value().Id()).second)
                    return Namespace::Failure(MakeError(AI::AIErrors::EnvironmentQueryIdentityConflict));
                names.results.insert(query.Value().ResultSchema().id);
                if (file.record.id == selected)
                    names.selected = std::move(query).Value();
            }
            if (selected && !names.selected)
                return Namespace::Failure(MakeError(AI::AIErrors::EnvironmentQuerySchemaInvalid));
            if (const auto verified = inventory.Value().VerifyUnchanged(); verified.HasError())
                return Namespace::Failure(verified.ErrorValue());
            return Namespace::Success(std::move(names));
        }

        /** @brief Retains the selected source's exact stage and result contracts beneath a new QueryId. */
        Result<std::vector<std::uint8_t>> PrepareQueryCopy(const QueryNamespace &names) {
            using Copy = Result<std::vector<std::uint8_t>>;
            const auto id = AuthoredAiSources::Issue(names.queries);
            if (id.HasError())
                return Copy::Failure(id.ErrorValue());
            const auto &original = *names.selected;
            const auto stages = original.Stages();
            const auto query = AI::EnvironmentQueryAsset::Capture({.id = id.Value(),
                                                                   .displayName = original.DisplayName(),
                                                                   .result = original.ResultSchema(),
                                                                   .stages = {stages.begin(), stages.end()}});
            return query.HasValue() ? EnvironmentQuerySourceCodec::Encode(query.Value()) : Copy::Failure(query.ErrorValue());
        }

        /** @brief Checks current durable pairs under the publisher's Project lease, including other editors' creations. */
        Result<void> AdmitInitialQueryNamespace(const std::filesystem::path &root, AI::QueryId id, AI::QueryResultSchemaId result) {
            const auto current = AuthoredAiSources::CurrentRegistry(root);
            if (current.HasError())
                return Result<void>::Failure(current.ErrorValue());
            const auto names = CaptureQueryNamespace(root, current.Value());
            if (names.HasError())
                return Result<void>::Failure(names.ErrorValue());
            if (names.Value().queries.contains(id) || names.Value().results.contains(result))
                return Result<void>::Failure(MakeError(AI::AIErrors::EnvironmentQueryIdentityConflict));
            return Result<void>::Success();
        }

        /** @brief Localizes the exact qualification state of this saved document. */
        std::string_view DescriptorLabel(QueryDescriptorAvailability availability) {
            using enum QueryDescriptorAvailability;
            switch (availability) {
                case Validated:
                    return "workspace.environment_query.descriptors_valid";
                case Incompatible:
                    return "workspace.environment_query.descriptors_incompatible";
                case RegistryUnavailable:
                    return "workspace.environment_query.descriptors_unavailable";
            }
            return "workspace.environment_query.descriptors_unavailable";
        }

    }  // namespace

    /** @copydoc EditorWorkspaceController::IsEnvironmentQueryPreviewCurrent */
    bool EditorWorkspaceController::IsEnvironmentQueryPreviewCurrent(const EnvironmentQueryPreviewScene &pin,
                                                                     const std::optional<Runtime::RuntimeSceneView> &current) const {
        const auto &selection = m_selection.Current();
        return !m_playSession->IsActive() && !m_viewModel->HasWorldDocument() && current && current->IsCurrent() &&
               current->RuntimeId() == pin.runtime && current->StructuralRevision() == pin.structure &&
               current->DefinitionRevision() == m_activeRuntimeRevision &&
               current->DefinitionRevision().value == SceneState().document.State().value &&
               SceneState().document.Revision() == pin.document && selection.primary == pin.anchor &&
               (!pin.target || PreviewSelectionTarget(selection.objects, pin.anchor) == pin.target);
    }

    /** @copydoc EnvironmentQueryWorkspaceState::CaptureNavigation */
    Result<EnvironmentQueryPreviewNavigation::Captured> EditorWorkspaceController::EnvironmentQueryWorkspaceState::CaptureNavigation(
        EditorWorkspaceController &workspace, const Runtime::RuntimeSceneView &scene, SceneObjectId anchor, AI::QueryStageId stage) const {
        using Captured = Result<EnvironmentQueryPreviewNavigation::Captured>;
        const auto unavailable = [] {
            return Captured::Failure(MakeError(AI::AIErrors::EnvironmentQueryContextCapabilityUnavailable));
        };
        if (!previewNavigation || !previewNavigation->capture || !workspace.m_defaultScenePath)
            return unavailable();
        const auto projectRoot = workspace.ProjectRoot();
        const auto *asset =
            workspace.m_assetRegistry.FindByPath(WorkspacePortablePathText(workspace.m_defaultScenePath->lexically_relative(projectRoot)));
        if (!asset || asset->type.Value() != "core.scene")
            return unavailable();
        const auto actor = CapturePreviewActor(scene, anchor);
        if (actor.HasError())
            return Captured::Failure(actor.ErrorValue());
        const auto definition = workspace.BuildRuntimeSceneProjection(workspace.SceneState().document.Snapshot());
        if (definition.HasError())
            return Captured::Failure(definition.ErrorValue());
        return previewNavigation->capture(
            {projectRoot, asset->id, definition.Value(), scene, actor.Value().entity, actor.Value().point, stage});
    }

    /** @copydoc EnvironmentQueryWorkspaceState::MatchesSavedPreviewInput */
    bool EditorWorkspaceController::EnvironmentQueryWorkspaceState::MatchesSavedPreviewInput(
        const EnvironmentQueryWorkspaceDocument &document, const Assets::AssetCookInputSnapshot &input) const {
        const auto draft = drafts.find(document.identity.instance);
        const auto *source = input.Find(document.asset);
        if (document.dirty || document.conflict || draft == drafts.end() || !source || source->sourceDigest != document.source ||
            source->bytes.size() != draft->second.acceptedBytes)
            return false;
        // The cook metadata digest omits byte-level edits that invalidate the editor's saved identity.
        const auto sidecar = EnvironmentQueryWorkspaceSource::CaptureQuerySidecar(input.SourceRoot(), source->record);
        return sidecar.HasValue() && sidecar.Value().exists && sidecar.Value().digest == draft->second.sidecar &&
               input.VerifyUnchanged().HasValue();
    }

    /** @copydoc EditorWorkspaceController::StartEnvironmentQueryPreview */
    Result<void> EditorWorkspaceController::StartEnvironmentQueryPreview(EnvironmentQueryWorkspaceDocument &document,
                                                                         const EnvironmentQueryPreviewRequest &request) {
        if (document.dirty || document.conflict)
            return Result<void>::Failure(MakeError(Assets::AssetSourceErrors::Conflict));
        if (!m_querySchema || !m_sourceRecoveryJobs || UsesGameplayPointTests(document))
            return Result<void>::Failure(MakeError(AI::AIErrors::EnvironmentQueryDescriptorUnavailable));
        if (m_environmentQuery->previewWork)
            return Result<void>::Failure(MakeError(AI::AIErrors::EnvironmentQueryLimitExceeded));
        const auto current = ReadAuthoredRuntimeScene();
        if (!request.anchor || !current)
            return Result<void>::Failure(MakeError(AI::AIErrors::EnvironmentQueryContextMissing));
        const EnvironmentQueryPreviewScene pin{request.scene, *request.anchor, current->RuntimeId(), current->StructuralRevision(),
                                               request.target};
        if (!IsEnvironmentQueryPreviewCurrent(pin, current) || !RegisteredQueryDocument(document, m_assetRegistry))
            return Result<void>::Failure(MakeError(AI::AIErrors::EnvironmentQueryContextStale));
        auto captured = CaptureQuerySource(ProjectRoot(), m_assetRegistry, document.asset);
        if (captured.HasError())
            return Result<void>::Failure(captured.ErrorValue());
        if (!m_environmentQuery->MatchesSavedPreviewInput(document, captured.Value()))
            return Result<void>::Failure(MakeError(Assets::AssetSourceErrors::Conflict));

        auto plan = AI::EnvironmentQueryPlan::Compile(*document.query, *m_querySchema);
        if (plan.HasError())
            return Result<void>::Failure(plan.ErrorValue());
        const auto stages = plan.Value().Stages();
        if (!document.settings)
            return Result<void>::Failure(MakeError(AI::AIErrors::EnvironmentQueryDescriptorUnavailable));
        const auto *surface = std::get_if<AI::QueryNavigationSurfaceSettings>(&document.settings->alternateGenerator);
        const auto *generator = m_querySchema->Find(stages.front().generator);
        if (!generator)
            return Result<void>::Failure(MakeError(AI::AIErrors::EnvironmentQueryDescriptorUnavailable));
        auto contexts = CaptureLatticePreviewContext(plan.Value(), *m_querySchema, *current, pin, m_environmentQuery->contextAccess);
        if (contexts.HasError())
            return Result<void>::Failure(contexts.ErrorValue());
        auto scoring = CaptureLatticePreviewScoring(plan.Value(), *m_querySchema, *contexts.Value(), *document.settings);
        if (scoring.HasError())
            return Result<void>::Failure(scoring.ErrorValue());
        const AI::QueryGeneratorProvenance origin{stages.front().id, generator->id, generator->origin.provider,
                                                  contexts.Value()->Revision()};
        PointPreviewProgram program{std::move(plan).Value(), std::move(contexts).Value(), std::move(scoring).Value(), origin};
        std::optional<LatticePreviewCandidates> candidates;
        if (!surface && program.scoring.visibility) {
            const auto &stage = *program.scoring.visibility;
            auto generated = GenerateLatticePreview(program.plan, *program.contexts, origin);
            if (generated.HasError())
                return Result<void>::Failure(std::move(generated).ErrorValue());
            auto visibility = CaptureVisibilityPreview(std::move(generated).Value(), *program.contexts, stage, *current, pin.anchor,
                                                       program.scoring.navigation.has_value(), m_environmentQuery->previewPhysics);
            if (visibility.HasError())
                return Result<void>::Failure(std::move(visibility).ErrorValue());
            candidates.emplace(std::move(visibility).Value());
        }
        EnvironmentQueryPreviewNavigation::Captured navigation;
        if (surface || program.scoring.navigation) {
            const auto stage = program.scoring.navigation ? program.scoring.navigation->stage : origin.stage;
            auto access = m_environmentQuery->CaptureNavigation(*this, *current, pin.anchor, stage);
            if (access.HasError())
                return Result<void>::Failure(std::move(access).ErrorValue());
            navigation = std::move(access).Value();
            if (surface ? !navigation.surface : !navigation.paths)
                return Result<void>::Failure(MakeError(AI::AIErrors::EnvironmentQueryContextCapabilityUnavailable));
        }
        EnvironmentQueryPreviewWork active{.instance = document.identity.instance,
                                           .revision = document.revision,
                                           .source = document.source,
                                           .savedInput = std::move(captured).Value()};
        if (surface) {
            struct SurfaceOutput final {
                LatticePreviewCandidates candidates;
                EnvironmentQueryPreviewNavigation::Evaluate paths;
            };

            const bool pathTests = program.scoring.navigation.has_value();
            const auto output = std::make_shared<SurfaceOutput>();
            auto job = m_sourceRecoveryJobs->SubmitResult({.priority = JobPriority::Background, .resource = JobResource::Cpu},
                                                          [sample = std::move(navigation.surface), settings = *surface, origin, pathTests,
                                                           output](const CancellationToken &cancel) {
                auto result = sample(settings, origin, pathTests, cancel);
                if (result.HasError())
                    return Result<void>::Failure(std::move(result).ErrorValue());
                auto samples = std::move(result).Value();
                if (pathTests && !samples.paths)
                    return Result<void>::Failure(MakeError(AI::AIErrors::EnvironmentQueryContextCapabilityUnavailable));
                auto generated = ReadPreviewSurface(samples, settings, cancel);
                if (generated.HasError())
                    return Result<void>::Failure(std::move(generated).ErrorValue());
                *output = {std::move(generated).Value(), std::move(samples.paths)};
                return Result<void>::Success();
            });
            if (job.HasError())
                return Result<void>::Failure(std::move(job).ErrorValue());
            active.work.job = std::move(job).Value();
            active.resume = [program = std::move(program), output, anchor = pin.anchor, pathTests, jobs = m_sourceRecoveryJobs,
                             physics = m_environmentQuery->previewPhysics](const Runtime::RuntimeSceneView &scene) mutable {
                using Work = Result<EnvironmentQueryPreviewResultWork>;
                auto candidates = std::move(output->candidates);
                if (const auto &stage = program.scoring.visibility) {
                    auto visibility =
                        CaptureVisibilityPreview(std::move(candidates), *program.contexts, *stage, scene, anchor, pathTests, physics);
                    if (visibility.HasError())
                        return Work::Failure(std::move(visibility).ErrorValue());
                    candidates = std::move(visibility).Value();
                }
                return QueuePreviewRanking(*jobs, std::move(program), std::move(candidates), std::move(output->paths));
            };
        } else {
            auto ranking =
                QueuePreviewRanking(*m_sourceRecoveryJobs, std::move(program), std::move(candidates), std::move(navigation.paths));
            if (ranking.HasError())
                return Result<void>::Failure(std::move(ranking).ErrorValue());
            active.work = std::move(ranking).Value();
        }
        m_environmentQuery->previewWork.emplace(std::move(active));
        document.preview = {.status = EnvironmentQueryPreviewStatus::Running, .scene = pin};
        return Result<void>::Success();
    }

    /** @copydoc EditorWorkspaceController::FocusEnvironmentQueryCandidate */
    void EditorWorkspaceController::FocusEnvironmentQueryCandidate(EnvironmentQueryWorkspaceDocument &document,
                                                                   const EnvironmentQueryPreviewRequest &request) {
        auto &preview = document.preview;
        if (preview.status != EnvironmentQueryPreviewStatus::Ready || !preview.snapshot || !request.candidate ||
            request.previewEvidence != preview.snapshot || request.scene != preview.scene.document)
            return;
        const auto current = ReadAuthoredRuntimeScene();
        if (!RegisteredQueryDocument(document, m_assetRegistry) || !IsEnvironmentQueryPreviewCurrent(preview.scene, current)) {
            preview = {.status = EnvironmentQueryPreviewStatus::Stale, .diagnostic = MakeError(AI::AIErrors::EnvironmentQueryContextStale)};
            return;
        }
        const auto source = CaptureQuerySource(ProjectRoot(), m_assetRegistry, document.asset);
        if (source.HasError() || !m_environmentQuery->MatchesSavedPreviewInput(document, source.Value())) {
            preview = {.status = EnvironmentQueryPreviewStatus::Stale, .diagnostic = MakeError(Assets::AssetSourceErrors::Conflict)};
            return;
        }
        const auto &samples = preview.snapshot->candidates;
        const auto candidate = std::ranges::find(samples, *request.candidate, &AI::QueryDebugCandidate::index);
        if (candidate == samples.end() || !candidate->point)
            return;
        const auto millimeters = candidate->point->Millimeters();
        const auto meters = [](std::int64_t value) {
            return static_cast<float>(static_cast<double>(value) / 1000.0);
        };
        const Math::Vec3 point{meters(millimeters[0]), meters(millimeters[1]), meters(millimeters[2])};
        const auto framed = m_viewport.Focus({point, point}, 1.0F);
        ApplyViewportCameraChange(framed, "Query preview focus");
        if (framed.HasValue())
            static_cast<void>(ProcessActivePanelCommand({.command = EditorWorkspaceViewCommand::ChangeActivePanel,
                                                         .targetIndex = static_cast<int>(WorkspaceDockArea::Document),
                                                         .stringPayload = "horo.viewport"}));
    }

    /** @copydoc EditorWorkspaceController::ProcessEnvironmentQueryPreview */
    bool EditorWorkspaceController::ProcessEnvironmentQueryPreview(const EditorWorkspaceViewCommandData &command) {
        if (command.command != EditorWorkspaceViewCommand::PreviewEnvironmentQuery)
            return false;
        if (!command.environmentQueryPreview)
            return true;
        const auto &request = *command.environmentQueryPreview;
        if (m_viewModel->ActiveDocument() != request.instance)
            return true;
        auto &documents = m_viewModel->Ai().environmentQueryDocuments;
        const auto document = std::ranges::find_if(documents, [&](const auto &entry) {
            return entry.identity.instance == request.instance && entry.source == request.source;
        });
        if (document == documents.end())
            return true;
        if (request.action == EnvironmentQueryPreviewAction::FocusCandidate) {
            FocusEnvironmentQueryCandidate(*document, request);
            return true;
        }
        const bool ownsJob = m_environmentQuery->previewWork && m_environmentQuery->previewWork->instance == request.instance;
        if (request.action == EnvironmentQueryPreviewAction::Cancel) {
            if (ownsJob) {
                StopEnvironmentQueryPreview();
                document->preview = {.status = EnvironmentQueryPreviewStatus::Cancelled};
            }
            return true;
        }
        if (ownsJob)
            return true;
        const auto started = StartEnvironmentQueryPreview(*document, request);
        if (started.HasError()) {
            const auto &error = started.ErrorValue();
            const bool stale = error.code.Value() == AI::AIErrors::EnvironmentQueryContextStale.code.Value() ||
                               error.code.Value() == Assets::AssetSourceErrors::Conflict.code.Value();
            document->preview = {.status = stale ? EnvironmentQueryPreviewStatus::Stale : EnvironmentQueryPreviewStatus::Failed,
                                 .diagnostic = error};
        }
        return true;
    }

    /** @copydoc EditorWorkspaceController::StopEnvironmentQueryPreview */
    void EditorWorkspaceController::StopEnvironmentQueryPreview() {
        if (m_environmentQuery->previewWork) {
            static_cast<void>(m_environmentQuery->previewWork->work.job.RequestCancel());
            m_environmentQuery->previewWork.reset();
        }
    }

    void EditorWorkspaceController::RefreshLiveEnvironmentQueryPreview(const std::optional<Runtime::EntityRef> owner) {
        auto &inspection = m_viewModel->PlayInspection();
        inspection.queryDocument = {};
        std::optional<EditorPlayQueryInspectionSelection> selection;
        if (owner && m_playSession->AuthoringRevision() == SceneState().document.Revision() &&
            m_viewModel->playViewSource != EditorPlayViewSource::MountedWorld &&
            (m_viewModel->playState == EditorPlayState::Playing || m_viewModel->playState == EditorPlayState::Paused)) {
            const auto active = m_viewModel->ActiveDocument();
            const auto &documents = m_viewModel->Ai().environmentQueryDocuments;
            const auto found = std::ranges::find_if(documents, [active](const auto &document) {
                return document.identity.instance == active;
            });
            if (found != documents.end() && found->query && !found->dirty && !found->conflict) {
                const EnvironmentQueryDocumentFence fence{found->identity.instance, found->revision};
                if (m_environmentQuery->playDigestFence != fence || m_environmentQuery->playDigestRuntime != owner->runtime) {
                    m_environmentQuery->playDigestFence = fence;
                    m_environmentQuery->playDigestRuntime = owner->runtime;
                    m_environmentQuery->playDigest = m_playSession->ResolveQueryInspectionSource(*found->query);
                }
                if (m_environmentQuery->playDigest) {
                    inspection.queryDocument = found->identity.instance;
                    selection.emplace(*owner, found->query->Id(), *m_environmentQuery->playDigest);
                }
            }
        } else {
            m_environmentQuery->playDigestRuntime = {};
        }
        inspection.queryInspection = m_playSession->InspectQuery(selection);
    }

    /** @copydoc EditorWorkspaceController::UpdateEnvironmentQueryPreview */
    void EditorWorkspaceController::UpdateEnvironmentQueryPreview() {
        using enum EnvironmentQueryPreviewStatus;
        auto &documents = m_viewModel->Ai().environmentQueryDocuments;
        if (documents.empty())
            return;
        const auto current = ReadAuthoredRuntimeScene();
        for (auto &document : documents) {
            auto &preview = document.preview;
            if (preview.status != Running && preview.status != Ready)
                continue;
            if (RegisteredQueryDocument(document, m_assetRegistry) && IsEnvironmentQueryPreviewCurrent(preview.scene, current))
                continue;
            if (m_environmentQuery->previewWork && m_environmentQuery->previewWork->instance == document.identity.instance)
                StopEnvironmentQueryPreview();
            preview = {.status = Stale, .diagnostic = MakeError(AI::AIErrors::EnvironmentQueryContextStale)};
        }
        if (!m_environmentQuery->previewWork)
            return;
        const auto job = m_environmentQuery->previewWork->work.job.Snapshot();
        if (!job || !job->terminalResult)
            return;
        auto work = std::move(*m_environmentQuery->previewWork);
        m_environmentQuery->previewWork.reset();
        const auto document = std::ranges::find_if(documents, [&](const auto &entry) {
            return entry.identity.instance == work.instance;
        });
        if (document == documents.end())
            return;
        auto &preview = document->preview;
        if (document->dirty || document->conflict || document->revision != work.revision || document->source != work.source ||
            !RegisteredQueryDocument(*document, m_assetRegistry) || !IsEnvironmentQueryPreviewCurrent(preview.scene, current)) {
            preview = {.status = Stale, .diagnostic = MakeError(AI::AIErrors::EnvironmentQueryContextStale)};
            return;
        }
        if (job->state != JobState::Succeeded) {
            const auto &error = job->terminalResult->error;
            const auto &conflict = Assets::AssetSourceErrors::Conflict;
            const bool savedSourceChanged = !work.savedInput && error && error->domain.Value() == conflict.domain.Value() &&
                                            error->code.Value() == conflict.code.Value();
            preview = {.status = job->state == JobState::Cancelled ? Cancelled : (savedSourceChanged ? Stale : Failed),
                       .diagnostic = error};
            return;
        }
        if (work.resume) {
            auto ranking = work.resume(*current);
            if (ranking.HasError()) {
                preview = {.status = Failed, .diagnostic = std::move(ranking).ErrorValue()};
                return;
            }
            work.resume = {};
            work.work = std::move(ranking).Value();
            m_environmentQuery->previewWork.emplace(std::move(work));
            return;
        }
        if (!work.work.result || !*work.work.result) {
            preview = {.status = Failed, .diagnostic = MakeError(AI::AIErrors::EnvironmentQueryProviderFailed)};
            return;
        }
        if (work.savedInput) {
            auto verification = QueuePreviewSourceVerification(*m_sourceRecoveryJobs, std::move(*work.savedInput));
            if (verification.HasError()) {
                preview = {.status = Failed, .diagnostic = std::move(verification).ErrorValue()};
                return;
            }
            work.savedInput.reset();
            work.work.job = std::move(verification).Value();
            m_environmentQuery->previewWork.emplace(std::move(work));
            return;
        }
        preview.status = Ready;
        preview.snapshot = std::move(*work.work.result);
    }

    /** @copydoc EditorWorkspaceController::CopyEnvironmentQuerySource */
    bool EditorWorkspaceController::CopyEnvironmentQuerySource(const ContentBrowserAssetTransferPlan &plan, Assets::AssetId newId) {
        const auto fail = [&](std::string_view key) {
            m_viewModel->contentBrowserOperationError = key;
            return false;
        };
        if (plan.companions.size() != 2 || std::ranges::find(plan.companions, plan.sourceSidecar) == plan.companions.end())
            return fail("workspace.content_browser.operation.companion_invalid");
        if (!newId.IsValid())
            return fail("workspace.content_browser.operation.copy_failed");
        const auto relative = WorkspacePortablePathText(plan.destination.lexically_relative(plan.projectRoot));
        const auto path = ProjectPath::Parse(relative);
        const auto type = Assets::AssetTypeId::Parse(AI::EnvironmentQuerySourceAssetType);
        if (path.HasError() || type.HasError())
            return fail("workspace.content_browser.operation.invalid_target");
        try {
            const auto registry = m_mutableAssetRegistry->Snapshot();
            const auto *current = registry.Find(plan.assetId);
            if (!current || current->sourcePath.String() != WorkspacePortablePathText(plan.source.lexically_relative(plan.projectRoot)))
                return fail("workspace.environment_query.copy_failed");
            const auto names = CaptureQueryNamespace(plan.projectRoot, registry, plan.assetId);
            if (names.HasError())
                return fail("workspace.environment_query.copy_failed");
            const auto prepared = PrepareQueryCopy(names.Value());
            if (prepared.HasError() || m_mutableAssetRegistry->Snapshot().Revision() != registry.Revision())
                return fail("workspace.environment_query.copy_failed");
            const auto bytes = std::as_bytes(std::span{prepared.Value()});
            Application::PreparedAuthoredProjectAssetBatch batch{newId.ToString(),
                                                                 plan.projectRoot,
                                                                 {{newId, type.Value(), path.Value(), {bytes.begin(), bytes.end()}}}};
            Application::ProjectAssetImportCommitter writer{*m_mutations, *m_durableFiles, m_mutableAssetRegistry};
            const auto written = writer.CommitAuthored(batch);
            return FinishAuthoredAssetPublication(writer.LastReceipt(), written, "workspace.environment_query.copy_failed");
        } catch (...) {
            return fail("workspace.environment_query.copy_failed");
        }
    }

    /** @copydoc EditorWorkspaceController::CreateInitialEnvironmentQuerySource */
    Result<AI::EnvironmentQueryAsset> EditorWorkspaceController::CreateInitialEnvironmentQuerySource(
        const EnvironmentQueryCreationRequest &request, AI::QueryId id, AI::QueryStageId stage, AI::QueryResultSchemaId result) const {
        using Source = Result<AI::EnvironmentQueryAsset>;
        if (request.perception) {
            if (request.distance || !std::holds_alternative<std::monostate>(request.alternateGenerator))
                return Source::Failure(MakeError(AI::AIErrors::EnvironmentQuerySchemaInvalid));
            const auto test = AuthoredAiSources::Issue<AI::QueryStageId>(std::set{stage});
            if (test.HasError())
                return Source::Failure(test.ErrorValue());
            return AI::CreateBuiltinPerceptionQuery(id, stage, test.Value(), result, request.name, *request.perception,
                                                    request.maximumResults);
        }
        const auto buildGenerator = [&]() {
            if (const auto *surface = std::get_if<AI::QueryNavigationSurfaceSettings>(&request.alternateGenerator))
                return AI::CreateBuiltinNavigationSurfaceQuery(id, stage, result, request.name, *surface, request.maximumResults);
            if (const auto *points = std::get_if<std::vector<Math::WorldCoordinate64>>(&request.alternateGenerator))
                return AI::CreateBuiltinAuthoredPointQuery(id, stage, result, request.name, *points, request.maximumResults);
            return m_environmentQuery->latticeFactory(id, stage, result, request.name, request.lattice, request.maximumResults);
        };
        auto generator = buildGenerator();
        if (!request.distance || generator.HasError())
            return generator;
        if (generator.Value().Stages().size() != 1)
            return Source::Failure(MakeError(AI::AIErrors::EnvironmentQuerySchemaInvalid));
        const auto test = AuthoredAiSources::Issue<AI::QueryStageId>(std::set{stage});
        if (test.HasError())
            return Source::Failure(test.ErrorValue());
        return AI::AddBuiltinPointDistanceTest(generator.Value(), test.Value(), *request.distance);
    }

    /** @copydoc EditorWorkspaceController::PublishInitialEnvironmentQuery */
    void EditorWorkspaceController::PublishInitialEnvironmentQuery(const std::filesystem::path &destination,
                                                                   const EnvironmentQueryCreationRequest &request, Assets::AssetId newId) {
        auto &error = m_viewModel->contentBrowserOperationError;
        error = "workspace.environment_query.create_failed";
        try {
            const auto root = ProjectRoot();
            const auto path = ProjectPath::Parse(WorkspacePortablePathText(destination.lexically_relative(root)));
            const auto type = Assets::AssetTypeId::Parse(AI::EnvironmentQuerySourceAssetType);
            const auto id = AuthoredAiSources::Issue<AI::QueryId>();
            const auto stage = AuthoredAiSources::Issue<AI::QueryStageId>();
            const auto result = AuthoredAiSources::Issue<AI::QueryResultSchemaId>();
            if (!newId.IsValid() || path.HasError() || type.HasError() || id.HasError() || stage.HasError() || result.HasError())
                return;
            const auto source = CreateInitialEnvironmentQuerySource(request, id.Value(), stage.Value(), result.Value());
            const auto stageCount = request.perception || request.distance ? 2U : 1U;
            if (source.HasError() || source.Value().Id() != id.Value() || source.Value().ResultSchema().id != result.Value() ||
                source.Value().Stages().size() != stageCount || source.Value().Stages().front().id != stage.Value() ||
                !EnvironmentQueryWorkspaceSource::ReadEditableSettings(source.Value(), *m_querySchema).HasValue())
                return;
            const auto encoded = EnvironmentQuerySourceCodec::Encode(source.Value());
            if (encoded.HasError())
                return;
            const auto bytes = std::as_bytes(std::span{encoded.Value()});
            const Application::PreparedAuthoredProjectAssetBatch batch{newId.ToString(),
                                                                       root,
                                                                       {{newId, type.Value(), path.Value(), {bytes.begin(), bytes.end()}}}};
            Application::ProjectAssetImportCommitter writer{*m_mutations, *m_durableFiles, m_mutableAssetRegistry};
            const auto written = writer.CommitAuthored(batch, {}, [&] {
                return AdmitInitialQueryNamespace(root, id.Value(), result.Value());
            });
            if (FinishAuthoredAssetPublication(writer.LastReceipt(), written, "workspace.environment_query.create_failed"))
                OpenSourceFile({.path = destination, .origin = SourceOpenOrigin::Command, .mode = SourceOpenMode::EmbeddedOnly});
        } catch (...) {
            // The publisher contains native and admission failures and returns its durable receipt.
        }
    }

    /** @copydoc EditorWorkspaceView::DrawEnvironmentQueryDocument */
    bool EditorWorkspaceView::DrawEnvironmentQueryDocument(const EditorWorkspaceViewModel &viewModel,
                                                           EditorWorkspaceViewCommandData &outCommand) const {
        const auto opened = std::ranges::find_if(viewModel.Ai().environmentQueryDocuments, [&](const auto &document) {
            return document.identity.instance == viewModel.ActiveDocument();
        });
        if (opened == viewModel.Ai().environmentQueryDocuments.end())
            return false;
        const auto text = [&](std::string_view key) {
            return m_context.localization.Get("editor", key);
        };
        const auto label = [&](std::string_view value, const auto &color) {
            Ui::WrappedText(ImGui::GetContentRegionAvail().x, value, color, m_context.theme.fonts);
        };
        const auto &query = *opened->query;
        auto authoring = m_environmentQueryAuthoring.Draw({.fence = {opened->identity.instance, opened->revision},
                                                           .query = query,
                                                           .channels = viewModel.physicsQueryChannels,
                                                           .point = opened->settings ? &*opened->settings : nullptr,
                                                           .perception = opened->perception ? &*opened->perception : nullptr,
                                                           .schema = opened->authoringSchema.get(),
                                                           .recovery = opened->recovery,
                                                           .dirty = opened->dirty,
                                                           .canUndo = opened->canUndo,
                                                           .canRedo = opened->canRedo,
                                                           .conflict = opened->conflict,
                                                           .hasDiagnostic = opened->diagnostic.has_value()});
        if (authoring.edit)
            outCommand = {.command = EditorWorkspaceViewCommand::EditEnvironmentQuery,
                          .ai = WorkspaceAiAuthoringRequests{.environmentQueryEdit = std::move(authoring.edit)}};
        if (authoring.skipPreview)
            return true;
        const bool liveSource =
            viewModel.PlayInspection().queryDocument == opened->identity.instance && !opened->dirty && !opened->conflict;
        label(text(DescriptorLabel(liveSource ? QueryDescriptorAvailability::Validated : opened->descriptors)), Theme::Muted());
        if ((liveSource || opened->settings || opened->perception) &&
            (viewModel.playState == EditorPlayState::Playing || viewModel.playState == EditorPlayState::Paused)) {
            DrawLiveQueryPreview(viewModel, *opened, m_context.localization, m_context.theme.fonts);
            return true;
        }

        if (UsesGameplayPointTests(*opened)) {
            label(text("workspace.environment_query.live_select"), Theme::Muted());
            return true;
        }
        if (opened->perception) {
            label(text("workspace.environment_query.perception_preview"), Theme::Muted());
            return true;
        }
        using enum EnvironmentQueryPreviewStatus;
        const auto &preview = opened->preview;
        const bool running = preview.status == Running;
        const bool sceneAvailable = !viewModel.HasWorldDocument() && viewModel.primarySelection && viewModel.documentRevision.value != 0 &&
                                    (viewModel.playState == EditorPlayState::Idle || viewModel.playState == EditorPlayState::Failed);
        const bool needsTarget = opened->settings && NeedsPreviewTarget(*opened->settings);
        const auto target = needsTarget && viewModel.primarySelection
                                ? PreviewSelectionTarget(viewModel.selectedObjects, *viewModel.primarySelection)
                                : std::nullopt;
        const bool missingTarget = needsTarget && !target.has_value();
        if (missingTarget)
            label(text("workspace.environment_query.preview_select_target"), Theme::Muted());
        const bool previewAvailable = sceneAvailable && (!needsTarget || target.has_value());
        const auto action = text(running ? "workspace.environment_query.preview_cancel" : "workspace.environment_query.preview_run");
        if (Ui::Button({.label = action.c_str(),
                        .enabled = running || (previewAvailable && !opened->dirty && !opened->conflict &&
                                               opened->descriptors == QueryDescriptorAvailability::Validated),
                        .font = m_context.theme.fonts.sans}))
            outCommand = {.command = EditorWorkspaceViewCommand::PreviewEnvironmentQuery,
                          .environmentQueryPreview =
                              EnvironmentQueryPreviewRequest{.instance = opened->identity.instance,
                                                             .source = opened->source,
                                                             .scene = viewModel.documentRevision,
                                                             .anchor = viewModel.primarySelection,
                                                             .action = running ? EnvironmentQueryPreviewAction::Cancel
                                                                               : EnvironmentQueryPreviewAction::Run,
                                                             .target = target}};
        constexpr std::array StatusKeys{"workspace.environment_query.preview_select_scene_object",
                                        "workspace.environment_query.preview_running",
                                        "workspace.environment_query.preview_ready",
                                        "workspace.environment_query.preview_stale",
                                        "workspace.environment_query.preview_cancelled",
                                        "workspace.environment_query.preview_failed"};
        if (preview.status != Idle || (!sceneAvailable && !missingTarget))
            label(text(StatusKeys[static_cast<std::size_t>(preview.status)]), preview.diagnostic ? Theme::Warn() : Theme::Muted());
        if (preview.status == Failed && preview.diagnostic && !preview.diagnostic->message.empty())
            label(preview.diagnostic->message, Theme::Warn());
        if (!preview.snapshot)
            return true;
        const auto &snapshot = *preview.snapshot;
        auto previewDescription = text(query.Stages().size() == 1 ? "workspace.environment_query.preview_generator_only"
                                                                  : "workspace.environment_query.preview_distance");
        if (opened->settings && opened->settings->navigation)
            previewDescription = text("workspace.environment_query.preview_navigation");
        else if (opened->settings && opened->settings->visibility)
            previewDescription = text("workspace.environment_query.preview_visibility");
        label(previewDescription, Theme::Muted());
        const auto evaluated = snapshot.generated != snapshot.evaluated
                                   ? std::format(" / {} {}", text("workspace.environment_query.preview_evaluated"), snapshot.evaluated)
                                   : std::string{};
        label(std::format("{} {}{} / {} {} / {} {} / {} {}", text("workspace.environment_query.preview_generated"), snapshot.generated,
                          evaluated, text("workspace.environment_query.preview_shown"), snapshot.candidates.size(),
                          text("workspace.environment_query.preview_ranked"), snapshot.winnerCount,
                          text("workspace.environment_query.preview_invalid_coordinates"), snapshot.invalidCoordinates),
              Theme::Text());
        DrawQueryOutcomeCounts(snapshot, m_context.localization, m_context.theme.fonts);
        for (const auto &candidate : snapshot.candidates) {
            DrawQueryPreviewCandidate(snapshot, candidate, m_context.localization, m_context.theme.fonts);
            if (!candidate.point || preview.status != Ready || snapshot.stale)
                continue;
            ImGui::PushID(static_cast<int>(candidate.index));
            const bool focus = Ui::Button(
                {.label = text("workspace.environment_query.preview_frame_candidate").c_str(), .font = m_context.theme.fonts.sans});
            ImGui::PopID();
            if (focus)
                outCommand = {.command = EditorWorkspaceViewCommand::PreviewEnvironmentQuery,
                              .environmentQueryPreview =
                                  EnvironmentQueryPreviewRequest{.instance = opened->identity.instance,
                                                                 .source = opened->source,
                                                                 .scene = preview.scene.document,
                                                                 .action = EnvironmentQueryPreviewAction::FocusCandidate,
                                                                 .previewEvidence = preview.snapshot,
                                                                 .candidate = candidate.index}};
        }
        return true;
    }
}  // namespace Horo::Editor
