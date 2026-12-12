#include "GameAgentInspection.h"

#include "EditorUiLabelWrap.h"
#include "Horo/AI/AiAgentInspection.h"
#include "Horo/AI/DecisionStepTrace.h"
#include "Horo/Assets/AssetId.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/EditorUiLayout.h"

#include <algorithm>
#include <array>
#include <format>
#include <imgui_internal.h>
#include <limits>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace Horo::Editor {
    namespace {
        constexpr GuiLocalizationScope BlackboardText{"workspace.blackboard"};

        /** @brief Collects at most one action for the host's available command slot. */
        struct DecisionDebugRequest final {
            bool canRequestAction{};
            std::optional<EditorPlayDecisionDebugCommand> action;
        };

        /** @brief Keeps interactive controls scoped to one exact runtime agent generation. */
        class ScopedAgentIdentity final {
        public:
            explicit ScopedAgentIdentity(AI::AgentHandle agent) {
                const auto incarnation = agent.incarnation.Value();
                ImGui::PushID(static_cast<int>(incarnation >> 32U));
                ImGui::PushID(static_cast<int>(incarnation & 0xffffffffU));
                ImGui::PushID(static_cast<int>(agent.slot.index));
                ImGui::PushID(static_cast<int>(agent.slot.generation));
            }

            ~ScopedAgentIdentity() {
                ImGui::PopID();
                ImGui::PopID();
                ImGui::PopID();
                ImGui::PopID();
            }

            ScopedAgentIdentity(const ScopedAgentIdentity &) = delete;
            ScopedAgentIdentity &operator=(const ScopedAgentIdentity &) = delete;
        };

        /** @brief Selects a localized label for the typed runtime phase. */
        std::string_view DecisionProblemPhaseText(const EditorPlayDecisionPhase phase) {
            switch (phase) {
                case EditorPlayDecisionPhase::TaskProvider:
                    return "ai_problem_provider";
                case EditorPlayDecisionPhase::Commit:
                    return "ai_problem_commit";
                case EditorPlayDecisionPhase::Evaluate:
                    return "ai_problem_evaluate";
            }
            return "ai_problem_evaluate";
        }

        /** @brief Uses the existing localized Blackboard vocabulary for the runtime schema types. */
        std::string_view ValueType(const AI::BlackboardValueKind kind) {
            using enum AI::BlackboardValueKind;
            switch (kind) {
                case Boolean:
                    return "bool";
                case SignedInteger:
                    return "integer";
                case Scalar:
                    return "scalar";
                case EntityReference:
                    return "entity";
                case AssetReference:
                    return "asset";
                case WorldCoordinate:
                    return "coordinate";
                case Count:
                    return "type";
            }
            return "type";
        }

        /** @brief Displays only the value already disclosed by the runtime snapshot. */
        std::string ScalarText(const AI::BlackboardScalarValue &scalar, const ILocalizationService &localization) {
            return std::visit([&]<class T>(const T &value) -> std::string {
                if constexpr (std::is_same_v<T, bool>)
                    return BlackboardText.Text(localization, value ? "value_true" : "value_false");
                else if constexpr (std::is_same_v<T, AI::BlackboardStoredEntityReference>)
                    return std::format("{} / {}:{}", value.sceneIncarnation, value.slot, value.generation);
                else if constexpr (std::is_same_v<T, AI::BlackboardStoredAssetReference>)
                    return Assets::AssetId::FromBytes(value.canonicalBytes).ToString();
                else if constexpr (std::is_same_v<T, Math::WorldCoordinate64>) {
                    const auto position = value.Millimeters();
                    return std::format("{} / {} / {}", position[0], position[1], position[2]);
                } else
                    return std::format("{}", value);
            }, scalar);
        }

        /** @brief Formats the copied row without interpreting opaque or denied values. */
        std::string RowText(const AI::AiInspectionBlackboardRow &row, const ILocalizationService &localization) {
            const auto text = [&](const std::string_view key) -> const std::string & {
                return kGameTextScope.Text(localization, key);
            };
            using enum AI::AiInspectionValueStatus;
            if (row.status == Unset)
                return text("ai_inspection_unset");
            if (row.status == Unavailable)
                return text("ai_inspection_unavailable");
            if (row.status != Present || !row.value)
                return text("ai_inspection_redacted");
            if (const auto *scalar = std::get_if<AI::BlackboardScalarValue>(&*row.value))
                return ScalarText(*scalar, localization);
            if (const auto *collection = std::get_if<AI::BlackboardCollectionValue>(&*row.value)) {
                std::string result{"["};
                for (const auto &value : std::span{collection->elements}.first(collection->count)) {
                    if (result.size() > 1)
                        result += ", ";
                    result += ScalarText(value, localization);
                }
                result += ']';
                return result;
            }
            return text("ai_inspection_redacted");
        }

        /** @brief Compares detached values only while the current row still allows reads. */
        void DrawBlackboard(const AI::AiAgentInspectionSnapshot &current, const AI::AiAgentInspectionSnapshot *baseline,
                            std::string_view filter, const GameInspectionDrawContext &context) {
            using enum AI::AiInspectionValueStatus;
            const auto &localization = context.localization;
            for (const auto &row : current.keys) {
                const auto key = std::to_string(row.key.Value());
                const auto &type = BlackboardText.Text(localization, ValueType(row.kind));
                if (!filter.empty() && key.find(filter) == std::string::npos && type.find(filter) == std::string::npos)
                    continue;
                auto value = RowText(row, localization);
                if (baseline && (row.status == Present || row.status == Unset)) {
                    const auto previous = std::ranges::find(baseline->keys, row.key, &AI::AiInspectionBlackboardRow::key);
                    if (previous != baseline->keys.end() && (previous->status != row.status || previous->value != row.value))
                        value = std::format("{} → {}", RowText(*previous, localization), value);
                }
                const auto &shape =
                    BlackboardText.Text(localization,
                                        row.cardinality == AI::BlackboardValueCardinality::Collection ? "collection" : "single");
                Ui::WrappedText(ImGui::GetContentRegionAvail().x, std::format("{} · {} · {} · {}", key, type, shape, value), Theme::Muted(),
                                context.fonts);
            }
        }

        /** @brief Uses localized labels for the directly owned task lifecycle states. */
        std::string_view TaskState(const AI::AiTaskState state) {
            using enum AI::AiTaskState;
            switch (state) {
                case Idle:
                    return "ai_inspection_task_idle";
                case Running:
                    return "ai_inspection_task_running";
                case Succeeded:
                    return "ai_inspection_task_succeeded";
                case Failed:
                    return "ai_inspection_task_failed";
                case Cancelled:
                    return "ai_inspection_task_cancelled";
            }
            return "ai_inspection_unavailable";
        }

        /** @brief Records a localized control action for the current agent generation. */
        void DebugButton(const char *key, const EditorPlayDecisionDebugState &state, const EditorPlayDecisionDebugAction action,
                         DecisionDebugRequest &command, const GameInspectionDrawContext &context,
                         const std::optional<EditorPlayDecisionBreakpoint> breakpoint = std::nullopt) {
            const auto &label = kGameTextScope.Text(context.localization, key);
            const ScopedAgentIdentity identity{state.agent};
            const bool enabled = action != EditorPlayDecisionDebugAction::Step || !state.stepPending;
            const bool activated = Ui::Button({.label = label.c_str(),
                                               .variant = Ui::ButtonVariant::Secondary,
                                               .enabled = enabled,
                                               .font = context.fonts.sans,
                                               .componentSize = Ui::ComponentSize::Small});
            if (activated && command.canRequestAction && !command.action)
                command.action = EditorPlayDecisionDebugCommand{state.agent, action, breakpoint};
        }

        /** @brief Draws only the commands available for the approved current view. */
        void DrawDecisionDebug(const EditorPlayDecisionDebugState &state, DecisionDebugRequest &command,
                               const GameInspectionDrawContext &context) {
            using enum EditorPlayDecisionDebugAction;
            if (state.paused) {
                DebugButton("ai_debug_resume", state, Resume, command, context);
                DebugButton("ai_debug_step", state, Step, command, context);
                if (state.stepPending)
                    Ui::WrappedText(ImGui::GetContentRegionAvail().x, kGameTextScope.Text(context.localization, "ai_debug_step_pending"),
                                    Theme::Muted(), context.fonts);
            } else
                DebugButton("ai_debug_pause", state, Pause, command, context);
            if (state.breakpoint)
                DebugButton("ai_debug_clear_breakpoint", state, ClearBreakpoint, command, context);
        }

        /** @brief Draws an explicit cook reload for the exact displayed Plan and shows only related outcomes. */
        bool DrawDecisionReload(const EditorPlayDecisionReloadRequest &request, const EditorPlayDecisionReloadOutcome *outcome,
                                const bool canRequestAction, const GameInspectionDrawContext &context) {
            using enum EditorPlayDecisionReloadState;
            if (outcome && !outcome->request.SameTarget(request))
                outcome = nullptr;
            const auto text = [&](const char *key) -> const std::string & {
                return kGameTextScope.Text(context.localization, key);
            };
            const ScopedAgentIdentity identity{request.agent};
            const auto controller = request.controller.Value();
            const auto &artifact = request.artifact.Bytes();
            auto actionId = ImHashData(&controller, sizeof(controller), ImGui::GetID("##CookedDecisionReload"));
            actionId = ImHashData(artifact.data(), artifact.size(), actionId);
            const auto &tokens = Theme::GetActiveTokens();
            const auto &metrics = DesignSystem::MetricsFor(tokens, Ui::ComponentSize::Small);
            const float available = std::max(1.0F, ImGui::GetContentRegionAvail().x);
            const auto layout = [&] {
                const Theme::ScopedTextStyle textStyle{context.fonts.sans, metrics.fontSize, Theme::FontPx::Sans};
                return Ui::MeasureWrappedButtonLabel(text("ai_reload_plan"), "ai_reload_plan", available, metrics);
            }();
            ImGui::PushOverrideID(ImHashData(request.currentPlan.bytes.data(), request.currentPlan.bytes.size(), actionId));
            const bool activated = Ui::Button({.label = layout.label.c_str(),
                                               .size = {layout.width / tokens.sizes.uiScale, layout.height / tokens.sizes.uiScale},
                                               .variant = Ui::ButtonVariant::Secondary,
                                               .enabled = canRequestAction && (!outcome || outcome->state != Queued),
                                               .font = context.fonts.sans,
                                               .componentSize = Ui::ComponentSize::Small});
            ImGui::PopID();
            if (outcome) {
                constexpr std::array keys{"ai_reload_queued", "ai_reload_applied", "ai_reload_current", "ai_reload_rejected"};
                const auto &status = text(keys[static_cast<std::size_t>(outcome->state)]);
                const auto color = outcome->state == Rejected ? Theme::Warn() : Theme::Muted();
                const auto width = ImGui::GetContentRegionAvail().x;
                if (outcome->error)
                    Ui::WrappedText(width, std::format("{} ({})", status, outcome->error->Value()), color, context.fonts);
                else
                    Ui::WrappedText(width, status, color, context.fonts);
            }
            return activated;
        }

        /** @brief Whether this observation contributes a displayed node, state or committed transition. */
        bool IsTraceNodeRow(const AI::DecisionStepRecord &record, bool debugging) {
            using enum AI::DecisionStepRecordKind;
            return record.kind == StateMachineStep || record.kind == StateMachineTransition ||
                   (record.kind == BehaviorNode && (debugging || record.state == AI::AiTaskState::Running));
        }

        struct TraceRow final {
            bool showOccurrence{};
            bool repeatedVisit{};
        };

        /** @brief Distinguishes nested calls while keeping one breakpoint control per address across repeated visits. */
        auto TraceRows(std::span<const AI::DecisionStepRecord> records, bool debugging) {
            constexpr auto Maximum = AI::DecisionStepTrace::MaximumRecords;
            std::array<std::size_t, Maximum> indices;
            std::array<TraceRow, Maximum> rows{};
            std::size_t count{};
            for (std::size_t index = 0; index < records.size(); ++index) {
                if (IsTraceNodeRow(records[index], debugging))
                    indices[count++] = index;
            }
            if (count < 2)
                return rows;
            const auto address = [records](std::size_t index) {
                const auto &record = records[index];
                return std::tuple{record.occurrence.graph, record.node, record.kind};
            };
            const auto occurrence = [records](std::size_t index) {
                return records[index].occurrence.occurrence;
            };
            auto visible = std::span{indices}.first(count);
            std::ranges::sort(visible, {}, [&](std::size_t index) {
                return std::tuple{address(index), occurrence(index), index};
            });
            for (auto group = visible.begin(); group != visible.end();) {
                const auto key = address(*group);
                const auto end = std::find_if(group + 1, visible.end(), [&](std::size_t index) {
                    return address(index) != key;
                });
                const bool distinct = occurrence(*group) != occurrence(*(end - 1));
                for (auto entry = group; entry != end; ++entry) {
                    const bool visited = entry != group && occurrence(*(entry - 1)) == occurrence(*entry);
                    rows[*entry] = {distinct, visited};
                }
                group = end;
            }
            return rows;
        }

        /** @brief Formats a normalized consideration or option total from the published trace. */
        std::string UtilityScoreText(const AI::DecisionStepRecord &record, const ILocalizationService &localization) {
            const auto text = [&](const std::string_view key) -> const std::string & {
                return kGameTextScope.Text(localization, key);
            };
            const auto label = record.key.IsValid() ? std::format("{} {}", text("ai_inspection_utility_consideration"), record.key.Value())
                                                    : text("ai_inspection_utility_total");
            const auto score = record.utilityScore ? std::format("{:.3f}", *record.utilityScore) : text("ai_inspection_unavailable");
            return std::format("{} {} · {} {} · {} {}", text("ai_problem_graph"), record.occurrence.graph.Value(), text("ai_problem_node"),
                               record.node.Value(), label, score);
        }

        /** @brief Draws redacted node, transition and score evidence from one bounded observation. */
        void DrawDecisionTrace(const AI::DecisionStepTrace &trace, const GameInspectionDrawContext &context,
                               const EditorPlayDecisionDebugState *debug = nullptr, DecisionDebugRequest *command = nullptr) {
            const auto text = [&](const std::string_view key) -> const std::string & {
                return kGameTextScope.Text(context.localization, key);
            };
            const auto line = [&](const std::string &value, const ImVec4 color) {
                Ui::WrappedText(ImGui::GetContentRegionAvail().x, value, color, context.fonts);
            };
            line(std::format("{} · {} {}", text("ai_inspection_trace"), text("ai_problem_tick"), trace.Header().tick), Theme::Muted());
            const auto &plan = trace.Header().planDigest;
            const auto planId = ImHashData(plan.bytes.data(), plan.bytes.size(), ImGui::GetID("##DecisionBreakpoint"));
            const auto records = trace.Records();
            const auto rows = TraceRows(records, debug != nullptr);
            for (std::size_t index = 0; index < records.size(); ++index) {
                const auto &record = records[index];
                using enum AI::DecisionStepRecordKind;
                if (record.kind == UtilityScore) {
                    line(UtilityScoreText(record, context.localization), Theme::Muted());
                } else if (IsTraceNodeRow(record, debug != nullptr)) {
                    const EditorPlayDecisionBreakpoint target{record.occurrence.graph, record.node, record.occurrence.occurrence, plan};
                    const bool armed = debug && debug->breakpoint == target;
                    const auto &graph = text("ai_problem_graph");
                    const bool transition = record.kind == StateMachineTransition;
                    const auto &node = text(transition ? "ai_inspection_transition" : "ai_problem_node");
                    const auto state = transition ? std::to_string(record.transitionCount) : text(TaskState(record.state));
                    const auto rowLabel =
                        rows[index].showOccurrence
                            ? std::format("{} {} · {} {} · {} {} · {}", graph, target.graph.Value(), node, target.node.Value(),
                                          text("ai_inspection_occurrence"), target.occurrence, state)
                            : std::format("{} {} · {} {} · {}", graph, target.graph.Value(), node, target.node.Value(), state);
                    line(rowLabel, armed ? Theme::Warn() : Theme::Muted());
                    if (debug && command && !armed && !rows[index].repeatedVisit && target.node.IsValid()) {
                        const std::array<std::uint64_t, 3> address{target.graph.Value(), target.node.Value(), target.occurrence};
                        ImGui::PushOverrideID(ImHashData(address.data(), sizeof(address), planId));
                        DebugButton("ai_debug_set_breakpoint", *debug, EditorPlayDecisionDebugAction::SetBreakpoint, *command, context,
                                    target);
                        ImGui::PopID();
                    }
                }
            }
            if (trace.DroppedRecords() != 0)
                line(std::format("{} {}", text("ai_inspection_trace_overflow"), trace.DroppedRecords()), Theme::Warn());
        }

        /** @brief Names the admitted best-effort timing contracts that need a distinction beyond scheduler mode. */
        const char *PlayTimingLabel(EditorPlayDecisionTiming timing) noexcept {
            using enum EditorPlayDecisionTiming;
            switch (timing) {
                case ExternalFeedback:
                    return "ai_policy_timing_feedback";
                case ReactivePerception:
                    return "ai_policy_timing_reactive";
                case AdaptiveQueries:
                    return "ai_policy_timing_queries";
                case SimulationRelevance:
                    return "ai_policy_timing_relevance";
                case Deterministic:
                    return nullptr;
            }
            return nullptr;
        }

        /** @brief Shows the active Scene budgets and development permissions. */
        void DrawAiPolicyRows(const EditorPlayAiPolicy &policy, const GameInspectionDrawContext &context) {
            const auto text = [&](const std::string_view key) -> const std::string & {
                return kGameTextScope.Text(context.localization, key);
            };
            const auto line = [&](const std::string &value) {
                Ui::WrappedText(ImGui::GetContentRegionAvail().x, value, Theme::Muted(), context.fonts);
            };
            switch (policy.debugAccess) {
                case EditorPlayDecisionDebugAccess::ReadOnly:
                    line(text("ai_policy_debug_read_only"));
                    break;
                case EditorPlayDecisionDebugAccess::DeniedByProject:
                    line(text("ai_policy_debug_denied"));
                    break;
                case EditorPlayDecisionDebugAccess::ControlsGranted:
                    line(text("ai_policy_debug_granted"));
                    break;
            }
            switch (policy.queryInspectionAccess) {
                case EditorPlayQueryInspectionAccess::NoLiveSource:
                    line(text("ai_policy_eqs_unavailable"));
                    break;
                case EditorPlayQueryInspectionAccess::DeniedByProject:
                    line(text("ai_policy_eqs_denied"));
                    break;
                case EditorPlayQueryInspectionAccess::AllowedByProject:
                    line(text("ai_policy_eqs_allowed"));
                    break;
            }
            const auto &scheduler = policy.scheduler;
            const auto mode = scheduler.mode == AI::AiSchedulingMode::BestEffort ? "ai_policy_best_effort" : "ai_policy_deterministic";
            line(std::format("{} · {} {} · {} {}", text(mode), text("ai_policy_evaluations"), scheduler.evaluationsPerTick,
                             text("ai_policy_decision_work"), scheduler.workUnitsPerTick));
            if (const auto *timing = policy.decisionTiming ? PlayTimingLabel(*policy.decisionTiming) : nullptr)
                line(std::format("{} · {}", text("ai_policy_decision_timing"), text(timing)));
            line(std::format("{} {}", text("ai_policy_agent_capacity"), scheduler.maximumAgents));
            line(std::format("{} {}", text("ai_policy_commands"), scheduler.commandsPerTick));
            line(std::format("{} {}", text("ai_policy_worker_submissions"), scheduler.workerSubmissionsPerTick));
            line(std::format("{} {}", text("ai_policy_pending_workers"), scheduler.pendingWorkers));
            line(std::format("{} {}", text("ai_policy_starvation_ticks"), scheduler.starvationTicks));
            if (const auto &profile = scheduler.simulationProfile)
                line(std::format("{} {}/{}/{} · {} {}/{}", text("ai_policy_distance_bands"), profile->fullDistanceMillimeters,
                                 profile->reducedDistanceMillimeters, profile->suspensionDistanceMillimeters, text("ai_policy_cadence"),
                                 profile->reducedIntervalTicks, profile->demotionDelayTicks));
            const auto sceneWork = policy.scenePerceptionWork ? std::to_string(*policy.scenePerceptionWork) : "—";
            line(std::format("{} {}/{} · {} {}", text("ai_policy_perception_work"), sceneWork, policy.perceptionLimit,
                             text("ai_policy_query_work"), policy.queryLimit));
            if (const auto &cache = policy.queryCache)
                line(std::format("{} {}/{}/{}", text("ai_policy_query_cache"), cache->maximumEntries, cache->maximumBytes,
                                 cache->lifetimeTicks));
        }

        /** @brief Displays the actual provider contract and availability copied at the selected tick. */
        void DrawSenseProvider(const AI::AiInspectionSenseProvider &provider, const GameInspectionDrawContext &context) {
            using enum AI::PerceptionCapability;
            constexpr std::array labels{
                std::pair{SpatialCandidateQuery, "ai_inspection_capability_spatial"},
                std::pair{PhysicsLineOfSight, "ai_inspection_capability_sight"},
                std::pair{AcousticOcclusion, "ai_inspection_capability_acoustic"},
                std::pair{PhysicsContact, "ai_inspection_capability_contact"},
                std::pair{TeamRelay, "ai_inspection_capability_relay"},
                std::pair{ScriptExecution, "ai_inspection_capability_script"},
            };
            static_assert(labels.size() == static_cast<std::size_t>(Count));
            const auto text = [&](const std::string_view key) -> const std::string & {
                return kGameTextScope.Text(context.localization, key);
            };
            auto line = std::format("{} {} · {} {} · {}", text("ai_inspection_perception"), provider.sense.Value(),
                                    text("ai_inspection_provider"), provider.origin.provider.Value(),
                                    text(provider.available ? "ai_inspection_provider_available" : "ai_inspection_provider_unavailable"));
            for (const auto &[capability, label] : labels) {
                if (provider.requiredCapabilities.Contains(AI::PerceptionCapabilitySet::Of(capability)))
                    line.append(" · ").append(text(label));
            }
            Ui::WrappedText(ImGui::GetContentRegionAvail().x, line, provider.available ? Theme::Muted() : Theme::Warn(), context.fonts);
        }

        /** @brief Shows copied lifecycle and memory metadata without reading live runtime state. */
        void DrawObservations(const EditorPlayAgentInspection &entry, const GameInspectionDrawContext &context) {
            const auto &snapshot = *entry.snapshot;
            const auto text = [&](const std::string_view key) -> const std::string & {
                return kGameTextScope.Text(context.localization, key);
            };
            const auto line = [&](std::string value, const ImVec4 color) {
                Ui::WrappedText(ImGui::GetContentRegionAvail().x, value, color, context.fonts);
            };
            if (const auto &task = snapshot.task) {
                line(std::format("{} {} · {}", text("ai_inspection_task"), task->definition.Value(), text(TaskState(task->state))),
                     Theme::Muted());
                if (task->failure)
                    line(std::format("{} · {}", text("ai_inspection_task_failed"), task->failure->code.Value()), Theme::Warn());
            }
            for (const auto &task : snapshot.decisionTasks)
                line(std::format("{} {} · {} {} · {} {} · {}", text("ai_inspection_task"), task.task.Value(), text("ai_problem_graph"),
                                 task.occurrence.graph.Value(), text("ai_problem_node"), task.node.Value(),
                                 text("ai_inspection_task_running")),
                     Theme::Muted());
            if (snapshot.omittedDecisionTasks != 0)
                line(std::format("{} {}", text("ai_inspection_omitted_tasks"), snapshot.omittedDecisionTasks), Theme::Warn());
            if (snapshot.decisionFailure)
                line(std::format("{} · {}", text("ai_problem"), snapshot.decisionFailure->code.Value()), Theme::Warn());
            if (snapshot.perceptionFailure)
                line(std::format("{} · {}", text("ai_inspection_perception"), snapshot.perceptionFailure->code.Value()), Theme::Warn());
            if (snapshot.perceptionProjectionDrops != 0)
                line(std::format("{} {}", text("ai_inspection_perception_drops"), snapshot.perceptionProjectionDrops), Theme::Warn());
            if (snapshot.perceptionEventDrops != 0)
                line(std::format("{} {}", text("ai_inspection_perception_event_drops"), snapshot.perceptionEventDrops), Theme::Warn());
            for (const auto &provider : snapshot.senseProviders)
                DrawSenseProvider(provider, context);
            if (const auto &navigation = entry.navigation)
                line(std::format("{} · {} {} · {} {} · {}", text("ai_inspection_navigation"), text("ai_inspection_profile"),
                                 navigation->profile, text("ai_inspection_navigation_filter"), navigation->filter,
                                 text(navigation->enabled ? "ai_inspection_navigation_enabled" : "ai_inspection_navigation_disabled")),
                     Theme::Muted());
            for (const auto &memory : snapshot.stimuli)
                line(std::format("{} {} · {} {} · {} · {} {:.2f}", text("ai_inspection_perception"), memory.key.sense.Value(),
                                 text("ai_inspection_stimulus"), memory.key.stimulus.Value(),
                                 text(memory.sensed ? "ai_inspection_currently_sensed" : "ai_inspection_remembered"),
                                 text("ai_inspection_age"), memory.ageSeconds),
                     Theme::Muted());
        }

        /** @brief Chooses an earlier retained snapshot and updates the comparison tick. */
        const EditorPlayAgentInspection *ChooseComparison(const std::span<const EditorPlayAgentInspection> candidates,
                                                          AI::AgentHandle agent, std::uint64_t &comparisonTick,
                                                          const GameInspectionDrawContext &context) {
            if (candidates.empty()) {
                comparisonTick = 0;
                return nullptr;
            }
            const auto text = [&](std::string_view key) -> const std::string & {
                return kGameTextScope.Text(context.localization, key);
            };
            const auto baseline = std::ranges::find(candidates, comparisonTick, &EditorPlayAgentInspection::tick);
            int selected = baseline == candidates.end() ? 0 : static_cast<int>(baseline - candidates.begin()) + 1;
            std::vector<std::string> labels;
            labels.reserve(candidates.size() + 1);
            labels.push_back(text("ai_inspection_no_comparison"));
            for (const auto &entry : candidates)
                labels.push_back(std::format("{} {}", text("ai_problem_tick"), entry.tick));
            const auto revisionLabel = [&](const int index) {
                return labels[static_cast<std::size_t>(index)].c_str();
            };
            const auto revisionIdentity = [&](int index) {
                return index == 0 ? std::string{"none"} : std::to_string(candidates[static_cast<std::size_t>(index - 1)].tick);
            };
            const ScopedAgentIdentity identity{agent};
            static_cast<void>(Ui::DrawComboPropRow(text("ai_inspection_compare").c_str(), "##AgentBaseline", selected,
                                                   static_cast<int>(labels.size()), Ui::ComboItemSource{.label = revisionLabel},
                                                   context.fonts, revisionIdentity));
            const auto *entry = selected != 0 ? &candidates[static_cast<std::size_t>(selected - 1)] : nullptr;
            comparisonTick = entry ? entry->tick : 0;
            return entry;
        }
    }  // namespace

    /** @copydoc DrawGameDecisionProblem */
    GameDecisionProblemAction DrawGameDecisionProblem(const GameDecisionProblemView &view, const bool canRequestAction,
                                                      const GameInspectionDrawContext &context) {
        const auto &problem = view.problem;
        const auto text = [&](const std::string_view key) -> const std::string & {
            return kGameTextScope.Text(context.localization, key);
        };
        const auto &fonts = context.fonts;
        const auto color = problem.error.severity >= ErrorSeverity::Error ? Theme::Err() : Theme::Warn();
        const auto &phase = text(DecisionProblemPhaseText(problem.phase));
        Ui::WrappedText(ImGui::GetContentRegionAvail().x,
                        std::format("{} · {} · {} {} · {} · {}", text("ai_problem"), phase, text("ai_problem_tick"), problem.tick,
                                    problem.error.code.Value(), problem.error.message),
                        color, fonts);
        GameDecisionProblemAction action = GameDecisionProblemAction::None;
        if (problem.graph.IsValid() && problem.node.IsValid()) {
            Ui::WrappedText(ImGui::GetContentRegionAvail().x,
                            std::format("{} {} · {} {}", text("ai_problem_graph"), problem.graph.Value(), text("ai_problem_node"),
                                        problem.node.Value()),
                            Theme::Muted(), fonts);
            if (Ui::Button({.label = text("ai_problem_open_graph").c_str(),
                            .variant = Ui::ButtonVariant::Secondary,
                            .font = fonts.sans,
                            .componentSize = Ui::ComponentSize::Small}) &&
                canRequestAction)
                action = GameDecisionProblemAction::OpenGraph;
        }
        if (view.graphUnavailable)
            Ui::WrappedText(ImGui::GetContentRegionAvail().x, text("ai_problem_graph_unavailable"), Theme::Muted(), fonts);
        if (!problem.entity || !view.objectAvailable) {
            Ui::WrappedText(ImGui::GetContentRegionAvail().x, text("ai_problem_object_unavailable"), Theme::Muted(), fonts);
            return action;
        }
        if (Ui::Button({.label = text("ai_problem_select_object").c_str(),
                        .variant = Ui::ButtonVariant::Secondary,
                        .font = fonts.sans,
                        .componentSize = Ui::ComponentSize::Small}) &&
            canRequestAction && action == GameDecisionProblemAction::None)
            action = GameDecisionProblemAction::SelectObject;
        return action;
    }

    /** @copydoc DrawGameAiPolicy */
    void DrawGameAiPolicy(const EditorPlayAiPolicy &policy, const GameInspectionDrawContext &context) {
        const auto title = std::format("{}###PlayAiPolicy", kGameTextScope.Text(context.localization, "ai_policy_title"));
        if (!ImGui::CollapsingHeader(title.c_str()))
            return;
        constexpr float maximumHeightFraction = 0.4F;
        const auto maximumHeight = std::max(1.0F, ImGui::GetContentRegionAvail().y * maximumHeightFraction);
        ImGui::SetNextWindowSizeConstraints({0.0F, 0.0F}, {std::numeric_limits<float>::max(), maximumHeight});
        const Ui::ScopedContentRegion values({.id = "##PlayAiPolicyValues", .autoHeight = true});
        if (values.IsVisible())
            DrawAiPolicyRows(policy, context);
    }

    /** @copydoc GameAgentInspection::Draw */
    GameAgentInspectionResult GameAgentInspection::Draw(const std::span<const EditorPlayAgentInspection> history,
                                                        const EditorPlayDecisionDebugState *debug, const bool canRequestAction,
                                                        const GameInspectionDrawContext &context, const GameDecisionReloadView reload) {
        if (history.empty() || !history.back().snapshot) {
            inspectedAgent_ = {};
            comparisonTick_ = 0;
            inspectionFilter_.clear();
            inspectionOpen_ = false;
            return {};
        }
        if (inspectedAgent_ != history.back().agent) {
            inspectedAgent_ = history.back().agent;
            comparisonTick_ = 0;
            inspectionFilter_.clear();
        }
        const auto text = [&](const std::string_view key) -> const std::string & {
            return kGameTextScope.Text(context.localization, key);
        };
        const auto &fonts = context.fonts;
        if (Ui::Button({.label = text("ai_inspection_title").c_str(),
                        .variant = Ui::ButtonVariant::Secondary,
                        .font = fonts.sans,
                        .componentSize = Ui::ComponentSize::Small}))
            inspectionOpen_ = !inspectionOpen_;
        if (!inspectionOpen_)
            return {};

        const auto &latest = *history.back().snapshot;
        const auto availableHeight = ImGui::GetContentRegionAvail().y;
        if (availableHeight <= 1.0F)
            return {};
        GameAgentInspectionResult result;
        if (ImGui::BeginChild("##AgentInspection", {0, availableHeight * 0.45F}, ImGuiChildFlags_None, ImGuiWindowFlags_NoSavedSettings)) {
            result.visibleAgent = history.back().agent;
            if (debug && debug->agent != *result.visibleAgent)
                debug = nullptr;
            DecisionDebugRequest command{.canRequestAction = canRequestAction};
            if (debug)
                DrawDecisionDebug(*debug, command, context);
            if (reload.request && reload.request->owner == history.back().owner && reload.request->agent == *result.visibleAgent &&
                DrawDecisionReload(*reload.request, reload.outcome, canRequestAction && !command.action, context)) {
                result.reload = *reload.request;
                command.canRequestAction = false;
            }
            const auto *comparison = ChooseComparison(history.first(history.size() - 1), history.back().agent, comparisonTick_, context);
            static_cast<void>(
                Ui::InputTextControl("##AgentKeyFilter", inspectionFilter_, 65, fonts, {.hint = text("ai_inspection_filter").c_str()}));
            Ui::WrappedText(ImGui::GetContentRegionAvail().x,
                            std::format("{} {} · {} {}", text("ai_problem_tick"), latest.decisionTick, text("ai_inspection_revision"),
                                        latest.blackboardRevision),
                            Theme::Muted(), fonts);
            const AI::AiAgentInspectionSnapshot *other = nullptr;
            if (comparison) {
                const auto &entry = comparison->snapshot;
                if (entry && entry->blackboard == latest.blackboard)
                    other = entry.get();
                else
                    Ui::WrappedText(ImGui::GetContentRegionAvail().x, text("ai_inspection_incompatible"), Theme::Warn(), fonts);
            }
            DrawBlackboard(latest, other, inspectionFilter_, context);
            DrawObservations(history.back(), context);
            const auto &latestTrace = debug ? debug->trace : history.back().decisionTrace;
            if (latestTrace)
                DrawDecisionTrace(*latestTrace, context, debug, &command);
            if (comparison && comparison->decisionTrace && comparison->decisionTrace != latestTrace)
                DrawDecisionTrace(*comparison->decisionTrace, context);
            result.action = std::move(command.action);
        }
        ImGui::EndChild();
        return result;
    }
}  // namespace Horo::Editor
