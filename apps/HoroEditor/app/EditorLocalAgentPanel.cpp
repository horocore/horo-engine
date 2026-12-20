#include "EditorLocalAgentPanel.h"

#include "AgentBackgroundTurn.h"
#include "AgentLocalSceneTurn.h"
#include "AgentTurn.h"
#include "AgentTurnMcp.h"
#include "EditorCloudModelProfile.h"
#include "EditorCommandMcpSession.h"
#include "EditorInspectionMcpTools.h"
#include "EditorLocalAgentContext.h"
#include "EditorLocalAgentHistory.h"
#include "EditorLocalAgentPatch.h"
#include "EditorLocalAgentPatchCheckpoint.h"
#include "ImmersiveAuthoringContext.h"
#include "ReferenceModelEndpoint.h"
#if defined(HORO_EDITOR_MAC_MICROPHONE_PERMISSION) && defined(HORO_HAS_OPENXR_VULKAN_HOST)
#include "EditorImmersiveListening.h"
#include "Horo/Editor/EditorSettingsService.h"
#endif
#include "Horo/Agent/ReferenceModelProviders.h"
#include "Horo/Application/GameplayBuildService.h"
#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/IWorkspacePanel.h"
#include "Horo/Editor/WorkspaceMcpControls.h"
#include "Horo/Editor/WorkspacePanelContext.h"
#include "Horo/Editor/WorkspacePanelRegistry.h"
#include "Horo/Platform/SecureRandom.h"
#include "Horo/Runtime/Input.h"
#include "Horo/Security/CredentialStore.h"
#include "Horo/XR/XRTrackingSnapshot.h"
#include "editor/language/ClangdProvider.h"
#include "editor/language/HoroScriptSyntax.h"
#include "editor/source_editor/SourceSyntax.h"
#include "editor/widgets/controls/EditorUiLabelWrap.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <format>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <span>
#include <stop_token>
#include <utility>
#include <variant>
#include <vector>

namespace Horo::Editor {
    namespace {
        using namespace Agent;

        struct ContextReview final {
            Result<EditorLocalAgentContext> outcome;
            const char *unavailable;
        };

        /** @brief Completion of a serialized user-profile operation. */
        struct CloudProfileReply final {
            Result<std::optional<EditorCloudModelProfile>> outcome;
            const char *status;
        };

        /** @brief Keeps a planner result separate from chat and source proposal routing. */
        struct EditPlanReply final {
            std::uint64_t turn;
            ImmersivePlanReview review;
        };

        using Reply = std::variant<ProviderDiscovery, AgentTurnResult, ContextReview, CloudProfileReply, EditPlanReply>;
        using BackgroundTurn = AgentBackgroundTurn<Reply>;
        using PatchLoad = Result<std::optional<EditorLocalAgentPatchReview>>;
        using SceneReviewClock = std::chrono::steady_clock;
        using ModelRoute = std::pair<bool, std::string>;

        /** @brief Match review and dispatch to the same provider endpoint during a retry delay. */
        ModelRoute RetryRoute(const bool cloud, std::string_view endpoint) {
            if (endpoint.ends_with('/'))
                endpoint.remove_suffix(1);
            return {cloud, std::string{endpoint}};
        }

        constexpr AgentTurnLimits XrEditPlanLimits{.maximumRounds = 1, .maximumToolCalls = 1};

        /** @brief The exact disclosed destination and payload retained until a local decision. */
        struct CloudTurnReview final {
            ModelProviderConfig config;
            std::optional<ModelRequest> request;
        };

        /** @brief One preview tied to the exact project attachment and disclosed count. */
        struct SceneQueryReview final {
            AgentSceneCountSnapshot scene;
            std::uint64_t projectGeneration;
            SceneReviewClock::time_point expires;
            SceneReviewClock::time_point retryAt;
        };

        /** @brief Frozen local payload and authority displayed before admitting a planning turn. */
        struct EditPlanOffer final {
            EditorImmersiveEditSource xr;
            WorkspaceMcpSessionKey session;
            AgentSceneSelectionSnapshot scene;
            EditorLocalAgentContext consent;
            std::string endpoint;
            ModelRequest request;
            std::shared_ptr<const McpPlanCatalog> disclosure;
            SceneReviewClock::time_point retryAt;
            bool showSchema{};
        };

        /** @brief Owner-lane review lifetime retained through the separate viewport approval. */
        struct EditPlanState final {
            std::uint64_t turn;
            EditorImmersiveEditSource xr;
            ImmersivePlanningContext context;
            CancellationSource approval;
            std::shared_ptr<EditorLocalAgentContext> consent; /**< Retains exact project policy until viewport approval retires. */
            std::shared_ptr<ImmersivePlanProgress> progress;  /**< Shared only with the worker for this exact plan. */
            std::optional<ImmersivePlanReview> review;
            std::optional<EditorScenePlanImpact> impact;
            std::optional<SceneReviewClock::time_point> dispatchedAt;
            std::optional<AgentPlanTiming> stagedTiming;
            std::optional<std::chrono::milliseconds> previewPreparation;
            bool staged{};
            std::string operandLine;
        };

        /** @brief Inert diagnostics for a withdrawn plan superseded within its original Scene opening. */
        struct EditPlanRevisionConflict final {
            std::uint64_t baseRevision;
            std::uint64_t currentRevision;
        };

        struct PatchPreview final {
            std::uint64_t turn;
            Result<EditorLocalAgentPatchReview> review;
        };

        /** @brief One read-only result for an exact immutable proposal plan and file. */
        struct PatchDiagnostics final {
            std::weak_ptr<const Proposals::WorkspaceEditPlan> plan;
            std::size_t file{};
            Result<Language::LanguageDiagnostics> diagnostics;
        };

        using PatchWorker = AgentBackgroundTurn<std::variant<Result<void>, PatchLoad, PatchPreview, PatchDiagnostics>>;

        /** @brief Resolves the localized operation label from the admitted file kind. */
        const char *PatchFileLabel(const EditorPatchFileKind kind) {
            constexpr std::array keys{"patch_file_create", "patch_file_edit", "patch_file_delete", "patch_file_rename"};
            return keys[static_cast<std::size_t>(kind)];
        }

        /** @brief Gives each planner conflict its owning user-facing status. */
        const char *PatchConflictLabel(const Proposals::PlanConflictReason reason) {
            constexpr auto unavailable = "patch_file_source_unavailable";
            constexpr std::array keys{unavailable,
                                      unavailable,
                                      unavailable,
                                      unavailable,
                                      "source_patch_stale",
                                      "patch_file_disk_changed",
                                      "patch_file_destination_occupied",
                                      "patch_file_overlap",
                                      "patch_file_dirty_delete",
                                      "patch_file_case_only_rename",
                                      "patch_file_parent_missing",
                                      "patch_file_redirect",
                                      "patch_file_destination_alias",
                                      "patch_file_destination_unavailable"};
            const auto index = static_cast<std::size_t>(reason);
            return index < keys.size() ? keys[index] : unavailable;
        }

        /** @brief Projects a planned conflict or retired source lease from the existing review evidence. */
        const char *PatchReviewConflict(const std::variant<Proposals::FilePreview, Proposals::PlanConflict> &entry) {
            if (const auto *conflict = std::get_if<Proposals::PlanConflict>(&entry))
                return PatchConflictLabel(conflict->reason);
            const auto &source = std::get<Proposals::FilePreview>(entry).before;
            return source.Revision() && !source.IsCurrent() ? "source_patch_stale" : nullptr;
        }

        /** @brief Resolves a canonical review state through the editor catalog. */
        const char *PatchDecisionLabel(const Proposals::ReviewState state) {
            constexpr std::array labels{"patch_file_pending", "patch_file_accepted", "patch_file_rejected", "patch_file_mixed"};
            return labels[static_cast<std::size_t>(state)];
        }

        enum class SceneQueryPhase {
            Idle,
            Running,
            Succeeded,
            Denied,
            Cancelled,
            TimedOut,
            Failed
        };

        /** @brief One worker publishes a receipt at most once. The editor reads the immutable value after acquire. */
        struct SceneQueryProgress final {
            void Publish(const LocalSceneAuditReference receipt) noexcept {
                audit = {{receipt.principal, receipt.session, receipt.generation}, receipt.operation};
                ready.store(true, std::memory_order_release);
            }

            [[nodiscard]] std::optional<WorkspaceMcpAuditReference> ReadAudit() const noexcept {
                if (!ready.load(std::memory_order_acquire))
                    return std::nullopt;
                return audit;
            }

            std::atomic<SceneQueryPhase> phase{SceneQueryPhase::Idle};

        private:
            WorkspaceMcpAuditReference audit;
            std::atomic_bool ready{};
        };

        /** @brief Projects only the settled tool status, with no provider content or MCP result bytes. */
        SceneQueryPhase ScenePhase(const AgentToolActivity &activity) {
            if (!activity.outcome)
                return SceneQueryPhase::Running;
            switch (*activity.outcome) {
                case AgentTurnStatus::Completed:
                    return SceneQueryPhase::Succeeded;
                case AgentTurnStatus::ToolDenied:
                    return SceneQueryPhase::Denied;
                case AgentTurnStatus::Cancelled:
                    return SceneQueryPhase::Cancelled;
                case AgentTurnStatus::TimedOut:
                    return SceneQueryPhase::TimedOut;
                default:
                    return SceneQueryPhase::Failed;
            }
        }

        /** @brief Resolves host-authored tool copy for the latest observed phase. */
        const char *ScenePhaseKey(const SceneQueryPhase phase) {
            using enum SceneQueryPhase;
            switch (phase) {
                case Idle:
                    return nullptr;
                case Running:
                    return "scene_query_running";
                case Succeeded:
                    return "scene_query_succeeded";
                case Denied:
                    return "scene_query_denied";
                case Cancelled:
                    return "scene_query_cancelled";
                case TimedOut:
                    return "scene_query_timeout";
                case Failed:
                    return "scene_query_failed";
            }
            return nullptr;
        }

        /** @brief Admits a complete bounded clipboard string after an explicit user action. */
        std::string_view CaptureClipboardText() {
            const auto *clipboard = ImGui::GetClipboardText();
            if (!clipboard)
                return {};
            constexpr auto Maximum = Security::AgentPolicyLimits{}.maximumItemBytes;
            std::size_t size{};
            while (size <= Maximum && clipboard[size] != '\0')
                ++size;
            return size <= Maximum ? std::string_view{clipboard, size} : std::string_view{};
        }

        /** @brief Runs one user-initiated discovery or inference on an isolated worker. */
        Reply RunLocalOperation(std::string endpoint, std::optional<ModelRequest> request, std::optional<std::size_t> sceneCount,
                                std::optional<EditorLocalAgentContext> source, std::uint64_t turn,
                                const std::shared_ptr<AgentHistoryLiveDraft> &draft, const std::shared_ptr<SceneQueryProgress> &sceneQuery,
                                std::stop_token stop) {
            ModelProviderConfig config{.endpoint = std::move(endpoint)};
            if (request && sceneCount.has_value())
                return RunApprovedLocalSceneTurn(std::move(config), std::move(*request), turn, *sceneCount,
                                                 Platform::CreateNativeSecureRandomSource(), stop,
                                                 [&sceneQuery](const AgentToolActivity activity) {
                    sceneQuery->phase.store(ScenePhase(activity), std::memory_order_relaxed);
                }, [&sceneQuery](const LocalSceneAuditReference receipt) {
                    sceneQuery->Publish(receipt);
                });
            auto provider = CreateOllamaModelProvider(std::move(config));
            if (!request)
                return provider->Discover(stop);
            AgentTurnRuntime runtime;
            AgentTurnTextObserver observe;
            if (draft)
                observe = [&draft](std::string_view delta) {
                    draft->Append(delta);
                };
            if (source) {
                const auto dispatch = source->Dispatch(stop);
                return runtime.Run(*provider, nullptr, turn, std::move(*request), {}, stop, &dispatch, observe);
            }
            return runtime.Run(*provider, nullptr, turn, std::move(*request), {}, stop, nullptr, observe);
        }

        /** @brief Executes the approved cloud payload with no project-context or tool capability. */
        Reply RunCloudOperation(CloudTurnReview review, std::shared_ptr<Security::CredentialProvider> credentials, std::uint64_t turn,
                                std::stop_token stop) {
            auto provider = CreateOpenAIModelProviderWithCredentials(std::move(review.config), std::move(credentials));
            if (!review.request)
                return provider->Discover(stop);
            AgentTurnRuntime runtime;
            return runtime.Run(*provider, nullptr, turn, std::move(*review.request), {}, stop);
        }

        /** @brief Presents sanitized, localized remediation without displaying transport response bodies. */
        const char *FailureKey(const std::optional<ModelErrorCode> error, const bool cloud) {
            using enum ModelErrorCode;
            if (error == InvalidRequest)
                return "invalid";
            if (error == Cancelled)
                return "cancelled";
            if (error == UnsupportedCapability)
                return "tools_unsupported";
            if (cloud && (error == Authentication || error == CredentialUnavailable))
                return "cloud_auth_failed";
            if (error == RateLimited)
                return cloud ? "cloud_rate_limited" : "rate_limited";
            if (error == Unavailable || error == Transport)
                return cloud ? "cloud_unavailable" : "unavailable";
            return "failed";
        }

        /** @brief Preserves turn-owned limits and cancellation even without a provider error. */
        const char *TurnFailureKey(const AgentTurnResult &result, const bool cloud) noexcept {
            using enum AgentTurnStatus;
            switch (result.status) {
                case BudgetExceeded:
                    return "request_budget_exceeded";
                case Cancelled:
                    return "cancelled";
                case TimedOut:
                    return cloud ? "cloud_timeout" : "timeout";
                default:
                    return FailureKey(result.providerError, cloud);
            }
        }

        /** @brief Maps the two quota failures to their own localized messages. */
        const char *ProviderBudgetFailureKey(const EditorProviderAdmission admission) noexcept {
            using enum EditorProviderAdmission;
            if (admission == SessionExhausted)
                return "session_model_budget_exceeded";
            if (admission == ProjectExhausted)
                return "project_model_budget_exceeded";
            return nullptr;
        }

        /** @brief Presents and reviews results from the editor-owned background operation. */
        class LocalAgentPanel final : public EditorLocalAgentPanel {
        public:
            LocalAgentPanel(const JobSystem &jobs, DurableFileSystem &files, std::shared_ptr<BackgroundTurn> background,
                            std::shared_ptr<EditorCloudModelProfileStore> cloudProfiles, IExternalProcessRunner *processes,
                            [[maybe_unused]] EditorImmersiveListening *listening, const EditorModelProviderOptions options,
                            EditorLocalAgentXrPointingPort pointing, EditorImmersiveEditPlanningPort editPlanning,
                            const std::uint32_t historyArchiveIdleDays)
                : EditorLocalAgentPanel("workspace.local_agent"),
                  cloudProfiles_(options.policy == EditorModelProviderPolicy::AllowCloud ? std::move(cloudProfiles) : nullptr),
                  background_(std::move(background)), providerPolicy_(options.policy), providerBudget_(options.limits),
                  history_(jobs, files, historyArchiveIdleDays), files_(files), processes_(processes), pointing_(std::move(pointing)),
                  editPlanning_(std::move(editPlanning)) {
#if defined(HORO_EDITOR_MAC_MICROPHONE_PERMISSION) && defined(HORO_HAS_OPENXR_VULKAN_HOST)
                listening_ = listening;
#endif
            }

            ~LocalAgentPanel() override {
                CancelListening();
                RevokeContext();
            }

            std::string GetId() const override {
                return LocalAgentWorkspacePanelId;
            }

            std::string GetDisplayName() const override {
                return "workspace.local_agent.title";
            }

            WorkspaceDockArea GetDefaultDockArea() const override {
                return WorkspaceDockArea::Right;
            }

            std::vector<std::string> GetObservedEventTypes() const override {
                return {};
            }

            void OnAttach(PanelContext &context) override {
                sceneCount_ = context.sceneObjectCount;
                RevokeContext();
                inputRouter_ = context.inputRouter;
                background_->Abandon();
                activeSource_ = context.activeSourceSnapshot;
                activeSourceRange_ = context.activeSourceRange;
                openSources_ = context.openSourceSnapshots;
                requestSourceReview_ = context.requestSourceReview;
                requestSourceReviewApply_ = context.requestSourceReviewApply;
                requestSourceReviewUndo_ = context.requestSourceReviewUndo;
                sourceReviewTransaction_ = context.sourceReviewTransaction;
                requestSourceReviewValidation_ = context.requestSourceReviewValidation;
                projectFiles_ = context.agentProjectFiles;
                projectReadIdentity_ = context.agentProjectReadIdentity;
                captureSceneSelection_ = context.captureSceneSelection;
                readSelectedPlayReferences_ = context.readSelectedPlayReferences;
                canReviewSelectedPlayReferences_ = context.canReviewSelectedPlayReferences;
                agentSceneReferencesCurrent_ = context.agentSceneReferencesCurrent;
                reviewAgentSceneReferences_ = context.reviewAgentSceneReferences;
                readAgentSceneContacts_ = context.readAgentSceneContacts;
                agentSceneContactsCurrent_ = context.agentSceneContactsCurrent;
                canReviewAgentSceneContacts_ = context.canReviewAgentSceneContacts;
                captureAgentViewport_ = context.captureAgentViewport;
                takeAgentViewportReview_ = context.takeAgentViewportReview;
                captureEditorDiagnostics_ = context.captureEditorDiagnostics;
                requestMcpAudit_ = context.requestMcpAudit;
                buildOutput_ = context.buildOutputQuery;
                gameplayBuilds_ = context.gameplayBuilds;
                if (context.projectFileRoot)
                    buildRoot_ = *context.projectFileRoot;
                contextProject_ = context.projectIdentity;
                contextLifetime_.emplace();
                ++contextGeneration_;
                if (context.projectFileRoot && !context.projectIdentity.empty())
                    history_.Attach({*context.projectFileRoot, std::string{context.projectIdentity}});
            }

            void OnDetach() override {
                CancelListening();
                background_->Abandon();
                prompt_.clear();
                cloudPrompt_.clear();
                modelOpen_ = false;
                toolsOpen_ = false;
                lastActionFocus_ = 0;
                cloudProfileAdmitted_ = false;
                cloudProfileRead_ = false;
                sceneCount_ = {};
                RevokeContext();
                history_.Detach();
                liveDraft_.reset();
                awaitingCheckpoint_ = false;
                submittedPrompt_.reset();
                submittedReference_.reset();
                status_ = nullptr;
            }

            void OnPresentationHidden(EditorWorkspaceViewCommandData &) override {
                CancelListening();
                ResetContactReview();
                ResetPlaySelectionReview();
                ResetPointingReview();
                textInput_.Reset();
                sceneQueryReview_.reset();
                cloudReview_.reset();
            }

            /** @brief Advances result publication and project storage after the workspace's runtime update. */
            void Poll() {
#if defined(HORO_EDITOR_MAC_MICROPHONE_PERMISSION) && defined(HORO_HAS_OPENXR_VULKAN_HOST)
                if (listening_)
                    listening_->Poll();
#endif
                if (history_.Poll()) {
                    if (std::exchange(awaitingCheckpoint_, false))
                        Send(prompt_, {}, true);
                    else
                        history_.FinishRecovery(AgentHistoryMessageState::Incomplete);
                } else if (awaitingCheckpoint_ && !history_.RecoveryStartPending()) {
                    awaitingCheckpoint_ = false;
                }
                PollReply();
                ReconcileEditPlan();
                PollPatchCheckpoint();
                PollLiveResponse();
            }

            void DrawIcon(ImDrawList *draw, const ImVec2 &position, const ImVec2 &size, ImU32 color) override {
                const ImVec2 c{position.x + size.x * 0.5F, position.y + size.y * 0.5F};
                draw->AddRect({c.x - 8, c.y - 5}, {c.x + 8, c.y + 7}, color, 3.5F, 0, 1.5F);
                draw->AddLine({c.x, c.y - 5}, {c.x, c.y - 8}, color, 1.5F);
                draw->AddCircleFilled({c.x, c.y - 8}, 1.5F, color);
                for (const float x : {-3.0F, 3.0F})
                    draw->AddLine({c.x + x, c.y}, {c.x + x, c.y + 3}, color, 2.0F);
            }

            void DrawChat(const ImVec2 &size, EditorWorkspaceViewCommandData &command, const EditorGuiContext &context) override {
                const auto &locale = context.localization;
                const auto &fonts = context.theme.fonts;
                const auto &tokens = Theme::GetActiveTokens();
                // Keep room for wrapped review actions on short docks and at large text scales.
                const float scale = tokens.sizes.uiScale;
                const float footer = size.y >= 176 * scale ? ImGui::GetTextLineHeight() + tokens.spacing.propertyRowGap : 0.0F;
                const auto &tip = LocalizedText(locale, "chat_tip");
                const bool showTip = !cloudMode_ && size.y >= 300 * scale &&
                                     ImGui::CalcTextSize(tip.c_str()).x + 2 * tokens.spacing.propertyRowGap <= size.x;
                const float hintHeight = showTip ? ImGui::GetTextLineHeight() + tokens.spacing.propertyRowGap : 0;
                const float composer =
                    std::min(size.y - footer - 1.0F, std::clamp(size.y * 0.22F, 80.0F * scale, 108.0F * scale) + hintHeight);
                const float gap = ImGui::GetStyle().ItemSpacing.y;
                textFieldActive_ = false;
                ImGui::BeginChild("##LocalAgent", {size.x, std::max(1.0F, size.y - composer - gap - footer)}, false,
                                  ImGuiWindowFlags_NoSavedSettings);
                if (modelOpen_) {
                    Heading(locale, "section_model", fonts);
                    DrawProviderSelection(locale);
                    DrawProviderOperationUsage(locale);
                    if (!cloudMode_)
                        DrawProvider(locale, fonts);
                    ImGui::Separator();
                }
                if (cloudMode_) {
                    CancelListening();
                } else {
                    ReviewOfferedViewport();
                    DrawOptionalListening(context);
                }
                DrawSelectedPlayReferences(context);
                DrawPlayPointingReview(context);
                DrawPlayContacts(context);
                if (cloudMode_)
                    DrawCloud(locale, fonts);
                else
                    DrawLocalThread(command, context);
                ImGui::EndChild();
                DrawComposer({size.x, std::max(1.0F, composer)}, context, showTip ? tip.c_str() : nullptr);
                if (footer > 0) {
                    const auto &mode = LocalizedText(locale, "chat_interactive");
                    const auto &permission = LocalizedText(locale, "chat_permissions");
                    Theme::ScopedTextStyle text(fonts.sansCompact, Theme::TextPx::Caption(), Theme::FontPx::SansCompact);
                    const auto pos = ImGui::GetCursorScreenPos();
                    const float icon = 14 * scale;
                    const float space = 5 * scale;
                    const float split = ImGui::CalcTextSize(mode.c_str()).x + icon + 3 * space;
                    const bool both = size.x >= split + icon + space + ImGui::CalcTextSize(permission.c_str()).x;
                    auto *draw = ImGui::GetWindowDrawList();
                    const auto tint = Theme::U32(Theme::Muted());
                    if (both) {
                        Ui::DrawEditorIcon(draw, Ui::UiIcon::Description, pos, {icon, icon}, tint, fonts.icon);
                        draw->AddText({pos.x + icon + space, pos.y}, tint, mode.c_str());
                    }
                    const float x = pos.x + (both ? split : 0);
                    Ui::DrawEditorIcon(draw, Ui::UiIcon::Lock, {x, pos.y}, {icon, icon}, tint, fonts.icon);
                    draw->AddText({x + icon + space, pos.y}, tint, permission.c_str());
                }
                UpdateTextInputFocus();
            }

        private:
            /** @brief Keeps the draft editable while provider configuration and context pickers are open. */
            bool ComposerLocked() const {
                if (cloudMode_)
                    return Busy() || cloudReview_ || !cloudProfileAdmitted_;
                return awaitingCheckpoint_ || ContextLocksComposer() || sceneQueryReview_ || editPlanOffer_ || editPlan_;
            }

            /** @brief Renders the bounded multi-line draft. Enter submits, Ctrl+Enter inserts a line. */
            bool DrawDraft(const EditorGuiContext &context, const float height) {
                auto &draft = cloudMode_ ? cloudPrompt_ : prompt_;
                std::array<char, 4096> buffer{};
                std::copy_n(draft.data(), std::min(draft.size(), buffer.size() - 1), buffer.data());
                ImGui::BeginDisabled(ComposerLocked());
                ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0F);
                const float verticalInset =
                    std::clamp((height - ImGui::GetTextLineHeight()) * 0.5F, 0.0F, ImGui::GetStyle().FramePadding.y);
                ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {ImGui::GetStyle().FramePadding.x, verticalInset});
                ImGui::PushStyleColor(ImGuiCol_FrameBg, Theme::CardSurface());
                const bool enter =
                    ImGui::InputTextMultiline(cloudMode_ ? "##CloudPrompt" : "##Prompt", buffer.data(), buffer.size(), {-1, height},
                                              ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CtrlEnterForNewLine);
                if (ImGui::IsItemEdited())
                    draft.assign(buffer.data());
                textFieldActive_ |= ImGui::IsItemActive();
                if (draft.empty() && !ImGui::IsItemActive()) {
                    const auto p = ImGui::GetItemRectMin();
                    const auto pad = ImGui::GetStyle().FramePadding;
                    ImGui::PushClipRect(p, ImGui::GetItemRectMax(), true);
                    ImGui::GetWindowDrawList()->AddText({p.x + pad.x, p.y + pad.y}, Theme::U32(Theme::Muted()),
                                                        LocalizedText(context.localization, "chat_hint").c_str());
                    ImGui::PopClipRect();
                }
                ImGui::PopStyleColor();
                ImGui::PopStyleVar(2);
                ImGui::EndDisabled();
                return enter;
            }

            /** @brief Submits only admitted local turns. Cloud submissions always enter the existing approval flow. */
            void DrawComposer(const ImVec2 size, const EditorGuiContext &context, const char *tip) {
                const auto &locale = context.localization;
                const auto &tokens = Theme::GetActiveTokens();
                const float scale = tokens.sizes.uiScale;
                const float pad = std::min(tokens.spacing.propertyRowGap, size.x * 0.05F);
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {pad, pad});
                ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, tokens.radii.control);
                ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {pad, pad});
                ImGui::PushStyleColor(ImGuiCol_ChildBg, Theme::CardSurface());
                ImGui::PushStyleColor(ImGuiCol_Border, Theme::CardBorder());
                ImGui::BeginChild("##ChatComposer", size, ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding,
                                  ImGuiWindowFlags_NoSavedSettings);
                if (tip) {
                    ImGui::TextColored(Theme::Muted(), "%s", tip);
                    ImGui::GetWindowDrawList()->AddLine({ImGui::GetCursorScreenPos().x - pad, ImGui::GetCursorScreenPos().y - pad * 0.5F},
                                                        {ImGui::GetCursorScreenPos().x + size.x - pad,
                                                         ImGui::GetCursorScreenPos().y - pad * 0.5F},
                                                        Theme::U32(Theme::CardBorder()));
                }
                const float width = ImGui::GetContentRegionAvail().x;
                const float side = std::max(1.0F, std::min(28.0F * scale, (width - 2 * pad) * 0.25F));
                const bool enter =
                    DrawDraft(context, std::max(ImGui::GetTextLineHeightWithSpacing(), ImGui::GetContentRegionAvail().y - side - pad));
                const float submitX = ImGui::GetCursorPosX() + width - side;
                DrawModelControls(context, side, pad);
                ImGui::SameLine(submitX);
                DrawSubmit(context, side, enter);
                ImGui::EndChild();
                ImGui::PopStyleColor(2);
                ImGui::PopStyleVar(3);
            }

            /** @brief Opens provider and context tools without replacing the draft. */
            void DrawModelControls(const EditorGuiContext &context, const float side, const float pad) {
                const auto &locale = context.localization;
                const float scale = Theme::GetActiveTokens().sizes.uiScale;
                const float logicalSide = side / scale;
                if (!cloudMode_) {
                    if (Ui::IconButton({.id = "##Attachments",
                                        .glyph = Ui::IconButtonGlyph::Plus,
                                        .size = {logicalSide, logicalSide},
                                        .tooltip = LocalizedText(locale, "section_context").c_str(),
                                        .borderless = true,
                                        .selected = false}))
                        toolsOpen_ = !toolsOpen_;
                    ImGui::SameLine();
                }
                const float available = std::max(1.0F, ImGui::GetContentRegionAvail().x - side - pad);
                const auto &model = cloudMode_ ? cloudModel_ : model_;
                const auto &label = LocalizedText(locale, cloudMode_ ? "chat_cloud" : "chat_local");
                const float modelWidth = std::min(available, ImGui::CalcTextSize(label.c_str()).x + 30 * scale);
                if (Ui::InlineAction({.id = label.c_str(), .icon = Ui::UiIcon::Storage, .size = {modelWidth, side}, .label = label.c_str()},
                                     context.theme.fonts))
                    modelOpen_ = !modelOpen_;
                if (ImGui::IsItemHovered() || ImGui::IsItemFocused())
                    Ui::ShowTooltip(LocalizedText(locale, "section_model").c_str());
                if (!model.empty() && available - modelWidth > 3 * pad) {
                    ImGui::SameLine();
                    const auto p = ImGui::GetCursorScreenPos();
                    const ImVec2 end{p.x + available - modelWidth - pad, p.y + side};
                    ImGui::PushClipRect(p, end, true);
                    ImGui::GetWindowDrawList()->AddText({p.x, p.y + (side - ImGui::GetFontSize()) * 0.5F}, Theme::U32(Theme::Muted()),
                                                        model.c_str());
                    ImGui::PopClipRect();
                }
            }

            /** @brief Keeps provider approval and local submission separate for both keyboard and pointer input. */
            void DrawSubmit(const EditorGuiContext &context, const float side, const bool enter) {
                const auto &locale = context.localization;
                const bool ready =
                    !ComposerLocked() && (cloudMode_ ? CanReviewCloud() && !cloudModel_.empty() && !cloudPrompt_.empty()
                                                     : CanSendPrompt() && !contextPreview_ && sourcePicker_ == SourcePickerMode::None);
                if (enter && !ready && !cloudMode_ && (model_.empty() || endpoint_.empty()))
                    modelOpen_ = true;
                const bool clicked = Ui::InlineAction({.id = cloudMode_ ? "###cloud_review" : "###ask",
                                                       .icon = Ui::UiIcon::ArrowUpward,
                                                       .size = {side, side},
                                                       .label = LocalizedText(locale, cloudMode_ ? "cloud_review" : "ask").c_str(),
                                                       .showLabel = false,
                                                       .enabled = ready},
                                                      context.theme.fonts);
                if (ready && (clicked || enter)) {
                    modelOpen_ = false;
                    toolsOpen_ = false;
                    if (cloudMode_)
                        PrepareCloudReview(false);
                    else
                        Send(prompt_);
                }
            }

            /** @brief Displays only the submitted plain message, never attached source or tool data. */
            void DrawSubmittedMessage(const ILocalizationService &locale, const Theme::Fonts &fonts) const {
                if (visiblePrompt_.empty())
                    return;
                Ui::WrappedText(ImGui::GetContentRegionAvail().x, LocalizedText(locale, "chat_you"), Theme::Muted(), fonts);
                Ui::WrappedText(ImGui::GetContentRegionAvail().x, visiblePrompt_, Theme::Text(), fonts);
                ImGui::Separator();
            }

            /** @brief Keeps responses and review workflows in the scrollable conversation area. */
            void DrawLocalThread(EditorWorkspaceViewCommandData &command, const EditorGuiContext &context) {
                const auto &locale = context.localization;
                const auto &fonts = context.theme.fonts;
                DrawSendActions(locale, fonts);
                DrawSubmittedMessage(locale, fonts);
                const auto *cancel = CanRevokeSceneQuery() ? "scene_query_revoke" : "stop";
                if (Busy() && Button(locale, cancel, background_->CanCancel())) {
                    if (editPlan_)
                        ResetEditPlan();
                    else
                        background_->Cancel();
                    WithdrawLiveResponse();
                }
                if (status_ && std::string_view{status_} == "xr_edit_plan_revision_conflict" && editPlanRevisionConflict_) {
                    const auto &conflict = *editPlanRevisionConflict_;
                    Ui::WrappedText(ImGui::GetContentRegionAvail().x,
                                    std::vformat(LocalizedText(locale, status_),
                                                 std::make_format_args(conflict.baseRevision, conflict.currentRevision)),
                                    Theme::Text(), fonts);
                } else if (status_) {
                    ImGui::TextWrapped("%s", LocalizedText(locale, status_).c_str());
                }
                DrawSceneQueryActivity(locale, fonts, command);
                if (!response_.empty()) {
                    Ui::WrappedText(ImGui::GetContentRegionAvail().x, LocalizedText(locale, "title"), Theme::Muted(), fonts);
                    Ui::WrappedText(ImGui::GetContentRegionAvail().x, response_, Theme::Text(), fonts);
                    DrawModelUsage(locale);
                }
                DrawSourceTransaction(locale, fonts, command);
                DrawPatchReview(locale, fonts, command);
                if (liveDraft_ && history_.HasRecovery() && background_->CanCancel() && Button(locale, "history_draft_offer", true))
                    history_.ReviewLiveDraft(*liveDraft_);
                textFieldActive_ |= history_.Draw(context);
            }

            /** @brief Draws the native listening controls only when the runtime supplies that host. */
            void DrawOptionalListening([[maybe_unused]] const EditorGuiContext &context) {
#if defined(HORO_EDITOR_MAC_MICROPHONE_PERMISSION) && defined(HORO_HAS_OPENXR_VULKAN_HOST)
                if (listening_)
                    DrawListening(context);
#endif
            }

            /** @brief Retires an utterance before its panel or workspace leaves presentation. */
            void CancelListening() noexcept {
#if defined(HORO_EDITOR_MAC_MICROPHONE_PERMISSION) && defined(HORO_HAS_OPENXR_VULKAN_HOST)
                if (listening_ && listening_->Status() != EditorImmersiveListening::State::Idle)
                    listening_->Cancel();
                ResetListeningInput();
                listeningReferences_.reset();
                requestedListeningReferences_.reset();
                listeningBudgetFailure_ = nullptr;
                reviewingSurfaces_ = false;
#endif
            }

#if defined(HORO_EDITOR_MAC_MICROPHONE_PERMISSION) && defined(HORO_HAS_OPENXR_VULKAN_HOST)
            /** @brief Requires a fresh choice after the device list changes. */
            void ResetListeningInput() noexcept {
                listeningInput_ = -1;
                listeningDevice_.reset();
            }

            /** @brief Presents an actionable reason for a capture that released its scope. */
            static const char *ListeningFailureKey(const SpeechTranscriptionStatus reason) noexcept {
                using enum SpeechTranscriptionStatus;
                switch (reason) {
                    case CapturePermissionDenied:
                        return "xr_listening_capture_permission_lost";
                    case CaptureDeviceLost:
                        return "xr_listening_capture_device_lost";
                    case CaptureLimitExceeded:
                        return "xr_listening_limit";
                    case ProviderTimedOut:
                        return "xr_listening_provider_timeout";
                    case HypothesisLimitExceeded:
                        return "xr_listening_update_limit";
                    case ResourceUnavailable:
                        return "xr_listening_resources_unavailable";
                    case ProviderUnavailable:
                        return "xr_listening_provider_unavailable";
                    case InvalidTranscript:
                        return "xr_listening_invalid_transcript";
                    case LowConfidence:
                        return "xr_listening_low_confidence";
                    default:
                        return "xr_listening_interrupted";
                }
            }

            /** @brief Maps the local capture state to one localized status. */
            static const char *ListeningStatusKey(const EditorImmersiveListening &listening,
                                                  const std::optional<EditorImmersiveListening::Progress> &progress) noexcept {
                using enum EditorImmersiveListening::State;
                switch (listening.Status()) {
                    case Idle:
                        return "xr_listening_idle";
                    case Listening:
                        return "xr_listening_active";
                    case Finishing:
                        if (progress) {
                            using enum ImmersiveSpeechProgress::Phase;
                            const auto phase = progress->speech.CurrentPhase();
                            if (phase == SealingInput)
                                return "xr_listening_sealing_input";
                            if (phase == ClosingProvider)
                                return "xr_listening_closing_provider";
                        }
                        return "xr_listening_finishing";
                    case SpeechOnly:
                        return "xr_listening_speech_only";
                    case SpeechOnlySpatialRejected:
                        return "xr_listening_spatial_rejected";
                    case Spatial:
                        return "xr_listening_spatial";
                    case Interrupted:
                        return ListeningFailureKey(listening.FailureReason());
                }
                return "xr_listening_interrupted";
            }

            /** @brief Presents distinct owner permission requests without opening capture. */
            void DrawListeningPermissions(const ILocalizationService &locale,
                                          const EditorImmersiveListening::StartAvailability &availability) {
                if (availability.requestMicrophone &&
                    ReviewButton(locale, "xr_listening_microphone_permission", microphonePermissionButton_))
                    listening_->RequestMicrophone();
                if (availability.requestSpeech && ReviewButton(locale, "xr_listening_speech_permission", speechPermissionButton_))
                    listening_->RequestSpeech();
            }

            /** @brief Explains why the current capture action is unavailable. */
            static const char *ListeningBlockerKey(const EditorImmersiveListening::StartAvailability::Blocker blocker) noexcept {
                using enum EditorImmersiveListening::StartAvailability::Blocker;
                switch (blocker) {
                    case PermissionPending:
                        return "xr_listening_permission_pending";
                    case PermissionDenied:
                        return "xr_listening_permission_denied";
                    case PermissionUnavailable:
                        return "xr_listening_permission_unavailable";
                    case InputBusy:
                        return "xr_listening_input_busy";
                    case PlayUnavailable:
                        return "xr_listening_play_unavailable";
                    case None:
                    case PermissionRequired:
                        return nullptr;
                }
                return nullptr;
            }

            /** @brief Presents explicit discovery and selected input controls. */
            void DrawListeningStart(const EditorGuiContext &context) {
                const auto &locale = context.localization;
                Ui::WrappedText(ImGui::GetContentRegionAvail().x, LocalizedText(locale, "xr_listening_privacy"), Theme::Muted(),
                                context.theme.fonts);
                const auto availability = listening_->ReadStartAvailability();
                DrawListeningPermissions(locale, availability);
                if (ReviewButton(locale, "xr_listening_refresh", refreshInputsButton_)) {
                    ResetListeningInput();
                    listening_->RefreshInputs();
                }
                DrawListeningInput(context);
                using enum EditorImmersiveListening::StartAvailability::Blocker;
                const auto *blocker = ListeningBlockerKey(availability.blocker);
                if (availability.blocker == None) {
                    if (!captureSceneSelection_)
                        blocker = ListeningBlockerKey(PlayUnavailable);
                    else if (!listeningDevice_)
                        blocker = "xr_listening_select_input";
                }
                if (blocker)
                    Ui::WrappedText(ImGui::GetContentRegionAvail().x, LocalizedText(locale, blocker), Theme::Text(), context.theme.fonts);
                const bool ready = availability.blocker == None && listeningDevice_ && captureSceneSelection_;
                if (ReviewButton(locale, "xr_listening_start", startListeningButton_, ready))
                    StartListening(context.settings.settings.languageTag);
                if (listeningBudgetFailure_)
                    ImGui::TextWrapped("%s", LocalizedText(locale, listeningBudgetFailure_).c_str());
            }

            /** @brief Applies the shared quota before opening a microphone or scheduling recognition. */
            void StartListening(const std::string_view locale) {
                try {
                    const auto admitted = providerBudget_.TryStart(contextProject_, [&] {
                        const auto selection = captureSceneSelection_(AgentSceneSelectionPurpose::ImmersivePlay);
                        listening_->Start(*listeningDevice_, locale, contextGeneration_, selection.value_or(AgentSceneSelectionSnapshot{}));
                        return listening_->Status() == EditorImmersiveListening::State::Listening;
                    });
                    listeningBudgetFailure_ = ProviderBudgetFailureKey(admitted);
                } catch (const std::bad_alloc &) {
                    listeningBudgetFailure_ = "xr_listening_resources_unavailable";
                }
            }

            /** @brief Projects the current labels and checks that the chosen endpoint still owns its row. */
            void DrawListeningInput(const EditorGuiContext &context) {
                const auto inputs = listening_->Inputs();
                if (inputs.empty()) {
                    ResetListeningInput();
                    return;
                }
                const Ui::ComboItemSource source{.label = [inputs](int index) {
                    return inputs[static_cast<std::size_t>(index)].c_str();
                }};
                Ui::WrappedText(ImGui::GetContentRegionAvail().x, LocalizedText(context.localization, "xr_listening_input"), Theme::Text(),
                                context.theme.fonts);
                const bool changed = Ui::ComboControl("##xr-listening-input", &listeningInput_, static_cast<int>(inputs.size()), source,
                                                      context.theme.fonts);
                const auto input = listeningInput_ >= 0 ? listening_->InputAt(static_cast<std::size_t>(listeningInput_)) : std::nullopt;
                if (changed)
                    listeningDevice_ = input;
                if (listeningDevice_ != input)
                    ResetListeningInput();
            }

            /** @brief Shows the separate Play-only local listening workflow without feeding the model composer. */
            void DrawListening(const EditorGuiContext &context) {
                using enum EditorImmersiveListening::State;
                const auto state = listening_->Status();
                const auto &locale = context.localization;
                const auto &fonts = context.theme.fonts;
                const auto width = ImGui::GetContentRegionAvail().x;
                const auto progress = listening_->ReadProgress();
                Ui::WrappedText(width, LocalizedText(locale, ListeningStatusKey(*listening_, progress)), Theme::Text(), fonts);
                DrawListeningUsage(locale, progress);
                if (state == Idle || state == Interrupted) {
                    listeningReferences_.reset();
                    requestedListeningReferences_.reset();
                    reviewingSurfaces_ = false;
                    DrawListeningStart(context);
                    return;
                }
                if (state == Listening && ReviewButton(locale, "xr_listening_finish", finishListeningButton_))
                    listening_->Finish();
                const auto transcript = listening_->Transcript();
                const bool hasTranscript = !transcript.empty();
                if (ReviewButton(locale, hasTranscript ? "xr_listening_discard" : "xr_listening_cancel", dismissListeningButton_)) {
                    CancelListening();
                    return;
                }
                if (hasTranscript) {
                    Ui::WrappedText(width, transcript, Theme::Text(), fonts);
                    DrawListeningReferences(context);
                } else if (const auto draft = listening_->PartialTranscript(); !draft.empty()) {
                    Ui::WrappedText(width, LocalizedText(locale, "xr_listening_draft"), Theme::Muted(), fonts);
                    Ui::WrappedText(width, draft, Theme::Text(), fonts);
                }
            }

            /** @brief Shows a localized duration for a phase once it has started. */
            void DrawListeningDuration(const ILocalizationService &locale, const char *key,
                                       const std::optional<std::chrono::milliseconds> duration) const {
                if (duration)
                    ImGui::TextWrapped("%s %lld", LocalizedText(locale, key).c_str(), static_cast<long long>(duration->count()));
            }

            /** @brief Shows the capture cap and the timings for the current local listening workflow. */
            void DrawListeningUsage(const ILocalizationService &locale,
                                    const std::optional<EditorImmersiveListening::Progress> &progress) const {
                ImGui::TextWrapped("%s %lld", LocalizedText(locale, "xr_listening_max_audio_seconds").c_str(),
                                   static_cast<long long>(ImmersiveSpeechTranscription::MaximumInputDuration.count()));
                if (!progress)
                    return;
                DrawListeningDuration(locale, "xr_listening_admitted_audio_ms",
                                      std::chrono::duration_cast<std::chrono::milliseconds>(progress->speech.admittedAudio));
                DrawListeningDuration(locale, "xr_listening_closing_input_ms", progress->speech.closingInput);
                DrawListeningDuration(locale, "xr_listening_final_recognition_ms", progress->speech.finalRecognition);
                DrawListeningDuration(locale, "xr_listening_closing_provider_ms", progress->speech.closingProvider);
                DrawListeningDuration(locale, "xr_listening_review_preparation_ms", progress->reviewPreparation);
            }

            /** @brief Rechecks the captured selection on demand and displays its exact revision and every candidate. */
            void DrawListeningReferences(const EditorGuiContext &context) {
                const auto &locale = context.localization;
                const bool canReview = reviewAgentSceneReferences_ && agentSceneReferencesCurrent_;
                using enum AgentSceneReferenceSource;
                if (ReviewButton(locale, "xr_reference_review", listeningSelectionButton_, canReview))
                    LoadListeningReferences(Selection);
                if (ReviewButton(locale, "xr_pointing_review", listeningPointingButton_, canReview))
                    LoadListeningReferences(Pointing);
                if (ReviewButton(locale, "xr_location_review", listeningLocationButton_, canReview))
                    LoadListeningReferences(Location);
                if (ReviewButton(locale, "xr_surface_review", listeningSurfaceButton_)) {
                    requestedListeningReferences_.reset();
                    listeningReferences_.reset();
                    reviewingSurfaces_ = true;
                }
                if (reviewingSurfaces_)
                    DrawListeningSurfaces(context);
                if (!requestedListeningReferences_)
                    return;
                DrawListeningReferenceResult(context, *requestedListeningReferences_);
            }

            /** @brief Refreshes the requested review using the current scoped receipt. */
            void LoadListeningReferences(const AgentSceneReferenceSource source) {
                reviewingSurfaces_ = false;
                listeningReferences_ = listening_->ReviewReferences(reviewAgentSceneReferences_, source);
                requestedListeningReferences_ = source;
            }

            /** @brief Projects a complete review, an explicit empty result, or unavailable evidence. */
            void DrawListeningReferenceResult(const EditorGuiContext &context, const AgentSceneReferenceSource source) {
                const auto &locale = context.localization;
                const auto width = ImGui::GetContentRegionAvail().x;
                const auto &fonts = context.theme.fonts;
                const bool pointing = source != AgentSceneReferenceSource::Selection;
                if (!listeningReferences_ || !agentSceneReferencesCurrent_ || !agentSceneReferencesCurrent_(listeningReferences_->scene) ||
                    listeningReferences_->spatialLifetime.IsCancellationRequested()) {
                    listeningReferences_.reset();
                    Ui::WrappedText(width, LocalizedText(locale, pointing ? "xr_pointing_unavailable" : "xr_reference_stale"),
                                    Theme::Muted(), fonts);
                    return;
                }
                DrawReferenceCandidates(context, listeningReferences_->scene, pointing ? "xr_pointing_empty" : "xr_reference_empty",
                                        listeningReferences_->hasMissedPress);
            }

            /** @brief Maps portable plane classification to localized presentation. */
            static const char *SurfaceClassificationKey(const XR::XRPlaneClassification classification) noexcept {
                using enum XR::XRPlaneClassification;
                switch (classification) {
                    case Floor:
                        return "xr_surface_floor";
                    case Ceiling:
                        return "xr_surface_ceiling";
                    case Wall:
                        return "xr_surface_wall";
                    case Platform:
                        return "xr_surface_platform";
                    default:
                        return "xr_surface_unknown";
                }
            }

            /** @brief Projects live-authorized matches without caching any room coordinates in the panel. */
            void DrawListeningSurfaces(const EditorGuiContext &context) {
                const auto review = listening_->ReviewSurfaces();
                const auto width = ImGui::GetContentRegionAvail().x;
                const auto &fonts = context.theme.fonts;
                const auto &locale = context.localization;
                if (!review || review->count == 0) {
                    Ui::WrappedText(width, LocalizedText(locale, review ? "xr_surface_empty" : "xr_surface_unavailable"), Theme::Muted(),
                                    fonts);
                    return;
                }
                if (review->hasMissedPress)
                    Ui::WrappedText(width, LocalizedText(locale, "xr_reference_mixed_miss"), Theme::Text(), fonts);
                else if (review->count > 1)
                    Ui::WrappedText(width, LocalizedText(locale, "xr_reference_ambiguous"), Theme::Text(), fonts);
                for (const auto &hit : std::span{review->hits}.first(review->count)) {
                    Ui::WrappedText(width, LocalizedText(locale, SurfaceClassificationKey(hit.classification)), Theme::Text(), fonts);
                    DrawReferenceCoordinates(context, width, hit.worldPosition);
                }
            }

            EditorImmersiveListening *listening_{};
            int listeningInput_{-1};
            std::optional<Audio::AudioCaptureDeviceId> listeningDevice_;
            const char *listeningBudgetFailure_{};
            std::optional<EditorImmersiveListening::ReferenceReview> listeningReferences_;
            std::optional<AgentSceneReferenceSource> requestedListeningReferences_;
            bool reviewingSurfaces_{};
#endif

            /** @brief Projects owner-issued reference states without selecting a candidate. */
            static const char *ReferenceStateKey(const AgentSceneReferenceState state) noexcept {
                using enum AgentSceneReferenceState;
                switch (state) {
                    case Available:
                        return "xr_reference_available";
                    case Hidden:
                        return "xr_reference_hidden";
                    case Locked:
                        return "xr_reference_locked";
                    case Deleted:
                        return "xr_reference_deleted";
                    case OutOfScope:
                        return "xr_reference_out_of_scope";
                }
                return "xr_reference_out_of_scope";
            }

            /** @brief Uses the same recorded World coordinate format for mesh and physical surface hits. */
            void DrawReferenceCoordinates(const EditorGuiContext &context, const float width, const Math::Vec3 point) const {
                Ui::WrappedText(width,
                                std::format("{} X {} · Y {} · Z {}", LocalizedText(context.localization, "xr_location_coordinates"),
                                            point.x, point.y, point.z),
                                Theme::Muted(), context.theme.fonts);
            }

            /** @brief Draws the shared localized reference receipt without exposing provider controls. */
            void DrawReferenceCandidates(const EditorGuiContext &context, const AgentSceneReferenceReview &review, const char *emptyKey,
                                         const bool missedPress = false) {
                const auto &locale = context.localization;
                const auto width = ImGui::GetContentRegionAvail().x;
                const auto &fonts = context.theme.fonts;
                if (review.mounted)
                    Ui::WrappedText(width, LocalizedText(locale, "xr_reference_mounted"), Theme::Muted(), fonts);
                Ui::WrappedText(width, LocalizedText(locale, "xr_reference_revision") + " " + std::to_string(review.documentRevision),
                                Theme::Muted(), fonts);
                if (review.outcome == AgentSceneReferenceReview::Outcome::SelectionLimitExceeded) {
                    constexpr auto limit = AgentSceneSelectionSnapshot::MaximumObjects;
                    const auto guidance = std::vformat(LocalizedText(locale, "xr_play_selection_limit"), std::make_format_args(limit));
                    Ui::WrappedText(width, guidance, Theme::Text(), fonts);
                    return;
                }
                if (review.Candidates().empty())
                    Ui::WrappedText(width, LocalizedText(locale, emptyKey), Theme::Muted(), fonts);
                else if (missedPress)
                    Ui::WrappedText(width, LocalizedText(locale, "xr_reference_mixed_miss"), Theme::Text(), fonts);
                else if (review.RequiresClarification())
                    Ui::WrappedText(width, LocalizedText(locale, "xr_reference_ambiguous"), Theme::Text(), fonts);
                for (const auto &candidate : review.Candidates()) {
                    if (!candidate.displayName.empty() &&
                        (candidate.state == AgentSceneReferenceState::Available || candidate.state == AgentSceneReferenceState::Locked))
                        Ui::WrappedText(width, candidate.displayName, Theme::Text(), fonts);
                    Ui::WrappedText(width,
                                    LocalizedText(locale, ReferenceStateKey(candidate.state)) + " #" + std::to_string(candidate.object),
                                    Theme::Text(), fonts);
                    if (const auto &point = candidate.worldPosition)
                        DrawReferenceCoordinates(context, width, *point);
                }
            }

            /** @brief Releases the independent no-voice receipt when its presentation leaves Play. */
            void ResetPlaySelectionReview() noexcept {
                playSelectionReview_.reset();
                playSelectionRequested_ = false;
            }

            /** @brief Requests the current Play selection once per explicit local action. */
            void DrawSelectedPlayReferences(const EditorGuiContext &context) {
                if (!readSelectedPlayReferences_ || !agentSceneReferencesCurrent_ || !canReviewSelectedPlayReferences_ ||
                    !canReviewSelectedPlayReferences_()) {
                    ResetPlaySelectionReview();
                    return;
                }
                const auto &locale = context.localization;
                if (ReviewButton(locale, "xr_play_selection_review", reviewSelectionButton_)) {
                    auto receipt = readSelectedPlayReferences_();
                    playSelectionReview_ = receipt ? std::make_shared<const AgentSceneReferenceReview>(std::move(*receipt)) : nullptr;
                    playSelectionRequested_ = true;
                }
                if (!playSelectionRequested_)
                    return;
                const auto review = playSelectionReview_;
                if (!review || review->count > review->candidates.size() || !agentSceneReferencesCurrent_(*review)) {
                    if (playSelectionReview_ != review)
                        return;
                    playSelectionReview_.reset();
                    Ui::WrappedText(ImGui::GetContentRegionAvail().x, LocalizedText(locale, "xr_reference_stale"), Theme::Muted(),
                                    context.theme.fonts);
                    return;
                }
                if (playSelectionReview_ == review)
                    DrawReferenceCandidates(context, *review, "xr_play_selection_empty");
            }

            std::function<std::optional<AgentSceneReferenceReview>()> readSelectedPlayReferences_;
            std::function<bool()> canReviewSelectedPlayReferences_;
            std::function<bool(const AgentSceneReferenceReview &)> agentSceneReferencesCurrent_;
            std::shared_ptr<const AgentSceneReferenceReview> playSelectionReview_;
            bool playSelectionRequested_{};

            /** @brief Cancels the exact local pointing request before the workspace or presentation is released. */
            void ResetPointingReview() noexcept {
                if (const auto capture = std::exchange(pointingCapture_, std::nullopt); capture && pointing_.cancel)
                    pointing_.cancel(*capture);
                pointingSelection_.reset();
                pointingReview_.reset();
                pointingController_.reset();
                pointingRequested_ = false;
                pointingReviewRead_ = false;
            }

            /** @brief Captures owner-issued workspace authority at the explicit non-voice request. */
            void StartPointingReview(const std::optional<XR::XRTrackedDeviceRole> controller = std::nullopt) {
                ResetPointingReview();
                pointingRequested_ = true;
                pointingController_ = controller;
                pointingSelection_ = captureSceneSelection_(AgentSceneSelectionPurpose::ImmersivePlay);
                if (!pointingSelection_ || pointingSelection_->lifetime.IsCancellationRequested())
                    return;
                const auto lifetime = pointingSelection_->lifetime;
                pointingCapture_ = controller ? pointing_.simulatorAim.start(*controller, lifetime) : pointing_.start(lifetime);
            }

            /** @brief Projects one complete controller press through the existing read-only Scene review. */
            void PreparePointingReview(const std::uint64_t capture, const EditorLocalAgentXrPointingEvidence &evidence) {
                pointingReviewRead_ = true;
                if (!pointingSelection_ || evidence.count > evidence.objects.size())
                    return;
                const auto selection = *pointingSelection_;
                auto result = reviewAgentSceneReferences_({.documentEpoch = selection.documentEpoch,
                                                           .documentRevision = selection.documentRevision,
                                                           .worldGeneration = evidence.worldGeneration,
                                                           .objects = std::span{evidence.objects}.first(evidence.count),
                                                           .source = AgentSceneReferenceSource::Pointing,
                                                           .structuralRevision = evidence.structuralRevision,
                                                           .mounted = evidence.mounted,
                                                           .lifetime = selection.lifetime});
                if (result && pointingCapture_ == capture && pointing_.read(capture) && pointingCapture_ == capture)
                    pointingReview_ = std::make_shared<const AgentSceneReferenceReview>(std::move(*result));
            }

            /** @brief Revalidates a clarification against the same workspace facts as a candidate review. */
            bool PointingClarificationCurrent(const std::uint64_t capture,
                                              const EditorLocalAgentXrPointingPort::RequiresNarrowerTarget &target) {
                const auto &selection = *pointingSelection_;
                const AgentSceneReferenceReview receipt{.documentRevision = selection.documentRevision,
                                                        .mounted = target.mounted,
                                                        .documentEpoch = selection.documentEpoch,
                                                        .worldGeneration = target.worldGeneration,
                                                        .structuralRevision = target.structuralRevision,
                                                        .selectionRevision = selection.selectionRevision,
                                                        .lifetime = selection.lifetime};
                return agentSceneReferencesCurrent_(receipt) && pointingCapture_ == capture;
            }

            /** @brief Shows each simulator controller's own availability and keyboard action. */
            void DrawSimulatorAimActions(const EditorGuiContext &context) {
                using enum XR::XRTrackedDeviceRole;

                struct Action final {
                    XR::XRTrackedDeviceRole controller;
                    const char *label;
                    const char *setup;
                };

                constexpr std::array actions{Action{LeftController, "xr_play_simulator_left_aim_review",
                                                    "xr_play_simulator_left_aim_setup"},
                                             Action{RightController, "xr_play_simulator_right_aim_review",
                                                    "xr_play_simulator_right_aim_setup"}};
                for (std::size_t index = 0; index < actions.size(); ++index) {
                    const auto &[controller, label, setup] = actions[index];
                    const auto available = pointing_.simulatorAim.available(controller);
                    if (ReviewButton(context.localization, label, simulatorAimButtons_[index], available))
                        StartPointingReview(controller);
                    if (!available)
                        Ui::WrappedText(ImGui::GetContentRegionAvail().x, LocalizedText(context.localization, setup), Theme::Muted(),
                                        context.theme.fonts);
                }
            }

            /** @brief Presents bounded pointing diagnostics independently of speech or model availability. */
            void DrawPlayPointingReview(const EditorGuiContext &context) {
                if (!pointing_.read || !pointing_.cancel || !captureSceneSelection_ || !reviewAgentSceneReferences_ ||
                    !agentSceneReferencesCurrent_)
                    return;
                const auto &locale = context.localization;
                if (pointing_.simulatorAim.available && pointing_.simulatorAim.start) {
                    if (toolsOpen_ && Section(locale, "section_xr"))
                        DrawSimulatorAimActions(context);
                } else if (pointing_.available && pointing_.start && pointing_.available() &&
                           ReviewButton(locale, "xr_play_pointing_review", reviewPointingButton_)) {
                    StartPointingReview();
                }
                if (!pointingRequested_)
                    return;
                if (ReviewButton(locale, "xr_play_pointing_cancel", dismissPointingButton_)) {
                    ResetPointingReview();
                    return;
                }
                const auto capture = pointingCapture_;
                const auto sample = capture && pointingSelection_ && !pointingSelection_->lifetime.IsCancellationRequested()
                                        ? pointing_.read(*capture)
                                        : std::nullopt;
                if (pointingCapture_ != capture)
                    return;
                const auto width = ImGui::GetContentRegionAvail().x;
                const auto &fonts = context.theme.fonts;
                if (pointingController_) {
                    const auto *key =
                        *pointingController_ == XR::XRTrackedDeviceRole::LeftController ? "left_controller_aim" : "right_controller_aim";
                    Ui::WrappedText(width, locale.GetScoped("editor", "workspace.xr_simulator", key), Theme::Text(), fonts);
                }
                if (sample) {
                    if (const auto *target = std::get_if<EditorLocalAgentXrPointingPort::RequiresNarrowerTarget>(&*sample)) {
                        if (PointingClarificationCurrent(*capture, *target)) {
                            Ui::WrappedText(width, LocalizedText(locale, "xr_play_pointing_clarify"), Theme::Text(), fonts);
                            return;
                        }
                    } else if (const auto *evidence = std::get_if<EditorLocalAgentXrPointingEvidence>(&*sample)) {
                        if (!pointingReviewRead_)
                            PreparePointingReview(*capture, *evidence);
                        const auto review = pointingReview_;
                        if (review && review->count <= review->candidates.size() && agentSceneReferencesCurrent_(*review) &&
                            pointingCapture_ == capture) {
                            DrawReferenceCandidates(context, *review, "xr_play_pointing_empty");
                            return;
                        }
                    } else {
                        Ui::WrappedText(width, LocalizedText(locale, "xr_play_pointing_waiting"), Theme::Text(), fonts);
                        return;
                    }
                }
                if (pointingCapture_ != capture)
                    return;
                pointingReview_.reset();
                Ui::WrappedText(width, LocalizedText(locale, "xr_play_pointing_unavailable"), Theme::Muted(), fonts);
            }

            std::function<std::optional<AgentSceneReferenceReview>(const AgentSceneReferenceRequest &)> reviewAgentSceneReferences_;
            std::optional<std::uint64_t> pointingCapture_;
            std::optional<AgentSceneSelectionSnapshot> pointingSelection_;
            std::shared_ptr<const AgentSceneReferenceReview> pointingReview_;
            std::optional<XR::XRTrackedDeviceRole> pointingController_;
            bool pointingRequested_{};
            bool pointingReviewRead_{};

            /** @brief Caches a review action label across steady-state frames. */
            struct ReviewButtonPresentation final {
                struct MeasureKey final {
                    const ImFont *font{};
                    float fontSize{}, width{}, paddingX{}, paddingY{}, minimumHeight{};
                    bool operator==(const MeasureKey &) const noexcept = default;
                };

                MeasureKey geometry;
                std::string source;
                Ui::WrappedButtonLabel layout;
            };

            /** @brief Actions in the Source proposal review share one measured label per action kind. */
            enum class SourceReviewAction {
                Restore,
                Open,
                AcceptFile,
                RejectFile,
                AcceptHunk,
                RejectHunk,
                PreviousHunk,
                NextHunk,
                PreviousTextPage,
                NextTextPage,
                ShowHunks,
                PreviewCreation,
                CheckSyntax,
                CheckCpp,
                AcceptAll,
                RejectAll,
                UndoDecision,
                PreviousFilePage,
                NextFilePage,
                FindConflict,
                Apply,
                ConfirmMoves,
                ConfirmDelete,
                ConfirmRename,
                Save,
                Count
            };

#if defined(HORO_EDITOR_MAC_MICROPHONE_PERMISSION) && defined(HORO_HAS_OPENXR_VULKAN_HOST)
            ReviewButtonPresentation microphonePermissionButton_;
            ReviewButtonPresentation speechPermissionButton_;
            ReviewButtonPresentation refreshInputsButton_;
            ReviewButtonPresentation startListeningButton_;
            ReviewButtonPresentation finishListeningButton_;
            ReviewButtonPresentation dismissListeningButton_;
            ReviewButtonPresentation listeningSelectionButton_;
            ReviewButtonPresentation listeningPointingButton_;
            ReviewButtonPresentation listeningLocationButton_;
            ReviewButtonPresentation listeningSurfaceButton_;
#endif
            ReviewButtonPresentation sceneSelectionButton_;
            ReviewButtonPresentation viewportReviewButton_;
            ReviewButtonPresentation sceneQueryButton_;
            ReviewButtonPresentation sendSceneCountButton_;
            ReviewButtonPresentation denySceneCountButton_;
            ReviewButtonPresentation reviewSelectionButton_;
            ReviewButtonPresentation reviewPointingButton_;
            std::array<ReviewButtonPresentation, 2> simulatorAimButtons_;
            ReviewButtonPresentation dismissPointingButton_;
            ReviewButtonPresentation reviewContactsButton_;
            ReviewButtonPresentation offerEditPlanButton_;
            ReviewButtonPresentation editPlanSchemaButton_;
            ReviewButtonPresentation approveEditPlanButton_;
            ReviewButtonPresentation declineEditPlanButton_;
            ReviewButtonPresentation cancelEditPlanButton_;
            ReviewButtonPresentation openEditPlanPreviewButton_;
            ReviewButtonPresentation backToOpenFilesButton_;
            std::array<ReviewButtonPresentation, static_cast<std::size_t>(SourceReviewAction::Count)> sourceReviewButtons_;

            /** @brief Clears the explicitly requested Physics snapshot. */
            void ResetContactReview() noexcept {
                contactReview_.reset();
                contactsRequested_ = false;
            }

            /** @brief Maps a Physics transition to the corresponding localized review label. */
            static const char *ContactTransitionKey(const AgentSceneContactKind kind) noexcept {
                using enum AgentSceneContactKind;
                switch (kind) {
                    case ContactBegin:
                        return "xr_contacts_contact";
                    case ContactEnd:
                        return "xr_contacts_contact_end";
                    case TriggerEnter:
                        return "xr_contacts_trigger";
                    case TriggerExit:
                        return "xr_contacts_trigger_exit";
                }
                return "xr_contacts_unavailable";
            }

            /** @brief Shows local, selection-scoped transitions and the tick that produced them. */
            void DrawPlayContacts(const EditorGuiContext &context) {
                if (!readAgentSceneContacts_ || !agentSceneContactsCurrent_ || !canReviewAgentSceneContacts_ ||
                    !canReviewAgentSceneContacts_()) {
                    ResetContactReview();
                    return;
                }
                const auto &locale = context.localization;
                if (ReviewButton(locale, "xr_contacts_review", reviewContactsButton_)) {
                    contactReview_ = readAgentSceneContacts_();
                    contactsRequested_ = true;
                }
                if (!contactsRequested_)
                    return;
                const auto width = ImGui::GetContentRegionAvail().x;
                const auto &fonts = context.theme.fonts;
                if (!contactReview_ || contactReview_->count > contactReview_->contacts.size() ||
                    !agentSceneContactsCurrent_(*contactReview_)) {
                    contactReview_.reset();
                    Ui::WrappedText(width, LocalizedText(locale, "xr_contacts_unavailable"), Theme::Muted(), fonts);
                    return;
                }
                const auto &review = *contactReview_;
                Ui::WrappedText(width,
                                std::format("{} {} · #{}", LocalizedText(locale, "xr_contacts_tick"), review.completedTick, review.object),
                                Theme::Muted(), fonts);
                if (review.count == 0)
                    Ui::WrappedText(width, LocalizedText(locale, "xr_contacts_empty"), Theme::Muted(), fonts);
                for (const auto &contact : std::span{review.contacts}.first(review.count))
                    Ui::WrappedText(width,
                                    LocalizedText(locale, ContactTransitionKey(contact.kind)) + " #" + std::to_string(contact.otherObject),
                                    Theme::Text(), fonts);
            }

            std::function<std::optional<AgentSceneContactReview>()> readAgentSceneContacts_;
            std::function<bool(const AgentSceneContactReview &)> agentSceneContactsCurrent_;
            std::function<bool()> canReviewAgentSceneContacts_;
            std::optional<AgentSceneContactReview> contactReview_;
            bool contactsRequested_{};

            enum class BuildContextChoice {
                ActiveOutput,
                ActiveDiagnostics,
                CompletedOutput,
                CompletedDiagnostics
            };

            enum class SourcePickerMode {
                None,
                OpenTabs,
                SavedFile
            };

            struct PlainReplay final {
                std::string endpoint;
                std::string model;
                std::string prompt;
            };

            [[nodiscard]] bool Busy() const {
                return background_->Busy();
            }

            /** @brief Checks the common prerequisites for dispatch at the currently selected destination. */
            [[nodiscard]] bool CanRunTurn() const {
                return !Busy() && !patchCheckpoint_.Busy() && !awaitingCheckpoint_ && !history_.HasRecovery() && !endpoint_.empty() &&
                       !model_.empty();
            }

            /** @brief Enables composer actions only when a prompt has been entered. */
            [[nodiscard]] bool CanSendPrompt() const {
                return CanRunTurn() && !prompt_.empty();
            }

            void RevokeContext() noexcept {
                ResetEditPlan();
                textInput_.Reset();
                inputRouter_ = nullptr;
                if (contextLifetime_)
                    contextLifetime_->RequestCancellation();
                contextLifetime_.reset();
                contextPreview_.reset();
                sceneQueryReview_.reset();
                cloudReview_.reset();
                plainReplay_.reset();
                ClearResponse();
                activeSource_ = {};
                activeSourceRange_ = {};
                openSources_ = {};
                requestSourceReview_ = {};
                requestSourceReviewApply_ = {};
                requestSourceReviewUndo_ = {};
                sourceReviewTransaction_ = {};
                requestSourceReviewValidation_ = {};
                sourceReviewActionAudit_.reset();
                sourceApplyQueued_ = false;
                patchSource_ = {};
                patchReview_.reset();
                checkingFile_.reset();
                patchDiagnostics_.clear();
                patchDestination_.clear();
                patchDestinations_.clear();
                patchCheckpoint_.Abandon();
                captureSceneSelection_ = {};
                reviewAgentSceneReferences_ = {};
                readSelectedPlayReferences_ = {};
                canReviewSelectedPlayReferences_ = {};
                agentSceneReferencesCurrent_ = {};
                ResetPlaySelectionReview();
                ResetPointingReview();
                readAgentSceneContacts_ = {};
                agentSceneContactsCurrent_ = {};
                canReviewAgentSceneContacts_ = {};
                ResetContactReview();
                captureAgentViewport_ = {};
                takeAgentViewportReview_ = {};
                captureEditorDiagnostics_ = {};
                requestMcpAudit_ = {};
                sourcePicker_ = SourcePickerMode::None;
                selectedOpenFiles_.clear();
                projectFiles_.reset();
                projectReadIdentity_.clear();
                savedFilePath_.clear();
                buildOutput_ = nullptr;
                gameplayBuilds_ = nullptr;
                buildRoot_.clear();
                contextProject_.clear();
            }

            /** @brief Keeps the full localized action legible and preserves the stable navigation ID. */
            [[nodiscard]] bool ReviewButton(const ILocalizationService &locale, const char *key, ReviewButtonPresentation &presentation,
                                            const bool enabled = true, Ui::ButtonVariant variant = Ui::ButtonVariant::Secondary,
                                            const float inset = 0.0F) {
                const auto &visible = LocalizedText(locale, key);
                const auto &tokens = Theme::GetActiveTokens();
                const auto &metrics = DesignSystem::MetricsFor(tokens, Ui::ComponentSize::Medium);
                const float available = std::max(1.0F, ImGui::GetContentRegionAvail().x - 2.0F * inset);
                {
                    const Theme::ScopedTextStyle textStyle{nullptr, metrics.fontSize, Theme::FontPx::Sans};
                    const ReviewButtonPresentation::MeasureKey geometry{ImGui::GetFont(), ImGui::GetFontSize(), available,
                                                                        metrics.paddingX, metrics.paddingY,     metrics.minimumHeight};
                    if (geometry != presentation.geometry || visible != presentation.source) {
                        presentation.layout = Ui::MeasureWrappedButtonLabel(visible, key, available, metrics);
                        presentation.source = visible;
                        presentation.geometry = geometry;
                    }
                }
                const bool clicked = Ui::Button({.label = presentation.layout.label.c_str(),
                                                 .size = {0, presentation.layout.height / tokens.sizes.uiScale},
                                                 .variant = variant,
                                                 .enabled = enabled,
                                                 .style = {.width = Ui::StyleWidth::FillAvailable}});
                // At high DPI a wrapped action may be only partly in view after tab navigation.
                if (ImGui::IsItemFocused() && ImGui::GetIO().NavVisible && lastActionFocus_ != ImGui::GetItemID()) {
                    lastActionFocus_ = ImGui::GetItemID();
                    const auto top = ImGui::GetWindowPos().y;
                    if (ImGui::GetItemRectMin().y < top || ImGui::GetItemRectMax().y > top + ImGui::GetWindowHeight())
                        ImGui::SetScrollHereY(0.5F);
                }
                if (presentation.layout.label.find('\n') != std::string::npos &&
                    (ImGui::IsItemFocused() || ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)))
                    Ui::ShowTooltip(visible.c_str());
                return clicked;
            }

            /** @brief Reuses wrapped layout across repeated Source cards while preserving their existing ID scopes. */
            [[nodiscard]] bool SourceReviewButton(const ILocalizationService &locale, const SourceReviewAction action, const bool enabled) {
                constexpr std::array keys{
                    "source_patch_checkpoint_load", "source_patch_review",         "source_patch_accept_file",
                    "source_patch_reject_file",     "source_patch_accept_hunk",    "source_patch_reject_hunk",
                    "source_patch_previous_hunk",   "source_patch_next_hunk",      "source_patch_previous_text_page",
                    "source_patch_next_text_page",  "source_patch_hunks",          "source_patch_create_preview",
                    "source_patch_check_syntax",    "source_patch_check_cpp",      "source_patch_accept_all",
                    "source_patch_reject",          "source_patch_undo",           "source_patch_previous_file_page",
                    "source_patch_next_file_page",  "source_patch_find_conflict",  "source_patch_apply",
                    "source_patch_confirm_moves",   "source_patch_confirm_delete", "source_patch_confirm_rename",
                    "source_patch_checkpoint_save",
                };
                static_assert(keys.size() == static_cast<std::size_t>(SourceReviewAction::Count));
                const auto index = static_cast<std::size_t>(action);
                return ReviewButton(locale, keys[index], sourceReviewButtons_[index], enabled);
            }

            /** @brief Reuse wrapped labels across composer and attachment actions, including repeated file rows. */
            [[nodiscard]] bool Button(const ILocalizationService &locale, const char *key, const bool enabled,
                                      Ui::ButtonVariant variant = Ui::ButtonVariant::Secondary, const float inset = 0.0F) {
                auto action = buttonLabels_.find(key);
                if (action == buttonLabels_.end())
                    action = buttonLabels_.try_emplace(key).first;
                return ReviewButton(locale, key, action->second, enabled, variant, inset);
            }

            /** @brief Wraps section names at the actual dock edge, including scaled translations. */
            void Heading(const ILocalizationService &locale, const char *key, const Theme::Fonts &fonts) {
                ImGui::PushTextWrapPos(0.0F);
                Ui::SectionTitle(LocalizedText(locale, key).c_str(), fonts);
                ImGui::PopTextWrapPos();
            }

            /** @brief Keeps context actions in the composer window so keyboard and review IDs remain stable. */
            bool Section(const ILocalizationService &locale, const char *key) {
                auto *storage = ImGui::GetStateStorage();
                const auto id = ImGui::GetID(key);
                bool open = storage->GetBool(id);
                const auto &tokens = Theme::GetActiveTokens();
                const float inset = std::min(tokens.spacing.sidebarPaddingX * 1.5F, ImGui::GetContentRegionAvail().x * 0.16F);
                if (Button(locale, key, true, Ui::ButtonVariant::Secondary, inset)) {
                    open = !open;
                    storage->SetBool(id, open);
                }
                const auto min = ImGui::GetItemRectMin();
                const auto max = ImGui::GetItemRectMax();
                const float unit = std::min(tokens.sizes.uiScale, inset / 12.0F);
                const float x = min.x + inset * 0.65F;
                const float y = (min.y + max.y) * 0.5F;
                const auto color = Theme::U32(Theme::Muted());
                auto *draw = ImGui::GetWindowDrawList();
                draw->AddLine({x - 4 * unit, y}, {x + 4 * unit, y}, color, unit);
                if (!open)
                    draw->AddLine({x, y - 4 * unit}, {x, y + 4 * unit}, color, unit);
                return open;
            }

            /** @brief Tracks only the chat's own active text widgets. */
            bool DrawTextField(const char *id, std::string &value, const std::size_t capacity, const Theme::Fonts &fonts) {
                const bool changed = Ui::InputTextControl(id, value, capacity, fonts);
                textFieldActive_ |= ImGui::IsItemActive();
                return changed;
            }

            /** @brief Blocks workspace shortcuts only while the chat owns text input. */
            void UpdateTextInputFocus() {
                if (!textFieldActive_)
                    textInput_.Reset();
                else if (inputRouter_ && !textInput_.IsActive())
                    textInput_ = inputRouter_->PushContext(Input::InputContextId{"editor.local_agent.text"},
                                                           Input::InputContextKind::FocusedGuiWidget);
            }

            /** @brief Retires a displayed response and its usage and tool receipts together. */
            void ClearResponse() {
                response_.clear();
                visiblePrompt_.clear();
                sentFromComposer_ = false;
                modelUsage_.reset();
                sceneQuery_.reset();
            }

            /** @brief Only an unsettled tool in the submitted turn can still be revoked. */
            [[nodiscard]] bool CanRevokeSceneQuery() const {
                if (!sceneQuery_ || !submittedReference_ || submittedReference_->kind != AgentHistoryReferenceKind::ToolCall)
                    return false;
                const auto phase = sceneQuery_->phase.load(std::memory_order_relaxed);
                return phase == SceneQueryPhase::Idle || phase == SceneQueryPhase::Running;
            }

            /** @brief Presents the actual admitted scene query's phase in the current response. */
            void DrawSceneQueryActivity(const ILocalizationService &locale, const Theme::Fonts &fonts,
                                        EditorWorkspaceViewCommandData &command) {
                if (!sceneQuery_)
                    return;
                if (const auto *key = ScenePhaseKey(sceneQuery_->phase.load(std::memory_order_relaxed)))
                    Ui::WrappedText(ImGui::GetContentRegionAvail().x, LocalizedText(locale, key), Theme::Muted(), fonts);
                if (const auto audit = sceneQuery_->ReadAudit(); audit && requestMcpAudit_ && Button(locale, "scene_query_audit", true))
                    requestMcpAudit_(*audit, command);
            }

            /** @brief Switches the selected provider only when the local composer holds no active review. */
            void DrawProviderSelection(const ILocalizationService &locale) {
                if (providerPolicy_ == EditorModelProviderPolicy::LocalOnly) {
                    ImGui::TextWrapped("%s", LocalizedText(locale, "local_only").c_str());
                    return;
                }
                if (!cloudProfiles_)
                    return;
                const bool canSwitch = !Busy() && !awaitingCheckpoint_ && !history_.HasRecovery() && !ContextLocksComposer() &&
                                       !sceneQueryReview_ && !cloudReview_ && !editPlanOffer_ && !editPlan_;
                if (!Button(locale, cloudMode_ ? "cloud_use_local" : "cloud_use", canSwitch))
                    return;
                cloudMode_ = !cloudMode_;
                cloudProfileRead_ = false;
                cloudProfileAdmitted_ = false;
                models_.clear();
                selection_ = -1;
                status_ = nullptr;
                ClearResponse();
            }

            /** @brief Reports whether the available reference belongs to the exact configured endpoint. */
            bool CanReviewCloud() const {
                return cloudProfileAdmitted_ && cloudProfile_ && cloudEndpoint_ == cloudProfile_->endpoint;
            }

            /** @brief Serializes profile writes and credential resolution on the same worker lane. */
            template <typename Operation> void StartCloudProfile(Operation operation, const char *status) {
                try {
                    BackgroundTurn::Operation task{
                        [profiles = cloudProfiles_, operation = std::move(operation), status](std::stop_token) mutable {
                        return Reply{CloudProfileReply{operation(*profiles), status}};
                    }};
                    cloudProfileBusy_ = background_->Start(std::move(task));
                    status_ = cloudProfileBusy_ ? "cloud_profile_working" : "cloud_profile_failed";
                } catch (const std::bad_alloc &) {
                    status_ = "cloud_profile_failed";
                }
            }

            /** @brief Lifts a successful write into the same profile result used for loading. */
            static Result<std::optional<EditorCloudModelProfile>> UpdatedProfile(Result<EditorCloudModelProfile> profile) {
                using Outcome = Result<std::optional<EditorCloudModelProfile>>;
                if (profile.HasError())
                    return Outcome::Failure(profile.ErrorValue());
                return Outcome::Success(std::move(profile).Value());
            }

            /** @brief Enrolls only the explicitly requested clipboard value, using zeroizing application-owned memory. */
            void EnrollCloudCredential() {
                const auto value = CaptureClipboardText();
                if (value.empty() || std::ranges::any_of(value, [](const unsigned char byte) {
                    return byte <= 0x20 || byte >= 0x7f;
                })) {
                    status_ = "cloud_key_failed";
                    return;
                }
                try {
                    StartCloudProfile(
                        [expected = cloudProfile_, endpoint = cloudEndpoint_, model = cloudModel_,
                         key = Security::SecureBytes{std::as_bytes(std::span{value})}](EditorCloudModelProfileStore &store) mutable {
                        return UpdatedProfile(store.Enroll(expected, std::move(endpoint), std::move(model), std::move(key)));
                    },
                        "cloud_key_saved");
                } catch (const std::bad_alloc &) {
                    status_ = "cloud_key_failed";
                }
            }

            /** @brief Withdraws the key reference only after its exact backend entry has been revoked. */
            void RevokeCloudCredential() {
                StartCloudProfile([expected = *cloudProfile_](EditorCloudModelProfileStore &store) {
                    using Outcome = Result<std::optional<EditorCloudModelProfile>>;
                    const auto revoked = store.Revoke(expected);
                    return revoked.HasError() ? Outcome::Failure(revoked.ErrorValue()) : Outcome::Success(std::nullopt);
                }, "cloud_key_removed");
            }

            /** @brief Retains the selected model in the user profile without attempting a network request. */
            void RememberCloudModel() {
                StartCloudProfile([expected = *cloudProfile_, model = cloudModel_](EditorCloudModelProfileStore &store) mutable {
                    return UpdatedProfile(store.SelectModel(expected, std::move(model)));
                }, "cloud_model_saved");
            }

            /** @brief Pins the reviewed destination, reference, and payload before an explicit send decision. */
            void PrepareCloudReview(const bool discover) {
                if (!CanReviewCloud())
                    return;
                ModelProviderConfig config{.endpoint = cloudProfile_->endpoint,
                                           .credentialReference = std::string{cloudProfile_->credential.Value()}};
                std::optional<ModelRequest> request;
                if (!discover) {
                    request.emplace();
                    request->model = cloudModel_;
                    request->messages.push_back({.role = ModelRole::User, .text = cloudPrompt_});
                }
                cloudReview_.emplace(std::move(config), std::move(request));
                status_ = nullptr;
            }

            /** @brief Consumes the displayed review and transfers it to the existing cancellable worker owner. */
            void SendCloudReview() {
                auto reviewed = std::move(*cloudReview_);
                cloudReview_.reset();
                submittedPrompt_.reset();
                submittedReference_.reset();
                response_.clear();
                visiblePrompt_.clear();
                sentFromComposer_ = false;
                modelUsage_.reset();
                try {
                    const auto endpoint = reviewed.config.endpoint;
                    const auto requestId = reviewed.request ? ++turn_ : 0;
                    BackgroundTurn::Operation task{[review = std::move(reviewed), credentials = cloudProfiles_->Provider(),
                                                    turn = requestId](std::stop_token stop) mutable {
                        return RunCloudOperation(std::move(review), std::move(credentials), turn, stop);
                    }};
                    status_ = StartModelOperation(endpoint, std::move(task));
                    if (!status_) {
                        if (requestId != 0) {
                            visiblePrompt_ = cloudPrompt_;
                            sentFromComposer_ = true;
                        }
                        status_ = "cloud_working";
                    }
                } catch (const std::bad_alloc &) {
                    status_ = "failed";
                }
            }

            /** @brief Shows the exact endpoint, operation, and prompt before any authenticated request is queued. */
            void DrawCloudReview(const ILocalizationService &locale, const Theme::Fonts &fonts) {
                const auto show = [&](const std::string_view text) {
                    Ui::WrappedText(ImGui::GetContentRegionAvail().x, text, Theme::Text(), fonts);
                };
                show(LocalizedText(locale, cloudReview_->request ? "cloud_review_prompt" : "cloud_review_discovery"));
                show(cloudReview_->config.endpoint);
                if (cloudReview_->request) {
                    const auto &request = *cloudReview_->request;
                    show(request.model);
                    show(request.messages.front().text);
                    DrawModelRequestBudget(locale, request, AgentTurnLimits{});
                }
                if (Button(locale, "cloud_approve", !Busy()))
                    SendCloudReview();
                else if (Button(locale, "cloud_discard", true))
                    cloudReview_.reset();
            }

            /** @brief Presents the cloud-only composer and credentials without exposing local context or history actions. */
            void DrawCloud(const ILocalizationService &locale, const Theme::Fonts &fonts) {
                const auto show = [&](const std::string_view text) {
                    Ui::WrappedText(ImGui::GetContentRegionAvail().x, text, Theme::Text(), fonts);
                };
                if (!cloudProfileRead_ && !Busy()) {
                    cloudProfileRead_ = true;
                    StartCloudProfile([](EditorCloudModelProfileStore &store) {
                        return store.Load();
                    }, nullptr);
                }
                if (modelOpen_) {
                    ImGui::BeginDisabled(Busy() || cloudReview_ || !cloudProfileAdmitted_);
                    show(LocalizedText(locale, "cloud_endpoint"));
                    if (DrawTextField("##CloudEndpoint", cloudEndpoint_, 256, fonts)) {
                        models_.clear();
                        selection_ = -1;
                        ClearResponse();
                        status_ = nullptr;
                    }
                    if (Button(locale, "cloud_key_enroll", ValidCloudModelEndpoint(cloudEndpoint_)))
                        EnrollCloudCredential();
                    if (Button(locale, "cloud_key_revoke", cloudProfile_.has_value()))
                        RevokeCloudCredential();
                    if (Button(locale, "discover", CanReviewCloud()))
                        PrepareCloudReview(true);
                    show(LocalizedText(locale, "model"));
                    if (DrawTextField("##CloudModel", cloudModel_, 256, fonts))
                        selection_ = -1;
                    DrawAvailableModels(fonts, cloudModel_);
                    if (Button(locale, "cloud_model_save", CanReviewCloud() && !cloudModel_.empty() && cloudProfile_->model != cloudModel_))
                        RememberCloudModel();
                    ImGui::EndDisabled();
                }
                DrawSubmittedMessage(locale, fonts);
                if (cloudReview_)
                    DrawCloudReview(locale, fonts);
                if (Busy() && !cloudProfileBusy_ && Button(locale, "stop", background_->CanCancel()))
                    background_->Cancel();
                if (status_)
                    show(LocalizedText(locale, status_));
                if (!response_.empty()) {
                    Ui::WrappedText(ImGui::GetContentRegionAvail().x, LocalizedText(locale, "title"), Theme::Muted(), fonts);
                    show(response_);
                    DrawModelUsage(locale);
                }
            }

            /** @brief Displays known request bounds without treating bytes as token counts or billing. */
            void DrawModelRequestBudget(const ILocalizationService &locale, const ModelRequest &request,
                                        const AgentTurnLimits &limits) const {
                ImGui::TextWrapped("%s %zu", LocalizedText(locale, "message_utf8_bytes").c_str(), request.messages.front().text.size());
                const auto outputCap = std::min(request.maximumOutputTokens, limits.maximumOutputTokens);
                ImGui::TextWrapped("%s %u", LocalizedText(locale, "model_output_cap").c_str(), static_cast<unsigned>(outputCap));
            }

            /** @brief Projects only numbers reported by the provider for the completed final inference. */
            void DrawModelUsage(const ILocalizationService &locale) const {
                if (!modelUsage_)
                    return;
                const auto show = [&](const char *key, const std::optional<std::uint64_t> count) {
                    if (count)
                        ImGui::TextWrapped("%s %llu", LocalizedText(locale, key).c_str(), static_cast<unsigned long long>(*count));
                };
                show("model_input_tokens_reported", modelUsage_->inputTokens);
                show("model_output_tokens_reported", modelUsage_->outputTokens);
            }

            void DrawProvider(const ILocalizationService &locale, const Theme::Fonts &fonts) {
                Ui::WrappedText(ImGui::GetContentRegionAvail().x, LocalizedText(locale, "endpoint"), Theme::Text(), fonts);
                ImGui::BeginDisabled(Busy() || awaitingCheckpoint_ || history_.HasRecovery() || ContextLocksComposer() ||
                                     sceneQueryReview_ || editPlanOffer_ || editPlan_);
                if (DrawTextField("##Endpoint", endpoint_, 256, fonts)) {
                    models_.clear();
                    selection_ = -1;
                    ClearResponse();
                    patchReview_.reset();
                    patchDestination_.clear();
                    patchDestinations_.clear();
                    status_ = nullptr;
                }
                if (Button(locale, "discover", !Busy() && !endpoint_.empty()))
                    static_cast<void>(Start(std::nullopt));
                Ui::WrappedText(ImGui::GetContentRegionAvail().x, LocalizedText(locale, "model"), Theme::Text(), fonts);
                if (DrawTextField("##Model", model_, 256, fonts))
                    selection_ = -1;
                DrawAvailableModels(fonts, model_);
                ImGui::EndDisabled();
            }

            void DrawAvailableModels(const Theme::Fonts &fonts, std::string &destination) {
                if (models_.empty())
                    return;
                std::array<const char *, 64> labels{};
                for (std::size_t index = 0; index < models_.size(); ++index)
                    labels[index] = models_[index].id.c_str();
                if (Ui::ComboControl("##AvailableModels", &selection_, labels.data(), static_cast<int>(models_.size()), fonts) &&
                    selection_ >= 0 && static_cast<std::size_t>(selection_) < models_.size())
                    destination = models_[static_cast<std::size_t>(selection_)].id;
            }

            /** @brief Admits only an owner-issued, calibrated Edit source with revocable lifetime. */
            std::optional<EditorImmersiveEditSource> ReadEditSource() const {
                if (!editPlanning_.readSource || !editPlanning_.planningSession || !captureSceneSelection_)
                    return std::nullopt;
                auto source = editPlanning_.readSource();
                if (!source || !source->world.IsValid() || source->world.session != source->session || !source->capabilities.IsValid() ||
                    source->lifetime == CancellationToken{} || source->lifetime.IsCancellationRequested())
                    return std::nullopt;
                return source;
            }

            /** @brief Checks both owner-lane sources without retaining a session pointer on the worker. */
            bool EditPlanningCurrent(const EditorImmersiveEditSource &source, const WorkspaceMcpSessionKey session) const {
                if (ReadEditSource() != source)
                    return false;
                const auto *current = editPlanning_.planningSession();
                return current && current->SessionKey() == session;
            }

            /** @brief Revokes only the dedicated plan and any viewport review that borrowed its consent. */
            void ResetEditPlan() noexcept {
                if (editPlan_) {
                    editPlan_->approval.RequestCancellation();
                    if (!editPlan_->review && !editPlan_->staged)
                        background_->Cancel();
                }
                if (editPlanContext_)
                    editPlanContext_->Revoke();
                editPlan_.reset();
                editPlanOffer_.reset();
                editPlanRevisionConflict_.reset();
            }

            /** @brief Withdraws approval first, then explains a confirmed same-session authored revision advance. */
            void RetireStaleEditPlan() {
                InspectionSceneRevision base;
                WorkspaceMcpSessionKey session;
                const bool awaitingPlan = editPlan_ && !editPlan_->staged && !editPlan_->review;
                if (editPlanOffer_) {
                    base = {editPlanOffer_->scene.documentEpoch, editPlanOffer_->scene.documentRevision};
                    session = editPlanOffer_->session;
                } else if (editPlan_ && !editPlan_->staged) {
                    const auto &identity = editPlan_->context.Identity();
                    base = {identity.documentOpening, identity.documentRevision};
                    session = identity.commandSession;
                }
                ResetEditPlan();
                status_ = "context_stale";
                if (!session.principal || !sceneCount_ || !contextLifetime_ || contextProject_.empty())
                    return;
                const auto attachment = contextLifetime_->Token();
                const auto current = sceneCount_();
                if (attachment.IsCancellationRequested() || !current || current->documentEpoch != base.epoch ||
                    current->documentRevision <= base.revision)
                    return;
                const auto *participant = editPlanning_.planningSession();
                if (attachment.IsCancellationRequested() || !participant || participant->SessionKey() != session)
                    return;
                if (awaitingPlan)
                    background_->Abandon();
                editPlanRevisionConflict_.emplace(base.revision, current->documentRevision);
                status_ = "xr_edit_plan_revision_conflict";
            }

            /** @brief Retires proposals when the viewport closes their review or the original authority is withdrawn. */
            void ReconcileEditPlan() {
                const bool offerRetired = editPlanOffer_ && (!editPlanOffer_->disclosure->IsCurrent() ||
                                                             !EditPlanningCurrent(editPlanOffer_->xr, editPlanOffer_->session));
                const bool planRetired = editPlan_ && (!editPlan_->context.IsCurrent() ||
                                                       !EditPlanningCurrent(editPlan_->xr, editPlan_->context.Identity().commandSession));
                if (offerRetired || planRetired) {
                    RetireStaleEditPlan();
                    return;
                }
                if (editPlan_ && editPlan_->staged && editPlan_->review) {
                    const auto turn = editPlan_->turn;
                    const bool pending = editPlan_->review->IsScenePreviewPending();
                    if (editPlan_ && editPlan_->turn == turn && !pending) {
                        ResetEditPlan();
                        status_ = nullptr;
                    }
                }
            }

            /** @brief Projects the same inert, session-bound tool definition used by the planner, without starting a turn. */
            std::shared_ptr<const McpPlanCatalog> EditPlanDisclosure(const WorkspaceMcpSessionKey session,
                                                                     const CancellationToken &lifetime) const {
                const auto *current = editPlanning_.planningSession();
                if (!current || current->SessionKey() != session)
                    return {};
                auto source = current->CapturePlanningSource();
                if (!source || source->project != contextProject_)
                    return {};
                const std::array tools{std::string{EditorSceneEditsTool}};
                auto catalog =
                    McpPlanCatalog::CaptureSession(std::move(source->tools), source->grants, tools, lifetime, std::move(source->isCurrent));
                if (!catalog || catalog->Tools().size() != 1)
                    return {};
                const auto &tool = catalog->Tools().front();
                // Use the provider's per-tool bounds. Never show a truncated definition as the complete request.
                if (tool.description.size() > 4096 || tool.parametersJson.empty() || tool.parametersJson.size() > (64U << 10U))
                    return {};
                return catalog;
            }

            /** @brief Captures the exact local prompt, tool source and Scene metadata for explicit approval. */
            void OfferEditPlan(const EditorImmersiveEditSource &source, const WorkspaceMcpSessionKey session) {
                const auto scene = captureSceneSelection_(AgentSceneSelectionPurpose::ImmersiveEdit);
                if (!scene || !contextLifetime_ || !EditPlanningCurrent(source, session)) {
                    status_ = "context_unavailable";
                    return;
                }
                auto consent = EditorLocalAgentContext::PrepareImmersiveEditScope(*scene, contextProject_, contextGeneration_,
                                                                                  contextLifetime_->Token(), turn_ + 1);
                if (consent.HasError()) {
                    status_ = "context_unavailable";
                    return;
                }
                ModelRequest request{.model = model_, .messages = {{.role = ModelRole::User, .text = prompt_}}};
                auto disclosure = EditPlanDisclosure(session, scene->lifetime);
                if (!disclosure) {
                    status_ = "xr_edit_plan_session_required";
                    return;
                }
                editPlanOffer_.emplace(source, session, *scene, std::move(consent).Value(), endpoint_, std::move(request),
                                       std::move(disclosure), LocalRetryDeadline());
                editPlanRevisionConflict_.reset();
                status_ = nullptr;
            }

            /** @brief Starts only the exact consented local inference, with the same budget as ordinary chat. */
            void SendEditPlan() {
                auto offer = std::move(*editPlanOffer_);
                editPlanOffer_.reset();
                if (!CanRunTurn() || !EditPlanningCurrent(offer.xr, offer.session) || !offer.disclosure->IsCurrent() ||
                    !offer.consent.Approve()) {
                    status_ = "context_stale";
                    return;
                }
                try {
                    auto pending = CaptureEditPlan(offer);
                    if (!pending) {
                        ResetEditPlan();
                        status_ = "context_unavailable";
                        return;
                    }
                    editPlan_->consent = std::make_shared<EditorLocalAgentContext>(std::move(offer.consent));
                    editPlan_->progress = std::make_shared<ImmersivePlanProgress>();
                    auto task = BackgroundTurn::Operation{[request = std::move(*pending), consent = editPlan_->consent,
                                                           progress = editPlan_->progress, endpoint = offer.endpoint,
                                                           serial = editPlan_->turn](const std::stop_token stop) mutable -> Reply {
                        ModelProviderConfig config{.endpoint = std::move(endpoint)};
                        config.enabledFeatures.bits |= static_cast<std::uint32_t>(ModelFeature::Tools);
                        auto model = CreateOllamaModelProvider(std::move(config));
                        auto context = consent->Dispatch(stop);
                        return EditPlanReply{serial, request.Plan(*model, serial, XrEditPlanLimits, {}, stop, &context, progress.get())};
                    }};
                    ClearResponse();
                    const auto dispatchedAt = SceneReviewClock::now();
                    status_ = StartModelOperation(offer.endpoint, std::move(task));
                    if (status_)
                        ResetEditPlan();
                    else
                        editPlan_->dispatchedAt = dispatchedAt;
                } catch (const std::exception &) {
                    ResetEditPlan();
                    status_ = "failed";
                }
            }

            /** @brief Binds approved model input to the current native Edit generation and exact MCP catalog. */
            std::optional<ImmersiveAgentRequest> CaptureEditPlan(EditPlanOffer &offer) {
                const auto *session = editPlanning_.planningSession();
                if (!session || session->SessionKey() != offer.session || offer.scene.objectCount > offer.scene.objects.size())
                    return std::nullopt;
                if (!editPlanContext_)
                    editPlanContext_.emplace();
                const auto serial = ++turn_;
                std::array<SceneSource::SceneObjectId, AgentSceneSelectionSnapshot::MaximumObjects> selected;
                for (std::size_t index = 0; index < offer.scene.objectCount; ++index)
                    selected[index] = {offer.scene.objects[index]};
                const auto lifetime = CancellationToken::AnyOf(offer.xr.lifetime, offer.scene.lifetime);
                const ImmersiveContextIdentity identity{.projectOpening = contextGeneration_,
                                                        .documentOpening = offer.scene.documentEpoch,
                                                        .documentRevision = offer.scene.documentRevision,
                                                        .xrSession = offer.xr.session,
                                                        .referenceSpace = offer.xr.world,
                                                        .user = offer.session.principal,
                                                        .conversation = serial,
                                                        .toolContext = serial,
                                                        .capabilities = offer.xr.capabilities,
                                                        .mode = ImmersiveAuthoringMode::Edit,
                                                        .planningAllowed = true,
                                                        .commandSession = offer.session};
                auto context = editPlanContext_->Publish(identity, std::span{selected}.first(offer.scene.objectCount), lifetime);
                if (!context)
                    return std::nullopt;
                editPlan_.emplace(serial, offer.xr, std::move(*context));
                const std::array tools{std::string{EditorSceneEditsTool}};
                const auto catalog =
                    editPlanContext_->CaptureMcpCatalog(editPlan_->context, *session, contextProject_, tools, editPlan_->approval.Token());
                if (!catalog)
                    return std::nullopt;
                return editPlanContext_->CaptureMcpPlan(editPlan_->context, std::move(offer.request), *catalog);
            }

            /** @brief Renders the reviewed payload with the exact provider and one allowed proposal tool. */
            void DrawEditPlanOffer(const ILocalizationService &locale, const Theme::Fonts &fonts) {
                auto &offer = *editPlanOffer_;
                const auto width = ImGui::GetContentRegionAvail().x;
                const auto field = [&](const char *key, const std::string_view value) {
                    Ui::WrappedText(width, LocalizedText(locale, key), Theme::Muted(), fonts);
                    Ui::WrappedText(width, value, Theme::Text(), fonts);
                };
                Ui::WrappedText(width, LocalizedText(locale, "xr_edit_plan_consent"), Theme::Text(), fonts);
                const bool destinationVisible = IsReviewableOllamaEndpoint(offer.endpoint);
                if (destinationVisible)
                    field("xr_edit_plan_destination", offer.endpoint);
                else
                    Ui::WrappedText(width, LocalizedText(locale, "xr_edit_plan_invalid_destination"), Theme::Text(), fonts);
                field("model", offer.request.model);
                const auto &tool = offer.disclosure->Tools().front();
                field("xr_edit_plan_allowed_tool", tool.name);
                field("xr_edit_plan_tool_description", tool.description);
                if (ReviewButton(locale, offer.showSchema ? "xr_edit_plan_hide_schema" : "xr_edit_plan_show_schema", editPlanSchemaButton_))
                    offer.showSchema = !offer.showSchema;
                if (offer.showSchema)
                    Ui::WrappedText(width, tool.parametersJson, Theme::Text(), fonts);
                const auto &scene = offer.scene;
                const auto revision = std::vformat(LocalizedText(locale, "xr_edit_plan_scene_revision"),
                                                   std::make_format_args(scene.documentEpoch, scene.documentRevision));
                Ui::WrappedText(width, revision, Theme::Text(), fonts);
                if (scene.objectCount == 0) {
                    Ui::WrappedText(width, LocalizedText(locale, "xr_edit_plan_no_selection"), Theme::Text(), fonts);
                } else {
                    std::string selected;
                    for (const auto id : std::span{scene.objects}.first(scene.objectCount))
                        std::format_to(std::back_inserter(selected), "{}#{}", selected.empty() ? "" : " · ", id);
                    field("xr_edit_plan_selection", selected);
                }
                std::size_t attachmentBytes{};
                for (const auto &item : offer.consent.Items()) {
                    field("xr_edit_plan_context_bytes", item.candidate.text);
                    attachmentBytes += item.candidate.text.size();
                }
                ImGui::TextWrapped("%s %zu", LocalizedText(locale, "xr_edit_plan_attachment_bytes").c_str(), attachmentBytes);
                field("prompt", offer.request.messages.front().text);
                DrawModelRequestBudget(locale, offer.request, XrEditPlanLimits);
                const auto planLimits =
                    std::vformat(LocalizedText(locale, "xr_edit_plan_limits"),
                                 std::make_format_args(XrEditPlanLimits.maximumRounds, XrEditPlanLimits.maximumToolCalls));
                Ui::WrappedText(width, planLimits, Theme::Muted(), fonts);
                const bool exhausted = DrawReviewQuotaExhaustion(locale);
                const bool delayed = DrawLocalRetryDelay(locale, fonts, offer.retryAt);
                const bool canSend = destinationVisible && !delayed && !exhausted && CanRunTurn();
                if (ReviewButton(locale, "xr_edit_plan_send", approveEditPlanButton_, canSend))
                    SendEditPlan();
            }

            /** @brief Localizes one typed operation with the proposed name or exact existing object ID. */
            std::string EditPlanImpactRow(const ILocalizationService &locale, const EditorScenePlanImpact::Entry &entry) {
                using enum EditorScenePlanImpact::Kind;
                switch (entry.kind) {
                    case Transform:
                        return std::vformat(LocalizedText(locale, "xr_edit_plan_transform"), std::make_format_args(entry.object));
                    case Rename:
                        return std::vformat(LocalizedText(locale, "xr_edit_plan_rename"), std::make_format_args(entry.object, entry.name));
                    case EnableLight:
                        return std::vformat(LocalizedText(locale, "xr_edit_plan_enable_light"), std::make_format_args(entry.object));
                    case DisableLight:
                        return std::vformat(LocalizedText(locale, "xr_edit_plan_disable_light"), std::make_format_args(entry.object));
                    case Remove:
                        return std::vformat(LocalizedText(locale, "xr_edit_plan_remove"), std::make_format_args(entry.object));
                    case Create:
                        return std::vformat(LocalizedText(locale, "xr_edit_plan_create"), std::make_format_args(entry.name));
                }
                return {};
            }

            /** @brief Formats a localized operand into storage reused for this plan's detail rows. */
            template <class... Values>
            void DrawEditPlanOperand(const ILocalizationService &locale, const Theme::Fonts &fonts, std::string &line, const char *key,
                                     const Values &...values) const {
                line.clear();
                std::vformat_to(std::back_inserter(line), LocalizedText(locale, key), std::make_format_args(values...));
                Ui::WrappedText(ImGui::GetContentRegionAvail().x, line, Theme::Text(), fonts);
            }

            /** @brief Shows requested local operands before the workspace prepares the effective viewport review. */
            void DrawEditPlanOperands(const ILocalizationService &locale, const Theme::Fonts &fonts, std::string &line,
                                      const EditorScenePlanImpact::Entry &entry) const {
                if (!entry.proposedLocalPose)
                    return;
                const auto &[position, rotation, scale] = *entry.proposedLocalPose;
                DrawEditPlanOperand(locale, fonts, line, "xr_edit_plan_local_position", position.x, position.y, position.z);
                DrawEditPlanOperand(locale, fonts, line, "xr_edit_plan_local_rotation", rotation.x, rotation.y, rotation.z, rotation.w);
                DrawEditPlanOperand(locale, fonts, line, "xr_edit_plan_local_scale", scale.x, scale.y, scale.z);
                if (entry.primitive) {
                    DrawEditPlanOperand(locale, fonts, line, "xr_edit_plan_create_mesh", locale.Get("editor", *entry.primitive));
                } else if (entry.kind == EditorScenePlanImpact::Kind::Create) {
                    Ui::WrappedText(ImGui::GetContentRegionAvail().x, LocalizedText(locale, "xr_edit_plan_create_empty"), Theme::Text(),
                                    fonts);
                }
            }

            /** @brief Uses the captured worker phase times without estimating provider billing or processing. */
            void DrawEditPlanTiming(const ILocalizationService &locale, const Theme::Fonts &fonts,
                                    const std::optional<AgentPlanTiming> &timing) const {
                if (!timing)
                    return;
                DrawEditPlanTime(locale, fonts, "xr_edit_plan_inference_ms",
                                 std::chrono::duration_cast<std::chrono::milliseconds>(timing->inference).count());
                if (timing->toolInspection)
                    DrawEditPlanTime(locale, fonts, "xr_edit_plan_tool_inspection_ms",
                                     std::chrono::duration_cast<std::chrono::milliseconds>(*timing->toolInspection).count());
            }

            /** @brief Wraps an exact elapsed duration within the active editor layout. */
            void DrawEditPlanTime(const ILocalizationService &locale, const Theme::Fonts &fonts, const char *key,
                                  const std::int64_t elapsed) const {
                const auto text = std::vformat(LocalizedText(locale, key), std::make_format_args(elapsed));
                Ui::WrappedText(ImGui::GetContentRegionAvail().x, text, Theme::Muted(), fonts);
            }

            /** @brief Presents only current typed impact before the separate viewport review. */
            void DrawEditPlanResult(const ILocalizationService &locale, const Theme::Fonts &fonts) {
                auto &state = *editPlan_;
                const auto width = ImGui::GetContentRegionAvail().x;
                const auto *draft = state.review ? state.review->ReadSceneProposal(state.context) : nullptr;
                if (!draft || !state.impact) {
                    const bool pending = !state.staged && state.dispatchedAt && Busy();
                    const char *status = "xr_edit_plan_unavailable";
                    if (state.staged)
                        status = "xr_edit_plan_staged";
                    else if (pending)
                        status = state.progress->CurrentPhase() == ImmersivePlanProgress::Phase::InspectingProposal
                                     ? "xr_edit_plan_inspecting"
                                     : "xr_edit_plan_pending";
                    Ui::WrappedText(width, LocalizedText(locale, status), Theme::Text(), fonts);
                    if (state.staged && state.previewPreparation) {
                        DrawEditPlanTiming(locale, fonts, state.stagedTiming);
                        DrawEditPlanTime(locale, fonts, "xr_edit_plan_preview_preparation_ms", state.previewPreparation->count());
                    } else if (pending) {
                        const auto elapsed =
                            std::chrono::duration_cast<std::chrono::seconds>(SceneReviewClock::now() - *state.dispatchedAt);
                        DrawEditPlanTime(locale, fonts, "xr_edit_plan_elapsed_seconds", elapsed.count());
                    } else if (state.review && state.review->Status() != AgentTurnStatus::Completed) {
                        DrawEditPlanTiming(locale, fonts, state.review->ReadTiming(state.context));
                    }
                    return;
                }
                Ui::WrappedText(width, LocalizedText(locale, "xr_edit_plan_impact"), Theme::Text(), fonts);
                DrawEditPlanTiming(locale, fonts, draft->timing);
                if (state.previewPreparation)
                    DrawEditPlanTime(locale, fonts, "xr_edit_plan_preview_preparation_ms", state.previewPreparation->count());
                if (state.impact->changesPlacementOrRemovesObjects)
                    Ui::WrappedText(width, LocalizedText(locale, "xr_edit_plan_spatial_warning"), Theme::ConsoleWarning(), fonts);
                if (state.impact->changesCamera)
                    Ui::WrappedText(width, LocalizedText(locale, "xr_edit_plan_camera_warning"), Theme::ConsoleWarning(), fonts);
                for (const auto &entry : state.impact->entries) {
                    Ui::WrappedText(width, EditPlanImpactRow(locale, entry), Theme::Text(), fonts);
                    DrawEditPlanOperands(locale, fonts, state.operandLine, entry);
                }
                if (!draft->draft->text.empty()) {
                    Ui::WrappedText(width, LocalizedText(locale, "xr_edit_plan_model_summary"), Theme::Muted(), fonts);
                    Ui::WrappedText(width, draft->draft->text, Theme::Text(), fonts);
                }
                if (ReviewButton(locale, "xr_edit_plan_stage", openEditPlanPreviewButton_)) {
                    const auto turn = state.turn;
                    const auto context = state.context;
                    const auto timing = draft->timing;
                    auto review = std::move(*state.review);
                    state.review.reset();
                    const auto started = SceneReviewClock::now();
                    const auto opened = review.StageScenePreview(context);
                    const auto duration = std::chrono::duration_cast<std::chrono::milliseconds>(SceneReviewClock::now() - started);
                    if (!editPlan_ || editPlan_->turn != turn)
                        return;
                    editPlan_->review.emplace(std::move(review));
                    editPlan_->previewPreparation = duration;
                    editPlan_->staged = opened.HasValue();
                    if (editPlan_->staged)
                        editPlan_->stagedTiming = timing;
                    else
                        status_ = "xr_edit_plan_unavailable";
                }
            }

            /** @brief Owns the composer only while one explicitly requested Edit review is active. */
            bool DrawEditPlanning(const ILocalizationService &locale, const Theme::Fonts &fonts) {
                if (editPlanOffer_ || editPlan_) {
                    const bool dismissed = editPlanOffer_ ? ReviewButton(locale, "xr_edit_plan_deny", declineEditPlanButton_)
                                                          : ReviewButton(locale, "xr_edit_plan_dismiss", cancelEditPlanButton_);
                    if (dismissed) {
                        ResetEditPlan();
                        status_ = nullptr;
                        return true;
                    }
                    if (editPlanOffer_)
                        DrawEditPlanOffer(locale, fonts);
                    else
                        DrawEditPlanResult(locale, fonts);
                    return true;
                }
                const auto source = ReadEditSource();
                if (!source)
                    return false;
                const auto *session = editPlanning_.planningSession();
                if (!session) {
                    Ui::WrappedText(ImGui::GetContentRegionAvail().x, LocalizedText(locale, "xr_edit_plan_session_required"),
                                    Theme::Muted(), fonts);
                    return false;
                }
                if (ReviewButton(locale, "xr_edit_plan_offer", offerEditPlanButton_,
                                 CanSendPrompt() && turn_ != (std::numeric_limits<std::uint64_t>::max)())) {
                    OfferEditPlan(*source, session->SessionKey());
                    return true;
                }
                return false;
            }

            void DrawSendActions(const ILocalizationService &locale, const Theme::Fonts &fonts) {
                if (sceneQueryReview_) {
                    DrawSceneQueryReview(locale, fonts);
                    return;
                }
                if (contextPreview_) {
                    DrawContextReview(locale, fonts);
                    return;
                }
                if (sourcePicker_ == SourcePickerMode::OpenTabs) {
                    DrawSourcePicker(locale, fonts);
                    return;
                }
                if (sourcePicker_ == SourcePickerMode::SavedFile) {
                    DrawSavedFilePicker(locale, fonts);
                    return;
                }
                if (DrawEditPlanning(locale, fonts))
                    return;
                const bool ready = CanSendPrompt();

                if (!visiblePrompt_.empty() && !Busy() && DrawRegenerate(locale))
                    return;
                if (!toolsOpen_)
                    return;
                if (Button(locale, "history_recovery_offer", ready && history_.CanReviewRecovery())) {
                    awaitingCheckpoint_ = history_.ReviewRecoveryPrompt(prompt_);
                    return;
                }
                ImGui::Separator();
                Heading(locale, "section_context", fonts);
                if (Section(locale, "section_sources") && DrawSourceContextActions(locale, ready))
                    return;
                if (Section(locale, "section_build") &&
                    (DrawBuildContextActions(locale, ready) || DrawEditorDiagnosticsAction(locale, ready)))
                    return;
                if (Section(locale, "section_clipboard") && DrawClipboardActions(locale, ready))
                    return;
                if (Section(locale, "section_scene"))
                    DrawSceneActions(locale, ready);
            }

            /** @brief Offers explicit Scene evidence or a separately scoped scene count tool. */
            void DrawSceneActions(const ILocalizationService &locale, const bool ready) {
                const bool contextReady = ready && contextLifetime_ && !contextProject_.empty();
                if (ReviewButton(locale, "context_scene_selection_offer", sceneSelectionButton_, contextReady && captureSceneSelection_)) {
                    PrepareSceneSelectionReview(captureSceneSelection_(AgentSceneSelectionPurpose::SelectedObjects),
                                                "context_scene_selection_unavailable");
                    return;
                }
                if (captureAgentViewport_ && ReviewButton(locale, "context_viewport_offer", viewportReviewButton_, contextReady)) {
                    PrepareViewportReview(captureAgentViewport_(AgentViewportComponents::None), AgentViewportComponents::None);
                    return;
                }
                const auto scene = sceneCount_ && !contextProject_.empty() ? sceneCount_() : std::nullopt;
                if (scene && ReviewButton(locale, "scene_query_review", sceneQueryButton_, ready))
                    sceneQueryReview_ = SceneQueryReview{*scene, contextGeneration_, SceneReviewClock::now() + std::chrono::minutes{1},
                                                         LocalRetryDeadline()};
            }

            /** @brief Displays only host-defined tool details and flushes a stale or denied preview before dispatch. */
            void DrawSceneQueryReview(const ILocalizationService &locale, const Theme::Fonts &fonts) {
                const auto review = *sceneQueryReview_;
                const auto scene = sceneCount_ ? sceneCount_() : std::nullopt;
                if (review.expires <= SceneReviewClock::now() || review.projectGeneration != contextGeneration_ ||
                    scene != std::optional{review.scene}) {
                    sceneQueryReview_.reset();
                    status_ = "context_stale";
                    return;
                }
                const auto width = ImGui::GetContentRegionAvail().x;
                Ui::WrappedText(width, LocalSceneCountTool, Theme::Text(), fonts);
                const bool destinationVisible = IsReviewableOllamaEndpoint(endpoint_);
                if (destinationVisible) {
                    Ui::WrappedText(width, LocalizedText(locale, "endpoint"), Theme::Muted(), fonts);
                    Ui::WrappedText(width, endpoint_, Theme::Text(), fonts);
                } else {
                    Ui::WrappedText(width, LocalizedText(locale, "xr_edit_plan_invalid_destination"), Theme::Text(), fonts);
                }
                Ui::WrappedText(width, LocalizedText(locale, "model"), Theme::Muted(), fonts);
                Ui::WrappedText(width, model_, Theme::Text(), fonts);
                Ui::WrappedText(width, LocalizedText(locale, "scene_query_arguments"), Theme::Muted(), fonts);
                Ui::WrappedText(width, LocalizedText(locale, "scene_query_scope") + " " + contextProject_, Theme::Muted(), fonts);
                Ui::WrappedText(width, LocalizedText(locale, "scene_query_impact"), Theme::Muted(), fonts);
                Ui::WrappedText(width, LocalizedText(locale, "scene_count") + " " + std::to_string(review.scene.count), Theme::Text(),
                                fonts);
                const bool exhausted = DrawReviewQuotaExhaustion(locale);
                const bool delayed = DrawLocalRetryDelay(locale, fonts, review.retryAt);
                if (ReviewButton(locale, "ask_with_scene_count", sendSceneCountButton_,
                                 destinationVisible && !delayed && !exhausted && CanSendPrompt())) {
                    sceneQueryReview_.reset();
                    Send(prompt_, review.scene.count);
                    return;
                }
                if (ReviewButton(locale, "scene_query_deny", denySceneCountButton_)) {
                    sceneQueryReview_.reset();
                    status_ = "scene_query_denied";
                }
            }

            /** @brief Offers the last plain prompt again only at its exact prior destination. */
            bool DrawRegenerate(const ILocalizationService &locale) {
                if (!plainReplay_)
                    return false;
                const bool sameDestination = plainReplay_->endpoint == endpoint_ && plainReplay_->model == model_;
                if (!Button(locale, "regenerate", sameDestination && CanRunTurn()))
                    return false;
                Send(plainReplay_->prompt);
                sentFromComposer_ = false;
                return true;
            }

            /** @brief Opens a query for the active graph only after an explicit editor action. */
            bool DrawEditorDiagnosticsAction(const ILocalizationService &locale, const bool ready) {
                const bool enabled = ready && captureEditorDiagnostics_ && contextLifetime_ && !contextProject_.empty();
                if (!Button(locale, "context_editor_diagnostics_offer", enabled))
                    return false;
                StartEditorDiagnosticsReview();
                return true;
            }

            /** @brief Transfers only an owned Problems capture into the authenticated MCP worker. */
            void StartEditorDiagnosticsReview() {
                constexpr auto Unavailable = "context_editor_diagnostics_unavailable";
                try {
                    if (auto capture = captureEditorDiagnostics_()) {
                        Platform::ProjectReadContext project{contextProject_, contextGeneration_, contextLifetime_->Token(),
                                                             std::chrono::steady_clock::now() + std::chrono::minutes{5}};
                        BackgroundTurn::Operation task{[snapshot = std::move(*capture), project = std::move(project),
                                                        requestId = turn_ + 1](std::stop_token stop) mutable -> Reply {
                            return ContextReview{EditorLocalAgentContext::
                                                     PrepareEditorDiagnostics(std::move(snapshot), std::move(project), requestId,
                                                                              Platform::CreateNativeSecureRandomSource(), stop),
                                                 "context_editor_diagnostics_unavailable"};
                        }};
                        if (background_->Start(std::move(task))) {
                            status_ = "context_editor_diagnostics_reading";
                            return;
                        }
                    }
                } catch (const std::bad_alloc &) {
                    // Preparing the bounded worker inputs may allocate.
                }
                status_ = Unavailable;
            }

            /** @brief Keeps clipboard reads behind one of the two explicit attachment choices. */
            bool DrawClipboardActions(const ILocalizationService &locale, const bool ready) {
                const bool enabled = ready && contextLifetime_ && !contextProject_.empty();
                if (Button(locale, "context_clipboard_note", enabled)) {
                    PrepareClipboardReview(AgentContextAttachmentKind::Note);
                    return true;
                }
                if (Button(locale, "context_clipboard_report", enabled)) {
                    PrepareClipboardReview(AgentContextAttachmentKind::Report);
                    return true;
                }
                return false;
            }

            /** @brief Freezes the selected clipboard bytes for redaction and one-request consent on the editor lane. */
            void PrepareClipboardReview(const AgentContextAttachmentKind kind) {
                auto prepared =
                    EditorLocalAgentContext::PrepareClipboardAttachment(kind, CaptureClipboardText(), contextProject_, contextGeneration_,
                                                                        contextLifetime_->Token(), turn_ + 1);
                if (prepared.HasError()) {
                    status_ = "context_clipboard_unavailable";
                    return;
                }
                contextPreview_.emplace(std::move(prepared).Value());
                status_ = nullptr;
            }

            /** @brief Retires the prior scope even if the owner cannot supply the newly requested evidence. */
            void PrepareViewportReview(const std::optional<AgentSceneSelectionSnapshot> &snapshot, AgentViewportComponents requested) {
                contextPreview_.reset();
                const bool wantsTransforms = requested == AgentViewportComponents::LocalTransforms;
                if (!snapshot || !snapshot->viewport || (snapshot->transformCount != 0) != wantsTransforms) {
                    status_ = "context_viewport_unavailable";
                    return;
                }
                PrepareSceneSelectionReview(snapshot, "context_viewport_unavailable");
            }

            /** @brief Requests only the current bounded scene selection from the workspace owner. */
            void PrepareSceneSelectionReview(const std::optional<AgentSceneSelectionSnapshot> &snapshot, const char *unavailable) {
                if (!snapshot) {
                    status_ = unavailable;
                    return;
                }
                auto prepared = EditorLocalAgentContext::PrepareSceneSelection(*snapshot, contextProject_, contextGeneration_,
                                                                               contextLifetime_->Token(), turn_ + 1);
                if (prepared.HasError()) {
                    status_ = unavailable;
                    return;
                }
                contextPreview_.emplace(std::move(prepared).Value());
                status_ = nullptr;
            }

            /** @brief Lets an offered viewport preview coexist with a prompt composed after opening it. */
            bool ContextLocksComposer() const noexcept {
                return contextPreview_ && !contextPreview_->Viewport();
            }

            /** @brief Adopts an explicit viewport action on the editor lane, without sending a turn. */
            void ReviewOfferedViewport() {
                if (!takeAgentViewportReview_ || Busy() || contextPreview_ || sceneQueryReview_ || awaitingCheckpoint_ || editPlanOffer_ ||
                    editPlan_)
                    return;
                if (auto offered = takeAgentViewportReview_())
                    PrepareViewportReview(offered, AgentViewportComponents::None);
            }

            /** @brief Offers the independent active-tab, active-range and open-file selections. */
            bool DrawSourceContextActions(const ILocalizationService &locale, const bool ready) {
                const bool enabled = ready && contextLifetime_ && !contextProject_.empty();
                if (Button(locale, "context_offer", enabled && activeSource_)) {
                    PrepareSourceReview(false);
                    return true;
                }
                if (Button(locale, "context_range_offer", enabled && activeSourceRange_)) {
                    PrepareSourceReview(true);
                    return true;
                }
                if (Button(locale, "context_file_offer", enabled && openSources_)) {
                    sourcePage_ = 0;
                    selectedOpenFiles_.clear();
                    retiredSourceChoices_ = false;
                    sourcePicker_ = SourcePickerMode::OpenTabs;
                    return true;
                }
                if (Button(locale, "context_saved_file_offer", enabled && projectFiles_ && !projectReadIdentity_.empty())) {
                    sourcePicker_ = SourcePickerMode::SavedFile;
                    return true;
                }
                return false;
            }

            /** @brief Shows the project-relative path and binds the row to the displayed workspace and source revision. */
            void DrawOpenSourceRow(const ILocalizationService &locale, const SourceDocumentSnapshot &source) {
                const auto identity = source.Identity();
                constexpr std::size_t MaximumHexDigits = 2 * sizeof(std::uint64_t);
                std::array<char, 3 * MaximumHexDigits + 2> rowId;
                const auto id = std::format_to_n(rowId.data(), rowId.size(), "{:x}/{:x}/{:x}", contextGeneration_,
                                                 identity.instance.Value(), source.Revision());
                const auto &path = identity.key.source.Value();
                ImGui::PushID(rowId.data(), id.out);
                ImGui::PushTextWrapPos(0);
                ImGui::TextUnformatted(path.data(), path.data() + path.size());
                ImGui::PopTextWrapPos();
                const auto selected = std::ranges::find_if(selectedOpenFiles_, [&](const auto &file) {
                    return file.Identity().instance == identity.instance;
                });
                if (selected != selectedOpenFiles_.end()) {
                    if (Button(locale, "context_file_remove", true))
                        selectedOpenFiles_.erase(selected);
                } else if (Button(locale, "context_file_add",
                                  selectedOpenFiles_.size() < Security::AgentPolicyLimits{}.maximumContextItems)) {
                    selectedOpenFiles_.push_back(source);
                }
                ImGui::PopID();
            }

            /** @brief Browses existing workspace snapshots without opening files or changing the active tab. */
            void DrawSourcePicker(const ILocalizationService &locale, const Theme::Fonts &fonts) {
                constexpr std::size_t PageSize = 5;
                const auto sources = openSources_();
                if (std::erase_if(selectedOpenFiles_, [&](const SourceDocumentSnapshot &selected) {
                    return !selected.IsCurrent() || std::ranges::none_of(sources, [&](const auto &open) {
                        return open.SharesStateWith(selected);
                    });
                }))
                    retiredSourceChoices_ = true;
                if (retiredSourceChoices_)
                    Ui::WrappedText(ImGui::GetContentRegionAvail().x, LocalizedText(locale, "context_file_selection_retired"),
                                    Theme::Text(), fonts);
                if (sources.empty()) {
                    ImGui::TextWrapped("%s", LocalizedText(locale, "context_file_empty").c_str());
                } else {
                    const auto lastPage = (sources.size() - 1) / PageSize;
                    sourcePage_ = std::min(sourcePage_, lastPage);
                    const auto remaining = sources.subspan(sourcePage_ * PageSize);
                    for (const auto &source : remaining.first(std::min(remaining.size(), PageSize))) {
                        if (source.IsCurrent())
                            DrawOpenSourceRow(locale, source);
                    }
                    if (Button(locale, "context_file_previous", sourcePage_ > 0))
                        --sourcePage_;
                    if (Button(locale, "context_file_next", sourcePage_ < lastPage))
                        ++sourcePage_;
                }
                if (Button(locale, "context_files_preview", !selectedOpenFiles_.empty() && CanSendPrompt())) {
                    PrepareOpenFileReview();
                    return;
                }
                if (Button(locale, "context_cancel", true)) {
                    selectedOpenFiles_.clear();
                    sourcePicker_ = SourcePickerMode::None;
                }
            }

            /** @brief Offers one inseparable consent review for the explicitly selected file snapshots. */
            void PrepareOpenFileReview() {
                sourcePicker_ = SourcePickerMode::None;
                auto prepared = EditorLocalAgentContext::PrepareOpenFiles(std::exchange(selectedOpenFiles_, {}), contextProject_,
                                                                          contextGeneration_, contextLifetime_->Token(), turn_ + 1);
                if (prepared.HasError()) {
                    status_ = "context_file_unavailable";
                    return;
                }
                contextPreview_.emplace(std::move(prepared).Value());
                status_ = nullptr;
            }

            /** @brief Selects one saved relative path without inspecting or opening any editor tab. */
            void DrawSavedFilePicker(const ILocalizationService &locale, const Theme::Fonts &fonts) {
                ImGui::TextWrapped("%s", LocalizedText(locale, "context_saved_file_path").c_str());
                static_cast<void>(DrawTextField("##SavedProjectFile", savedFilePath_, 256, fonts));
                if (Button(locale, "context_file_select", !savedFilePath_.empty() && CanSendPrompt())) {
                    sourcePicker_ = SourcePickerMode::None;
                    StartSavedFileReview();
                    return;
                }
                if (Button(locale, "context_cancel", true))
                    sourcePicker_ = SourcePickerMode::None;
            }

            /** @brief Reads only after explicit selection, using the same cancelled-on-detach worker slot as inference. */
            void StartSavedFileReview() {
                try {
                    const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes{5};
                    Platform::ProjectReadContext project{projectReadIdentity_, 1, contextLifetime_->Token(), deadline};
                    BackgroundTurn::Operation task{[files = projectFiles_, path = savedFilePath_, project = std::move(project),
                                                    requestId = turn_ + 1](std::stop_token stop) mutable -> Reply {
                        return ContextReview{EditorLocalAgentContext::PrepareSavedFile(std::move(files), path, std::move(project),
                                                                                       requestId, stop),
                                             "context_saved_file_unavailable"};
                    }};
                    if (background_->Start(std::move(task))) {
                        status_ = "context_saved_file_reading";
                        return;
                    }
                } catch (const std::bad_alloc &) {
                    // Copying the owned worker inputs may allocate.
                }
                status_ = "context_saved_file_unavailable";
            }

            void PrepareSourceReview(const bool selectedRange) {
                SourceDocumentSnapshot active;
                SourceContextRange range;
                const bool available = selectedRange ? activeSourceRange_(active, range) : activeSource_(active);
                if (!available) {
                    status_ = selectedRange ? "context_range_unavailable" : "context_unavailable";
                    return;
                }
                PrepareSourceSnapshot(std::move(active), selectedRange ? std::optional{range} : std::nullopt);
            }

            void PrepareSourceSnapshot(SourceDocumentSnapshot source, const std::optional<SourceContextRange> range) {
                auto prepared = EditorLocalAgentContext::Prepare(std::move(source), contextProject_, contextGeneration_,
                                                                 contextLifetime_->Token(), turn_ + 1, range);
                if (prepared.HasError()) {
                    status_ = "context_unavailable";
                    return;
                }
                contextPreview_.emplace(std::move(prepared).Value());
                status_ = nullptr;
            }

            /** @brief Offers distinct explicit selections over the same committed project. */
            bool DrawBuildContextActions(const ILocalizationService &locale, const bool ready) {
                const bool enabled =
                    ready && buildOutput_ && gameplayBuilds_ && !buildRoot_.empty() && contextLifetime_ && !contextProject_.empty();
                if (Button(locale, "context_build_offer", enabled)) {
                    PrepareBuildReview(BuildContextChoice::ActiveOutput, "context_build_unavailable");
                    return true;
                }
                if (Button(locale, "context_active_build_diagnostics_offer", enabled)) {
                    PrepareBuildReview(BuildContextChoice::ActiveDiagnostics, "context_active_build_diagnostics_unavailable");
                    return true;
                }
                if (Button(locale, "context_completed_build_offer", enabled)) {
                    PrepareBuildReview(BuildContextChoice::CompletedOutput, "context_completed_build_unavailable");
                    return true;
                }
                if (Button(locale, "context_build_diagnostics_offer", enabled)) {
                    PrepareBuildReview(BuildContextChoice::CompletedDiagnostics, "context_build_diagnostics_unavailable");
                    return true;
                }
                return false;
            }

            /** @brief Resolves the separately selected active or terminal operation within the committed project. */
            std::optional<OperationId> BuildOperation(const BuildContextChoice choice) const {
                if (choice == BuildContextChoice::CompletedOutput || choice == BuildContextChoice::CompletedDiagnostics)
                    return gameplayBuilds_->QueryLatestCompletedOutput(buildRoot_);
                const auto build = gameplayBuilds_->QueryActiveProject(buildRoot_);
                return build ? build->operationId : std::nullopt;
            }

            void PrepareBuildReview(const BuildContextChoice choice, const char *unavailable) {
                constexpr std::size_t Records = 8;
                constexpr std::size_t Bytes = (3U << 10U) - Records;  // Leave room for framing each selected in-memory message.
                const auto operation = BuildOperation(choice);
                if (!operation) {
                    status_ = unavailable;
                    return;
                }
                const bool diagnostics =
                    choice == BuildContextChoice::ActiveDiagnostics || choice == BuildContextChoice::CompletedDiagnostics;
                auto tail = diagnostics ? buildOutput_->CaptureOperationDiagnostics(*operation, Records, Bytes)
                                        : buildOutput_->CaptureOperationTail(*operation, Records, Bytes);
                if (!tail) {
                    status_ = unavailable;
                    return;
                }
                buildContextChoice_ = choice;
                if (diagnostics) {
                    StartDiagnosticReview(std::move(*tail), unavailable);
                    return;
                }
                auto prepared = EditorLocalAgentContext::PrepareBuildOutput(std::move(*tail), contextProject_, contextGeneration_,
                                                                            contextLifetime_->Token(), turn_ + 1);
                if (prepared.HasError()) {
                    status_ = unavailable;
                    return;
                }
                contextPreview_.emplace(std::move(prepared).Value());
                status_ = nullptr;
            }

            /** @brief Transfers only the selected owned capture into the authenticated MCP worker. */
            void StartDiagnosticReview(BuildOutputOperationTail tail, const char *unavailable) {
                try {
                    Platform::ProjectReadContext project{contextProject_, contextGeneration_, contextLifetime_->Token(),
                                                         std::chrono::steady_clock::now() + std::chrono::minutes{5}};
                    BackgroundTurn::Operation task{[tail = std::move(tail), project = std::move(project), requestId = turn_ + 1,
                                                    unavailable](std::stop_token stop) mutable -> Reply {
                        return ContextReview{EditorLocalAgentContext::PrepareBuildDiagnostics(std::move(tail), std::move(project),
                                                                                              requestId,
                                                                                              Platform::CreateNativeSecureRandomSource(),
                                                                                              stop),
                                             unavailable};
                    }};
                    if (background_->Start(std::move(task))) {
                        status_ = "context_build_diagnostics_reading";
                        return;
                    }
                } catch (const std::bad_alloc &) {
                    // Preparing the bounded worker inputs may allocate.
                }
                status_ = unavailable;
            }

            /** @brief Rechecks widget byte offsets only on approval, avoiding whole-document scans during preview drawing. */
            bool ReviewSelectionCurrent() const {
                if (const auto operation = contextPreview_->BuildOperation())
                    return BuildOperation(buildContextChoice_) == operation;
                const auto expected = contextPreview_->Selection();
                if (!expected)
                    return true;
                SourceDocumentSnapshot active;
                SourceContextRange range;
                return activeSourceRange_(active, range) && contextPreview_->Matches(active) && range == *expected;
            }

            /** @brief Validates the active tab for source previews or the exact operation's witness for output. */
            bool ContextReviewCurrent() const {
                if (!contextPreview_->RequiresOpenSource())
                    return contextPreview_->IsCurrent();
                if (contextPreview_->HasOpenFileSelection())
                    return contextPreview_->MatchesOpenSource(openSources_());
                SourceDocumentSnapshot active;
                return activeSource_(active) && contextPreview_->Matches(active);
            }

            void DrawContextReview(const ILocalizationService &locale, const Theme::Fonts &fonts) {
                if (!ContextReviewCurrent()) {
                    contextPreview_.reset();
                    status_ = "context_stale";
                    return;
                }
                ImGui::TextWrapped("%s", LocalizedText(locale, "context_review").c_str());
                const bool viewportReview = contextPreview_->Viewport().has_value();
                const bool destinationVisible = !viewportReview || IsReviewableOllamaEndpoint(endpoint_);
                if (viewportReview) {
                    const auto width = ImGui::GetContentRegionAvail().x;
                    if (destinationVisible) {
                        Ui::WrappedText(width, LocalizedText(locale, "endpoint"), Theme::Muted(), fonts);
                        Ui::WrappedText(width, endpoint_, Theme::Text(), fonts);
                    } else if (!endpoint_.empty()) {
                        Ui::WrappedText(width, LocalizedText(locale, "invalid"), Theme::ConsoleWarning(), fonts);
                    }
                    if (!model_.empty()) {
                        Ui::WrappedText(width, LocalizedText(locale, "model"), Theme::Muted(), fonts);
                        Ui::WrappedText(width, model_, Theme::Text(), fonts);
                    }
                }
                ImGui::PushTextWrapPos(0);
                for (const auto &item : contextPreview_->Items()) {
                    const auto &payload = item.candidate.text;
                    ImGui::TextUnformatted(payload.data(), payload.data() + payload.size());
                }
                ImGui::PopTextWrapPos();
                if (DrawViewportComponentChoice(locale))
                    return;
                const bool exhausted = DrawReviewQuotaExhaustion(locale);
                if (Button(locale, "context_approve", destinationVisible && CanSendPrompt() && !exhausted)) {
                    const bool selected = ReviewSelectionCurrent();
                    auto approved = std::exchange(contextPreview_, std::nullopt);
                    if (selected && approved->Approve())
                        Send(prompt_, {}, false, std::move(approved));
                    else
                        status_ = "context_stale";
                    return;
                }
                if (contextPreview_->HasOpenFileSelection() && ReviewButton(locale, "context_files_back", backToOpenFilesButton_)) {
                    selectedOpenFiles_ = std::move(*contextPreview_).TakeOpenFileSelection();
                    contextPreview_.reset();
                    sourcePicker_ = SourcePickerMode::OpenTabs;
                    return;
                }
                if (Button(locale, "context_cancel", true))
                    contextPreview_.reset();
            }

            /** @brief Rebuilds the preview only when the user changes the component disclosure scope. */
            bool DrawViewportComponentChoice(const ILocalizationService &locale) {
                const auto scope = contextPreview_->Viewport();
                if (!scope || !scope->hasSelection || !captureAgentViewport_)
                    return false;
                const bool hasTransforms = scope->components == AgentViewportComponents::LocalTransforms;
                const auto *label = hasTransforms ? "context_viewport_remove_transforms" : "context_viewport_add_transforms";
                if (!Button(locale, label, true))
                    return false;
                const auto components = hasTransforms ? AgentViewportComponents::None : AgentViewportComponents::LocalTransforms;
                const auto captured = captureAgentViewport_(components);
                if (!contextPreview_ || !ContextReviewCurrent()) {
                    contextPreview_.reset();
                    status_ = "context_stale";
                    return true;
                }
                PrepareViewportReview(captured, components);
                return true;
            }

            /** @brief Prepares only complete model edits backed by the exact offered source. */
            void CapturePatchReview() {
                if (!patchSource_.turn || !requestSourceReview_ || !IsEditorLocalPatchReply(response_))
                    return;
                if (!buildRoot_.empty()) {
                    StartPatchReview({});
                    return;
                }
                PresentPatchReviewResult(PrepareEditorLocalPatchReview(response_, patchSource_, contextProject_, contextGeneration_));
            }

            /** @brief Publishes the exact plan or its typed admission status. */
            void PresentPatchReviewResult(Result<EditorLocalAgentPatchReview> &&review) {
                if (review.HasError()) {
                    status_ = review.ErrorValue().code.Value() == Proposals::Errors::StaleBase.code.Value() ? "source_patch_stale"
                                                                                                            : "source_patch_invalid";
                    return;
                }
                PresentPatchReview(std::move(review).Value());
                status_ = nullptr;
            }

            /** @brief Presents a new review with a fresh apply identity, including when reopening the same proposal. */
            void PresentPatchReview(EditorLocalAgentPatchReview review) {
                checkingFile_.reset();
                patchDiagnostics_.clear();
                patchReview_.emplace(std::move(review));
                ++patchApplyRevision_;
            }

            /** @brief Retains one explicitly named destination without reading the filesystem. */
            bool AddPatchDestination() {
                if (patchDestination_.empty())
                    return true;
                auto path = SourceDocumentId::Parse(patchDestination_);
                if (path.HasError()) {
                    status_ = "source_patch_invalid";
                    return false;
                }
                if (std::ranges::find(patchDestinations_, path.Value()) == patchDestinations_.end()) {
                    if (patchDestinations_.size() == Proposals::Limits{}.maximumFiles) {
                        status_ = "source_patch_invalid";
                        return false;
                    }
                    patchDestinations_.push_back(std::move(path).Value());
                }
                patchDestination_.clear();
                status_ = nullptr;
                return true;
            }

            /** @brief Rechecks this exact reply with the complete explicitly selected read-only destination list. */
            void ReviewPatchDestinations() {
                if (!AddPatchDestination() || patchDestinations_.empty())
                    return;
                StartPatchReview(patchDestinations_);
            }

            /** @brief Plans the current reply and observes only its admitted file operands off the editor lane. */
            void StartPatchReview(std::vector<SourceDocumentId> paths) {
                const auto started = patchCheckpoint_.Start(PatchWorker::Operation{
                    [root = buildRoot_, project = contextProject_, generation = contextGeneration_, paths = std::move(paths),
                     files = &files_, offered = patchSource_, reply = response_](const std::stop_token stop) -> PatchWorker::Reply {
                    const CancellationSource cancellation;
                    const std::stop_callback cancel{stop, [&] {
                        cancellation.RequestCancellation();
                    }};
                    const EditorPatchReviewFiles reviewFiles{paths, root, *files, cancellation.Token()};
                    return PatchPreview{offered.turn, PrepareEditorLocalPatchReview(reply, offered, project, generation, &reviewFiles)};
                }});
                status_ = started ? "working" : "source_patch_invalid";
            }

            /** @brief Renders one immutable file summary and checks that its source review remains available. */
            const char *DrawPatchFile(const EditorPatchFileCard &file,
                                      const std::variant<Proposals::FilePreview, Proposals::PlanConflict> &plan,
                                      const ILocalizationService &locale, const Theme::Fonts &fonts) const {
                const auto width = ImGui::GetContentRegionAvail().x;
                Ui::WrappedText(width, LocalizedText(locale, PatchFileLabel(file.kind)), Theme::Text(), fonts);
                Ui::WrappedText(width, file.path.Value(), Theme::Muted(), fonts);
                if (file.destination)
                    Ui::WrappedText(width, file.destination->Value(), Theme::Muted(), fonts);
                const auto counts =
                    std::format("+{} / -{} {} · {} {}", file.addedBytes, file.removedBytes, LocalizedText(locale, "patch_file_bytes"),
                                file.hunks, LocalizedText(locale, "patch_file_ranges"));
                Ui::WrappedText(width, counts, Theme::Muted(), fonts);
                return PatchReviewConflict(plan);
            }

            /** @brief Records an explicit review choice against the current plan. */
            void DecidePatch(EditorLocalAgentPatchReview &review, const Proposals::ReviewTarget target,
                             const Proposals::ReviewChoice choice) {
                const auto result = review.decisions.Decide(*review.plan, target, choice);
                status_ = result.HasError() ? "source_patch_stale" : nullptr;
                if (result.HasValue())
                    ++patchApplyRevision_;
            }

            /** @brief Draws review decisions for one canonical file or hunk. */
            void DrawUnitDecisions(EditorLocalAgentPatchReview &review, const Proposals::ReviewTarget target,
                                   const Proposals::ReviewState state, const bool conflict, const ILocalizationService &locale) {
                const auto accept = target.hunk ? SourceReviewAction::AcceptHunk : SourceReviewAction::AcceptFile;
                const auto reject = target.hunk ? SourceReviewAction::RejectHunk : SourceReviewAction::RejectFile;
                if (SourceReviewButton(locale, accept, !conflict && state != Proposals::ReviewState::Accepted))
                    DecidePatch(review, target, Proposals::ReviewChoice::Accept);
                if (SourceReviewButton(locale, reject, state != Proposals::ReviewState::Rejected))
                    DecidePatch(review, target, Proposals::ReviewChoice::Reject);
            }

            /** @brief Navigates the bounded list while retaining the exact proposal hunk index. */
            void DrawHunkNavigation(EditorLocalAgentPatchReview &review, const std::size_t count, const ILocalizationService &locale) {
                if (SourceReviewButton(locale, SourceReviewAction::PreviousHunk, review.displayedHunk != 0)) {
                    --review.displayedHunk;
                    review.displayedTextPage = 0;
                }
                if (SourceReviewButton(locale, SourceReviewAction::NextHunk, review.displayedHunk + 1 < count)) {
                    ++review.displayedHunk;
                    review.displayedTextPage = 0;
                }
            }

            static constexpr std::size_t PatchTextPageBytes = 1024;

            /** @brief Slices borrowed UTF-8 without losing or duplicating a scalar at page boundaries. */
            static std::string_view PatchTextPage(const std::string_view text, const std::size_t page) noexcept {
                const auto boundary = [text](std::size_t offset) {
                    offset = std::min(offset, text.size());
                    while (offset < text.size() && (static_cast<unsigned char>(text[offset]) & 0xc0U) == 0x80U)
                        ++offset;
                    return offset;
                };
                const auto begin = boundary(page * PatchTextPageBytes);
                const auto end = boundary((page + 1) * PatchTextPageBytes);
                return text.substr(begin, end - begin);
            }

            /** @brief Pages text operands and identifies genuinely empty sides of the operation. */
            void DrawPatchText(EditorLocalAgentPatchReview &review, const std::optional<std::string_view> before,
                               const std::string_view after, const ILocalizationService &locale, const Theme::Fonts &fonts) {
                const auto original = before.value_or(std::string_view{});
                const auto bytes = std::max(original.size(), after.size());
                auto pages = std::max(std::size_t{1}, (bytes + PatchTextPageBytes - 1) / PatchTextPageBytes);
                // A scalar crossing the last boundary can leave the final page empty on both sides.
                if (pages > 1 && PatchTextPage(original, pages - 1).empty() && PatchTextPage(after, pages - 1).empty())
                    --pages;
                auto &page = review.displayedTextPage;
                if (pages > 1) {
                    if (SourceReviewButton(locale, SourceReviewAction::PreviousTextPage, page > 0))
                        --page;
                    if (SourceReviewButton(locale, SourceReviewAction::NextTextPage, page + 1 < pages))
                        ++page;
                    const auto position = std::format("{} {}/{}", LocalizedText(locale, "source_patch_text_page"), page + 1, pages);
                    Ui::WrappedText(ImGui::GetContentRegionAvail().x, position, Theme::Muted(), fonts);
                }
                const auto draw = [&](const std::string_view text, const char *label) {
                    const auto slice = PatchTextPage(text, page);
                    const bool emptyOperand = page == 0 && text.empty();
                    if (slice.empty() && !emptyOperand)
                        return;
                    const auto width = ImGui::GetContentRegionAvail().x;
                    Ui::WrappedText(width, LocalizedText(locale, label), Theme::Muted(), fonts);
                    if (emptyOperand)
                        Ui::WrappedText(width, LocalizedText(locale, "source_patch_empty_text"), Theme::Muted(), fonts);
                    else
                        Ui::WrappedText(width, slice, Theme::Text(), fonts);
                };
                if (before)
                    draw(original, "source_patch_before_text");
                draw(after, "source_patch_after_text");
            }

            /** @brief Displays one edit or rename hunk without applying its text. */
            void DrawHunkReview(EditorLocalAgentPatchReview &review, const std::size_t file, const bool conflict,
                                const ILocalizationService &locale, const Theme::Fonts &fonts) {
                const auto &operation = review.proposal.Files()[file];
                const auto *edit = std::get_if<Proposals::EditFile>(&operation);
                std::span<const Proposals::TextHunk> hunks;
                if (edit)
                    hunks = edit->hunks;
                else if (const auto *rename = std::get_if<Proposals::RenameFile>(&operation))
                    hunks = rename->hunks;
                if (hunks.empty())
                    return;
                if (SourceReviewButton(locale, SourceReviewAction::ShowHunks, true)) {
                    review.expandedFile = review.expandedFile == file ? std::nullopt : std::optional{file};
                    review.displayedHunk = 0;
                    review.displayedTextPage = 0;
                }
                if (review.expandedFile != file)
                    return;
                DrawHunkNavigation(review, hunks.size(), locale);
                const auto index = review.displayedHunk;
                const auto &hunk = hunks[index];
                const auto range = std::format("{} {}/{} · {} {}–{}", LocalizedText(locale, "source_patch_range"), index + 1, hunks.size(),
                                               LocalizedText(locale, "source_patch_offset"), hunk.offset, hunk.offset + hunk.before.size());
                Ui::WrappedText(ImGui::GetContentRegionAvail().x, range, Theme::Text(), fonts);
                DrawPatchText(review, std::string_view{hunk.before}, hunk.after, locale, fonts);
                if (edit) {
                    const auto state = review.decisions.State({file, index}).Value();
                    Ui::WrappedText(ImGui::GetContentRegionAvail().x, LocalizedText(locale, PatchDecisionLabel(state)), Theme::Muted(),
                                    fonts);
                    // A queued keyboard action must stay bound to the hunk that presented it.
                    ImGui::PushID(static_cast<int>(index));
                    DrawUnitDecisions(review, {file, index}, state, conflict, locale);
                    ImGui::PopID();
                }
            }

            /** @brief Shows proposed source text without opening or creating the destination. */
            void DrawCreatePreview(EditorLocalAgentPatchReview &review, const std::size_t index, const ILocalizationService &locale,
                                   const Theme::Fonts &fonts) {
                const auto *preview = std::get_if<Proposals::FilePreview>(&review.plan->entries[index]);
                if (!preview || !preview->after)
                    return;
                if (SourceReviewButton(locale, SourceReviewAction::PreviewCreation, true)) {
                    review.expandedFile = review.expandedFile == index ? std::nullopt : std::optional{index};
                    review.displayedTextPage = 0;
                }
                if (review.expandedFile != index)
                    return;
                DrawPatchText(review, std::nullopt, *preview->after, locale, fonts);
            }

            /** @brief Runs the selected language provider on immutable proposal bytes off the draw lane. */
            void StartPatchDiagnostics(const std::shared_ptr<const Proposals::WorkspaceEditPlan> &plan, std::size_t file,
                                       SourceDocumentId path, bool script) {
                const auto started = patchCheckpoint_.Start(
                    PatchWorker::Operation{[plan, file, path = std::move(path), script, root = buildRoot_,
                                            processes = processes_](const std::stop_token stop) -> PatchWorker::Reply {
                    using Check = Result<Language::LanguageDiagnostics>;
                    if (stop.stop_requested())
                        return PatchDiagnostics{plan, file, Check::Failure(MakeError(SourceDocumentErrors::Cancelled))};
                    const auto &preview = std::get<Proposals::FilePreview>(plan->entries[file]);
                    if (preview.before.Revision() && !preview.before.IsCurrent())
                        return PatchDiagnostics{plan, file, Check::Failure(MakeError(SourceDocumentErrors::Stale))};
                    if (script)
                        return PatchDiagnostics{plan, file, Language::CheckHoroScriptSyntaxText(*preview.after)};
                    return PatchDiagnostics{plan, file,
                                            Language::CheckClangdPreview(*processes, Language::CaptureClangdHostSettings(),
                                                                         {root, path, preview.before, *preview.after}, stop)};
                }});
                if (!started) {
                    status_ = script ? "source_patch_syntax_unavailable" : "source_patch_cpp_unavailable";
                    return;
                }
                checkingFile_ = file;
                std::erase_if(patchDiagnostics_, [file](const PatchDiagnostics &previous) {
                    return previous.file == file;
                });
            }

            /** @brief Presents bounded findings without forwarding provider output to the model or history. */
            void DrawPatchFindings(const Result<Language::LanguageDiagnostics> &result, const bool script,
                                   const ILocalizationService &locale, const Theme::Fonts &fonts) {
                const auto width = ImGui::GetContentRegionAvail().x;
                if (result.HasError()) {
                    const auto &error = result.ErrorValue();
                    const auto *actionFailure = script ? "source_patch_syntax_unavailable" : "source_patch_cpp_unavailable";
                    const auto &staleBase = SourceDocumentErrors::Stale;
                    const bool stale = ErrorChainContains(error, staleBase.domain, staleBase.code);
                    Ui::WrappedText(width, LocalizedText(locale, stale ? "source_validation_stale" : actionFailure),
                                    Theme::ConsoleWarning(), fonts);
                    return;
                }
                const auto &items = result.Value().items;
                const auto *clean = script ? "source_patch_syntax_clean" : "source_patch_cpp_clean";
                const auto *findings = script ? "source_patch_syntax_invalid" : "source_patch_cpp_findings";
                const auto *label = items.empty() ? clean : findings;
                Ui::WrappedText(width, LocalizedText(locale, label), items.empty() ? Theme::Muted() : Theme::ConsoleWarning(), fonts);
                constexpr std::size_t MaximumPresentedDiagnostics = 8;
                for (const auto &item : std::span{items}.first(std::min(items.size(), MaximumPresentedDiagnostics))) {
                    if (item.sourceLine) {
                        patchDiagnosticLine_.clear();
                        std::vformat_to(std::back_inserter(patchDiagnosticLine_), LocalizedText(locale, "source_patch_diagnostic_line"),
                                        std::make_format_args(*item.sourceLine));
                        Ui::WrappedText(width, patchDiagnosticLine_, Theme::Muted(), fonts);
                    }
                    Ui::WrappedText(width, item.message, Theme::Muted(), fonts);
                }
                if (items.size() > MaximumPresentedDiagnostics)
                    Ui::WrappedText(width, LocalizedText(locale, "source_patch_diagnostics_truncated"), Theme::Muted(), fonts);
            }

            /** @brief Offers a detached language check or reports retirement of a result for the exact proposed file. */
            void DrawPatchDiagnostics(const EditorLocalAgentPatchReview &review, std::size_t index, bool canCheck,
                                      const ILocalizationService &locale, const Theme::Fonts &fonts) {
                const auto &file = review.files[index];
                const auto &destination = file.destination ? *file.destination : file.path;
                const auto *preview = std::get_if<Proposals::FilePreview>(&review.plan->entries[index]);
                if (!preview || !preview->after)
                    return;
                const auto language = ClassifySourceLanguage(destination.Value());
                const bool script = language == SourceLanguage::HoroScript;
                if (!script && (language != SourceLanguage::Cpp || !processes_ || buildRoot_.empty()))
                    return;
                const auto action = script ? SourceReviewAction::CheckSyntax : SourceReviewAction::CheckCpp;
                if (canCheck && SourceReviewButton(locale, action, !patchCheckpoint_.Busy()))
                    StartPatchDiagnostics(review.plan, index, destination, script);
                const auto observed = std::ranges::find_if(patchDiagnostics_, [&review, index](const PatchDiagnostics &candidate) {
                    return candidate.file == index && candidate.plan.lock() == review.plan;
                });
                if (!canCheck) {
                    if ((checkingFile_ == index || observed != patchDiagnostics_.end()) && preview->before.Revision() &&
                        !preview->before.IsCurrent())
                        Ui::WrappedText(ImGui::GetContentRegionAvail().x, LocalizedText(locale, "source_validation_stale"),
                                        Theme::ConsoleWarning(), fonts);
                    return;
                }
                if (checkingFile_ == index)
                    Ui::WrappedText(ImGui::GetContentRegionAvail().x, LocalizedText(locale, "source_patch_checking"), Theme::Muted(),
                                    fonts);
                else if (observed != patchDiagnostics_.end())
                    DrawPatchFindings(observed->diagnostics, script, locale, fonts);
            }

            /** @brief Draws one file's review state and stages its operation when available. */
            void DrawPatchCard(EditorLocalAgentPatchReview &review, const std::size_t index, const ILocalizationService &locale,
                               const Theme::Fonts &fonts, EditorWorkspaceViewCommandData &command) {
                const auto &file = review.files[index];
                const auto *conflict = DrawPatchFile(file, review.plan->entries[index], locale, fonts);
                using enum Proposals::ReviewState;
                const auto state = review.decisions.State({index}).Value();
                const auto width = ImGui::GetContentRegionAvail().x;
                Ui::WrappedText(width, LocalizedText(locale, PatchDecisionLabel(state)), Theme::Muted(), fonts);
                if (conflict)
                    Ui::WrappedText(width, LocalizedText(locale, conflict), Theme::ConsoleWarning(), fonts);
                const bool canOpen = state != Rejected && !conflict;
                if (file.kind == EditorPatchFileKind::Create)
                    DrawCreatePreview(review, index, locale, fonts);
                else if (SourceReviewButton(locale, SourceReviewAction::Open, canOpen))
                    status_ = requestSourceReview_(review.proposal, *review.plan, index, command) ? nullptr : "source_patch_unavailable";
                DrawPatchDiagnostics(review, index, canOpen, locale, fonts);
                DrawUnitDecisions(review, {index}, state, conflict != nullptr, locale);
                DrawHunkReview(review, index, conflict != nullptr, locale, fonts);
            }

            /** @brief Shows atomic proposal actions independently of per-file decisions. */
            void DrawPatchDecisions(EditorLocalAgentPatchReview &review, const ILocalizationService &locale, const Theme::Fonts &fonts) {
                using enum Proposals::ReviewState;
                const auto state = review.decisions.State().Value();
                const bool bulkBlocked = state != Accepted && std::ranges::any_of(review.plan->entries, PatchReviewConflict);
                if (bulkBlocked)
                    Ui::WrappedText(ImGui::GetContentRegionAvail().x, LocalizedText(locale, "source_patch_bulk_accept_conflict"),
                                    Theme::ConsoleWarning(), fonts);
                if (SourceReviewButton(locale, SourceReviewAction::AcceptAll, state != Accepted && !bulkBlocked))
                    DecidePatch(review, {}, Proposals::ReviewChoice::Accept);
                if (SourceReviewButton(locale, SourceReviewAction::RejectAll, state != Rejected))
                    DecidePatch(review, {}, Proposals::ReviewChoice::Reject);
                if (SourceReviewButton(locale, SourceReviewAction::UndoDecision, review.decisions.CanUndo())) {
                    const auto undone = review.decisions.Undo(*review.plan);
                    status_ = undone.HasError() ? "source_patch_stale" : nullptr;
                    if (undone.HasValue() && undone.Value())
                        ++patchApplyRevision_;
                }
            }

            /** @brief Rebuilds the exact offered-file policy before staging the explicit application. */
            void QueueSourceApply(const EditorLocalAgentPatchReview &review, EditorWorkspaceViewCommandData &command) {
                try {
                    std::vector<Proposals::PathRule> rules;
                    rules.reserve(review.offeredPaths.size());
                    for (const auto &path : review.offeredPaths)
                        rules.push_back({path, false});
                    const auto policy =
                        Proposals::ProjectPolicy::Capture(contextProject_, review.proposal.PolicyRevision(), std::move(rules));
                    sourceApplyQueued_ =
                        policy.HasValue() && contextLifetime_ &&
                        requestSourceReviewApply_(review.decisions, policy.Value(), review.plan, contextLifetime_->Token(), command);
                } catch (const std::bad_alloc &) {
                    sourceApplyQueued_ = false;
                }
                status_ = sourceApplyQueued_ ? nullptr : "source_patch_apply_failed";
            }

            /** @brief Presents the workspace-owned result and a single action to reverse the applied group. */
            void DrawSourceTransaction(const ILocalizationService &locale, const Theme::Fonts &fonts,
                                       EditorWorkspaceViewCommandData &command) {
                if (!sourceReviewTransaction_)
                    return;
                const auto state = sourceReviewTransaction_();
                using enum Proposals::SourceTransactionFeedback;
                const bool completed = state.feedback == Applied || state.feedback == Deleted || state.feedback == DeleteRecovery ||
                                       state.feedback == Renamed || state.feedback == RenameRecovery;
                if (state.feedback != Preparing && std::exchange(sourceApplyQueued_, false) && completed)
                    patchReview_.reset();
                constexpr std::array<const char *, 15> keys{nullptr,
                                                            "source_patch_applied",
                                                            "source_patch_reverted",
                                                            "source_patch_apply_failed",
                                                            "source_patch_revert_failed",
                                                            "source_patch_transaction_conflict",
                                                            "source_patch_transaction_cancelled",
                                                            "source_patch_transaction_preparing",
                                                            "source_patch_delete_complete",
                                                            "source_patch_delete_recovery",
                                                            "source_patch_rename_complete",
                                                            "source_patch_rename_recovery",
                                                            "source_patch_group_recovery",
                                                            "source_patch_cross_volume",
                                                            "source_patch_move_unsupported"};
                if (const auto *key = keys[static_cast<std::size_t>(state.feedback)])
                    Ui::WrappedText(ImGui::GetContentRegionAvail().x, LocalizedText(locale, key), Theme::Text(), fonts);
                if (state.audit)
                    DrawSourceAudit(*state.audit, state.disposition, locale, fonts);
                if (state.auditHistoryError)
                    Ui::WrappedText(ImGui::GetContentRegionAvail().x, LocalizedText(locale, "source_patch_audit_history_error"),
                                    Theme::Text(), fonts);
                UpdateSourceReviewActionRevision(state);
                ImGui::PushID(static_cast<int>(sourceReviewActionRevision_ >> 32U));
                ImGui::PushID(static_cast<int>(sourceReviewActionRevision_ & 0xffffffffU));
                DrawSourceValidation(state, locale, fonts, command);
                const bool revert =
                    requestSourceReviewUndo_ && contextLifetime_ && state.canUndo && Button(locale, "source_patch_revert", true);
                ImGui::PopID();
                ImGui::PopID();
                if (revert)
                    status_ = requestSourceReviewUndo_(contextLifetime_->Token(), command) ? nullptr : "source_patch_revert_failed";
            }

            /** @brief Gives controls a fresh identity when their displayed transaction or eligibility changes. */
            void UpdateSourceReviewActionRevision(const Proposals::SourceTransactionStatus &state) {
                if (state.audit == sourceReviewActionAudit_.lock() && state.validation == sourceReviewActionValidation_ &&
                    state.canRunTests == sourceReviewActionCanRunTests_ && state.canUndo == sourceReviewActionCanUndo_)
                    return;
                sourceReviewActionAudit_ = state.audit;
                sourceReviewActionValidation_ = state.validation;
                sourceReviewActionCanRunTests_ = state.canRunTests;
                sourceReviewActionCanUndo_ = state.canUndo;
                ++sourceReviewActionRevision_;
            }

            /** @brief Shows exact build/test outcome and queues only the clicked validation action. */
            void DrawSourceValidation(const Proposals::SourceTransactionStatus &state, const ILocalizationService &locale,
                                      const Theme::Fonts &fonts, EditorWorkspaceViewCommandData &command) {
                using enum Proposals::SourceReviewValidation;
                constexpr std::array<const char *, 10> labels{nullptr,
                                                              "source_validation_save",
                                                              nullptr,
                                                              "source_validation_building",
                                                              "source_validation_build_passed",
                                                              "source_validation_build_failed",
                                                              "source_validation_testing",
                                                              "source_validation_tests_passed",
                                                              "source_validation_tests_failed",
                                                              "source_validation_stale"};
                if (const auto *label = labels[static_cast<std::size_t>(state.validation)])
                    Ui::WrappedText(ImGui::GetContentRegionAvail().x, LocalizedText(locale, label), Theme::Text(), fonts);
                if (!contextLifetime_ || !state.audit || !requestSourceReviewValidation_)
                    return;
                const bool approveBuild = (state.validation == Ready || state.validation == BuildFailed) &&
                                          Button(locale, "source_validation_approve_build", true);
                const bool approveTest = !approveBuild && state.canRunTests && Button(locale, "source_validation_approve_test", true);
                if (approveBuild || approveTest)
                    requestSourceReviewValidation_(approveBuild ? SourceReviewValidationAction::Build : SourceReviewValidationAction::Test,
                                                   state, contextLifetime_->Token(), command);
            }

            /** @brief Presents the redacted attribution for the latest successful application. */
            void DrawSourceAudit(const Proposals::SourceReviewAudit &audit, const Proposals::SourceReviewDisposition disposition,
                                 const ILocalizationService &locale, const Theme::Fonts &fonts) {
                constexpr std::array keys{"source_patch_audit_historical", "source_patch_audit_applied", "source_patch_audit_saved",
                                          "source_patch_audit_reverted", "source_patch_audit_stale"};
                const auto width = ImGui::GetContentRegionAvail().x;
                sourceAuditLine_.clear();
                std::format_to(std::back_inserter(sourceAuditLine_), "{} {} · {}", LocalizedText(locale, "source_patch_audit_proposal"),
                               FormatSha256(audit.proposal.digest), LocalizedText(locale, keys[static_cast<std::size_t>(disposition)]));
                Ui::WrappedText(width, sourceAuditLine_, Theme::Muted(), fonts);
                const auto drawNumber = [&](const char *key, const std::uint64_t number) {
                    sourceAuditLine_.clear();
                    std::vformat_to(std::back_inserter(sourceAuditLine_), LocalizedText(locale, key), std::make_format_args(number));
                    Ui::WrappedText(width, sourceAuditLine_, Theme::Muted(), fonts);
                };
                if (audit.historySequence)
                    drawNumber("source_patch_audit_sequence", audit.historySequence);
                if (!audit.revisions.empty())
                    drawNumber("source_patch_audit_files", audit.revisions.size());
            }

            /** @brief Explicitly checkpoints the exact inert proposal and current unit decisions on the storage worker. */
            void SavePatchReview(const EditorLocalAgentPatchReview &review) {
                EditorPatchCheckpoint checkpoint{review.proposal, review.decisions, review.offeredPaths};
                const auto started =
                    patchCheckpoint_.Start(PatchWorker::Operation{[root = buildRoot_, files = &files_, checkpoint = std::move(checkpoint)](
                                                                      const std::stop_token stop) -> PatchWorker::Reply {
                    const CancellationSource cancellation;
                    const std::stop_callback cancel{stop, [&] {
                        cancellation.RequestCancellation();
                    }};
                    return SaveEditorPatchCheckpoint(*files, root, checkpoint, cancellation.Token());
                }});
                status_ = started ? "working" : "source_patch_checkpoint_error";
            }

            /** @brief Captures current immutable source evidence before restoring the last explicit checkpoint. */
            void LoadPatchReview() {
                const auto snapshots = openSources_();
                std::vector<SourceDocumentSnapshot> sources{snapshots.begin(), snapshots.end()};
                const auto started = patchCheckpoint_.Start(
                    PatchWorker::Operation{[root = buildRoot_, project = contextProject_, files = &files_,
                                            sources = std::move(sources)](const std::stop_token stop) -> PatchWorker::Reply {
                    const CancellationSource cancellation;
                    const std::stop_callback cancel{stop, [&] {
                        cancellation.RequestCancellation();
                    }};
                    return LoadEditorPatchCheckpoint(root, project, sources, cancellation.Token(), files);
                }});
                status_ = started ? "working" : "source_patch_checkpoint_error";
            }

            /** @brief Adopts storage completion only for the project incarnation that initiated it. */
            void PollPatchCheckpoint() {
                using State = PatchWorker::CompletionState;
                auto result = patchCheckpoint_.Poll();
                if (!result)
                    return;
                const auto checking = std::exchange(checkingFile_, std::nullopt);
                if (result->state == State::Abandoned)
                    return;
                if (result->state != State::Ready) {
                    status_ = checking ? "source_patch_check_failed" : "source_patch_checkpoint_error";
                    return;
                }
                std::visit([this](auto &reply) {
                    AdoptPatchCheckpoint(reply);
                }, *result->reply);
            }

            /** @brief Reports whether the explicitly selected proposal and decisions reached durable storage. */
            void AdoptPatchCheckpoint(const Result<void> &saved) {
                status_ = saved.HasValue() ? "source_patch_checkpoint_saved" : "source_patch_checkpoint_error";
            }

            /** @brief Displays revalidated decisions without dispatching a model turn or editing source. */
            void AdoptPatchCheckpoint(PatchLoad &loaded) {
                if (loaded.HasError()) {
                    status_ = loaded.ErrorValue().code.Value() == Proposals::Errors::StaleBase.code.Value()
                                  ? "source_patch_checkpoint_stale"
                                  : "source_patch_checkpoint_error";
                    return;
                }
                if (!loaded.Value()) {
                    status_ = "source_patch_checkpoint_missing";
                    return;
                }
                if (ValidateRestoredEditorPatchCheckpoint(*loaded.Value()).HasError()) {
                    status_ = "source_patch_checkpoint_stale";
                    return;
                }
                PresentPatchReview(std::move(loaded).Value().value());
                ClearResponse();
                status_ = "source_patch_checkpoint_loaded";
            }

            /** @brief Publishes the observed proposal only for the current attached reply. */
            void AdoptPatchCheckpoint(PatchPreview &preview) {
                if (cloudMode_ || preview.turn != patchSource_.turn || !IsEditorLocalPatchReply(response_))
                    return;
                PresentPatchReviewResult(std::move(preview.review));
            }

            /** @brief Drops results from superseded review plans before showing any provider text. */
            void AdoptPatchCheckpoint(PatchDiagnostics &result) {
                if (!patchReview_ || result.plan.lock() != patchReview_->plan)
                    return;
                patchDiagnostics_.emplace_back(std::move(result));
            }

            /** @brief Requires an attached project and an idle review lane for explicit checkpoint actions. */
            bool CanCheckpointPatchReview() const {
                return !Busy() && !patchCheckpoint_.Busy() && !awaitingCheckpoint_ && !contextPreview_ && !buildRoot_.empty() &&
                       !contextProject_.empty();
            }

            /** @brief Offers restoration when there is an attached project and no active source review. */
            void DrawPatchRestore(const ILocalizationService &locale) {
                if (openSources_ && requestSourceReview_ && !buildRoot_.empty() &&
                    SourceReviewButton(locale, SourceReviewAction::Restore, CanCheckpointPatchReview()))
                    LoadPatchReview();
            }

            /** @brief Lets the user name each structural destination before requesting a detached review. */
            void DrawPatchDestination(const ILocalizationService &locale, const Theme::Fonts &fonts) {
                if (!patchSource_.turn || !requestSourceReview_ || buildRoot_.empty() || !IsEditorLocalPatchReply(response_))
                    return;
                Ui::WrappedText(ImGui::GetContentRegionAvail().x, LocalizedText(locale, "source_patch_destination"), Theme::Text(), fonts);
                ImGui::BeginDisabled(!CanCheckpointPatchReview());
                for (auto selected = patchDestinations_.begin(); selected != patchDestinations_.end(); ++selected) {
                    const auto &path = selected->Value();
                    ImGui::PushID(static_cast<int>(std::hash<std::string>{}(path)));
                    Ui::WrappedText(ImGui::GetContentRegionAvail().x, path, Theme::Muted(), fonts);
                    const bool remove = Button(locale, "source_patch_destination_remove", true);
                    ImGui::PopID();
                    if (remove) {
                        patchDestinations_.erase(selected);
                        break;
                    }
                }
                static_cast<void>(DrawTextField("##PatchDestination", patchDestination_, MaximumSourceDocumentIdBytes, fonts));
                if (Button(locale, "source_patch_destination_add", !patchDestination_.empty()))
                    static_cast<void>(AddPatchDestination());
                if (Button(locale, "source_patch_destination_review", !patchDestination_.empty() || !patchDestinations_.empty()))
                    ReviewPatchDestinations();
                ImGui::EndDisabled();
            }

            static constexpr std::size_t PatchFilesPerPage = 8;

            /** @brief Finds the next off-page conflict in proposal order, wrapping once without retaining source leases. */
            static std::optional<std::size_t> NextHiddenConflict(const EditorLocalAgentPatchReview &review) {
                const auto count = review.files.size();
                const auto first = review.displayedFilePage * PatchFilesPerPage;
                const auto end = std::min(first + PatchFilesPerPage, count);
                for (std::size_t offset = end; offset < count + first; ++offset) {
                    const auto index = offset % count;
                    if (PatchReviewConflict(review.plan->entries[index]))
                        return index;
                }
                return std::nullopt;
            }

            /** @brief Renders file summaries in proposal order and stages only the selected current operation. */
            void DrawPatchCards(EditorLocalAgentPatchReview &review, const ILocalizationService &locale, const Theme::Fonts &fonts,
                                EditorWorkspaceViewCommandData &command) {
                std::optional<std::size_t> reveal;
                const auto count = review.files.size();
                auto &page = review.displayedFilePage;
                if (count > PatchFilesPerPage) {
                    if (SourceReviewButton(locale, SourceReviewAction::PreviousFilePage, page > 0))
                        --page;
                    if (SourceReviewButton(locale, SourceReviewAction::NextFilePage, (page + 1) * PatchFilesPerPage < count))
                        ++page;
                    if (const auto conflict = NextHiddenConflict(review);
                        conflict && SourceReviewButton(locale, SourceReviewAction::FindConflict, true)) {
                        page = *conflict / PatchFilesPerPage;
                        reveal = conflict;
                    }
                }
                const auto first = page * PatchFilesPerPage;
                const auto last = std::min(first + PatchFilesPerPage, count);
                if (count > PatchFilesPerPage) {
                    const auto range =
                        std::format("{} {}–{} / {}", LocalizedText(locale, "source_patch_file_page"), first + 1, last, count);
                    Ui::WrappedText(ImGui::GetContentRegionAvail().x, range, Theme::Muted(), fonts);
                }
                for (auto index = first; index < last; ++index) {
                    if (count > 1)
                        ImGui::PushID(static_cast<int>(index));
                    if (reveal == index)
                        ImGui::SetScrollFromPosY(ImGui::GetCursorPosY(), 0.0F);
                    DrawPatchCard(review, index, locale, fonts, command);
                    if (count > 1)
                        ImGui::PopID();
                }
            }

            /** @brief Draws the current card page and actions for the entire proposal. */
            void DrawPatchReview(const ILocalizationService &locale, const Theme::Fonts &fonts, EditorWorkspaceViewCommandData &command) {
                if (!patchReview_) {
                    DrawPatchDestination(locale, fonts);
                    if (toolsOpen_)
                        DrawPatchRestore(locale);
                    return;
                }
                ImGui::BeginDisabled(patchCheckpoint_.Busy() || sourceApplyQueued_);
                auto &review = *patchReview_;
                DrawPatchCards(review, locale, fonts, command);
                DrawPatchDecisions(review, locale, fonts);
                const bool writingAudit = sourceReviewTransaction_ && sourceReviewTransaction_().writingAudit;
                const auto kind = EditorPatchApplyKind(review);
                const auto accepted = review.decisions.AcceptedFileCount();
                if (!kind && accepted > 0) {
                    Ui::WrappedText(ImGui::GetContentRegionAvail().x, LocalizedText(locale, "source_patch_stale"), Theme::ConsoleWarning(),
                                    fonts);
                }
                const auto action = PatchApplyAction(kind.value_or(EditorPatchFileKind::Edit), accepted > 1);
                ImGui::PushID(static_cast<int>(patchApplyRevision_ >> 32U));
                ImGui::PushID(static_cast<int>(patchApplyRevision_ & 0xffffffffU));
                const bool apply = requestSourceReviewApply_ && SourceReviewButton(locale, action, kind.has_value() && !writingAudit);
                ImGui::PopID();
                ImGui::PopID();
                if (apply)
                    QueueSourceApply(review, command);
                if (!buildRoot_.empty() && SourceReviewButton(locale, SourceReviewAction::Save, CanCheckpointPatchReview()))
                    SavePatchReview(review);
                ImGui::EndDisabled();
            }

            /** @brief Gives native file moves an explicit confirmation action. */
            static SourceReviewAction PatchApplyAction(const EditorPatchFileKind kind, const bool grouped) {
                switch (kind) {
                    case EditorPatchFileKind::Delete:
                        return grouped ? SourceReviewAction::ConfirmMoves : SourceReviewAction::ConfirmDelete;
                    case EditorPatchFileKind::Rename:
                        return grouped ? SourceReviewAction::ConfirmMoves : SourceReviewAction::ConfirmRename;
                    default:
                        return SourceReviewAction::Apply;
                }
            }

            void Send(std::string_view prompt, std::optional<std::size_t> sceneCount = {}, bool recoverable = false,
                      std::optional<EditorLocalAgentContext> source = {}) {
                ModelRequest request;
                request.model = model_;
                request.messages.push_back({.role = ModelRole::User, .text = std::string{prompt}});
                history_.ClearReview();
                const bool plain = !recoverable && !sceneCount && !source;
                auto replay = plain ? std::optional{PlainReplay{endpoint_, model_, request.messages.front().text}} : std::nullopt;
                submittedPrompt_ = plain ? std::optional{request.messages.front().text} : std::nullopt;
                submittedReference_.reset();
                if (source)
                    submittedReference_ = source->HistoryReference();
                else if (sceneCount)
                    submittedReference_ = AgentHistoryReference{AgentHistoryReferenceKind::ToolCall, turn_ + 1, contextGeneration_};
                submittedProject_ = history_.Project();
                if (Start(std::move(request), sceneCount, std::move(source))) {
                    sentFromComposer_ = plain;
                    plainReplay_ = std::move(replay);
                    if (plainReplay_)
                        visiblePrompt_ = plainReplay_->prompt;
                } else if (recoverable)
                    history_.FinishRecovery(AgentHistoryMessageState::Failed);
            }

            /** @brief Charges admitted provider work once even if a failure or cancellation suppresses its result. */
            const char *StartModelOperation(const std::string_view endpoint, BackgroundTurn::Operation task) {
                auto route = RetryRoute(cloudMode_, endpoint);
                const auto now = std::chrono::steady_clock::now();
                std::erase_if(modelRetryDeadlines_, [now](const auto &entry) {
                    return entry.second <= now;
                });
                if (modelRetryDeadlines_.contains(route))
                    return FailureKey(ModelErrorCode::RateLimited, cloudMode_);
                const auto admitted = providerBudget_.TryStart(contextProject_, [&] {
                    if (!background_->Start(std::move(task)))
                        return false;
                    activeModelRoute_ = std::move(route);
                    return true;
                });
                return admitted == EditorProviderAdmission::NotStarted ? "failed" : ProviderBudgetFailureKey(admitted);
            }

            /** @brief Records a provider hint only for the exact completed model operation. */
            void RememberModelRetry(const std::optional<std::chrono::seconds> delay) {
                if (delay && activeModelRoute_)
                    modelRetryDeadlines_.insert_or_assign(*activeModelRoute_, std::chrono::steady_clock::now() + *delay);
            }

            /** @brief Displays the operation counts for the enabled scopes in either provider mode. */
            void DrawProviderOperationUsage(const ILocalizationService &locale) const {
                const auto &limits = providerBudget_.Limits();
                const auto show = [&](const char *key, const std::uint32_t used, const std::uint32_t limit) {
                    ImGui::TextWrapped("%s %u/%u", LocalizedText(locale, key).c_str(), static_cast<unsigned>(used),
                                       static_cast<unsigned>(limit));
                };
                if (limits.session)
                    show("session_model_budget_usage", providerBudget_.SessionOperations(), *limits.session);
                if (limits.project)
                    show("project_model_budget_usage", providerBudget_.ProjectOperations(contextProject_), *limits.project);
            }

            /** @brief Snapshot the delay once when review locks the local endpoint. Dispatch checks it independently. */
            SceneReviewClock::time_point LocalRetryDeadline() const {
                const auto retry = modelRetryDeadlines_.find(RetryRoute(false, endpoint_));
                return retry == modelRetryDeadlines_.end() ? SceneReviewClock::time_point::min() : retry->second;
            }

            /** @brief Keep the disclosed request available for denial while the provider asks us to wait. */
            bool DrawLocalRetryDelay(const ILocalizationService &locale, const Theme::Fonts &fonts,
                                     const SceneReviewClock::time_point retryAt) const {
                if (retryAt <= SceneReviewClock::now())
                    return false;
                Ui::WrappedText(ImGui::GetContentRegionAvail().x, LocalizedText(locale, "rate_limited"), Theme::ConsoleWarning(), fonts);
                return true;
            }

            /** @brief Explains an already exhausted budget beside the disabled approval. */
            bool DrawReviewQuotaExhaustion(const ILocalizationService &locale) const {
                const auto exhausted = providerBudget_.Exhaustion(contextProject_);
                if (!exhausted)
                    return false;
                ImGui::TextWrapped("%s", LocalizedText(locale, ProviderBudgetFailureKey(*exhausted)).c_str());
                return true;
            }

            [[nodiscard]] bool Start(std::optional<ModelRequest> request, std::optional<std::size_t> sceneCount = {},
                                     std::optional<EditorLocalAgentContext> source = {}) {
                try {
                    const bool inference = request.has_value();
                    auto offeredSources = source ? source->PatchSources() : std::vector<SourceDocumentSnapshot>{};
                    auto offeredModel = request && !offeredSources.empty() ? request->model : std::string{};
                    auto draft = request && !sceneCount ? std::make_shared<AgentHistoryLiveDraft>() : nullptr;
                    auto sceneQuery = sceneCount ? std::make_shared<SceneQueryProgress>() : nullptr;
                    // Model discovery can run while a viewport preview reserves the next inference identity.
                    const auto requestId = inference ? ++turn_ : 0;
                    BackgroundTurn::Operation task{[endpoint = endpoint_, request = std::move(request), sceneCount,
                                                    source = std::move(source), turn = requestId, draft,
                                                    sceneQuery](std::stop_token stop) mutable {
                        return RunLocalOperation(std::move(endpoint), std::move(request), sceneCount, std::move(source), turn, draft,
                                                 sceneQuery, stop);
                    }};
                    status_ = StartModelOperation(endpoint_, std::move(task));
                    if (!status_) {
                        liveDraft_ = std::move(draft);
                        displayedDraftBytes_ = 0;
                        status_ = "working";
                        if (!inference)
                            return true;
                        ClearResponse();
                        sceneQuery_ = std::move(sceneQuery);
                        patchSource_ = {std::move(offeredSources), std::move(offeredModel), turn_};
                        if (patchSource_.sources.empty())
                            patchSource_.turn = 0;
                        patchReview_.reset();
                        patchDestination_.clear();
                        patchDestinations_.clear();
                        return true;
                    }
                } catch (const std::bad_alloc &) {
                    status_ = "failed";
                }
                submittedPrompt_.reset();
                submittedReference_.reset();
                return false;
            }

            /** @brief Keeps the latest safe prefix when a transient display allocation fails. */
            void PollLiveResponse() {
                if (!liveDraft_)
                    return;
                try {
                    if (auto updated = liveDraft_->DisplayIfChanged(displayedDraftBytes_))
                        response_ = std::move(*updated);
                } catch (const std::bad_alloc &) {
                    // Live display is optional while the worker still owns the terminal response.
                }
            }

            /** @brief Removes the transient prefix before a completion or cancellation becomes visible. */
            void WithdrawLiveResponse() {
                if (!liveDraft_)
                    return;
                liveDraft_.reset();
                response_.clear();
            }

            void PollReply() {
                auto completion = background_->Poll();
                if (!completion)
                    return;
                cloudProfileBusy_ = false;
                WithdrawLiveResponse();
                if (completion->state != BackgroundTurn::CompletionState::Abandoned) {
                    try {
                        AdoptCompletion(*completion);
                    } catch (const std::exception &) {
                        FailTurn();
                    }
                }
                submittedPrompt_.reset();
                submittedReference_.reset();
                activeModelRoute_.reset();
            }

            /** @brief Installs the current durable binding without resolving its key. */
            void Adopt(CloudProfileReply &result) {
                if (result.outcome.HasError()) {
                    status_ = "cloud_profile_failed";
                    return;
                }
                cloudProfile_ = std::move(result.outcome).Value();
                cloudProfileAdmitted_ = true;
                if (cloudProfile_) {
                    cloudEndpoint_ = cloudProfile_->endpoint;
                    cloudModel_ = cloudProfile_->model;
                }
                status_ = result.status;
            }

            void AdoptCompletion(BackgroundTurn::Completion &completion) {
                using State = BackgroundTurn::CompletionState;
                if (completion.state == State::Cancelled) {
                    status_ = "cancelled";
                    history_.FinishRecovery(AgentHistoryMessageState::Cancelled);
                    return;
                }
                if (completion.state == State::Failed) {
                    FailTurn();
                    return;
                }
                std::visit([this](auto &result) {
                    Adopt(result);
                }, *completion.reply);
            }

            void FailTurn() {
                status_ = "failed";
                history_.FinishRecovery(AgentHistoryMessageState::Failed);
            }

            void Adopt(ProviderDiscovery &discovery) {
                if (!discovery.outcome.Succeeded()) {
                    models_.clear();
                    RememberModelRetry(BoundedModelRetryAfter(discovery.outcome.error->code, discovery.outcome.error->retryAfter));
                    status_ = FailureKey(discovery.outcome.error->code, cloudMode_);
                    return;
                }
                std::erase_if(discovery.models, [](const ModelDescriptor &model) {
                    return model.id.empty() || model.id.size() > 256;
                });
                discovery.models.resize(std::min(discovery.models.size(), std::size_t{64}));
                models_ = std::move(discovery.models);
                selection_ = -1;
                status_ = models_.empty() ? "no_models" : nullptr;
            }

            /** @brief Keeps planning replies out of conversation persistence and source-patch ingestion. */
            void Adopt(EditPlanReply &result) {
                if (!editPlan_ || editPlan_->turn != result.turn)
                    return;
                if (const auto failure = result.review.ProviderFailure(editPlan_->context)) {
                    RememberModelRetry(failure->retryAfter);
                    status_ = FailureKey(failure->code, false);
                } else if (const auto status = result.review.Status(); status == AgentTurnStatus::BudgetExceeded) {
                    status_ = "request_budget_exceeded";
                } else if (status == AgentTurnStatus::TimedOut) {
                    status_ = "xr_edit_plan_timeout";
                }
                const auto context = editPlan_->context;
                EditorScenePlanImpact impact;
                const bool ready = result.review.ReadSceneImpact(context, impact);
                if (!editPlan_ || editPlan_->turn != result.turn)
                    return;
                if (ready)
                    editPlan_->impact.emplace(std::move(impact));
                editPlan_->review.emplace(std::move(result.review));
            }

            void Adopt(AgentTurnResult &result) {
                if (result.status == AgentTurnStatus::ContextDenied) {
                    status_ = result.contextError == Security::AgentPolicyReason::StaleAuthority ? "context_stale" : "context_unavailable";
                    history_.FinishRecovery(AgentHistoryMessageState::Incomplete);
                    return;
                }
                if (result.status == AgentTurnStatus::Completed && !result.messages.empty()) {
                    response_ = std::move(result.messages.back().text);
                    modelUsage_ = result.finalUsage;
                    status_ = response_.empty() ? "empty_response" : nullptr;
                    auto &draft = cloudMode_ ? cloudPrompt_ : prompt_;
                    if (sentFromComposer_ && !response_.empty() && draft == visiblePrompt_)
                        draft.clear();
                    if (!cloudMode_) {
                        CapturePatchReview();
                        ReviewCompleted(result);
                    }
                    return;
                }
                RememberModelRetry(result.retryAfter);
                status_ = TurnFailureKey(result, cloudMode_);
                if (cloudMode_)
                    return;
                history_.FinishRecovery(result.status == AgentTurnStatus::Cancelled ? AgentHistoryMessageState::Cancelled
                                                                                    : AgentHistoryMessageState::Failed);
            }

            /** @brief Publishes the completed worker preview for explicit consent on the editor lane. */
            void Adopt(ContextReview &review) {
                if (review.outcome.HasError()) {
                    status_ = review.unavailable;
                    return;
                }
                contextPreview_.emplace(std::move(review.outcome).Value());
                status_ = nullptr;
            }

            /** @brief Keeps context-bearing replies ephemeral and proposes only host-issued reference metadata. */
            void ReviewCompleted(const AgentTurnResult &result) {
                if (submittedReference_) {
                    if (submittedReference_->kind != AgentHistoryReferenceKind::ToolCall ||
                        std::ranges::any_of(result.messages, [](const ModelMessage &message) {
                        return message.role == ModelRole::Tool;
                    }))
                        history_.ReviewReference(submittedProject_, *submittedReference_);
                    return;
                }
                const auto reported = result.finalUsage.value_or(ModelUsage{});
                const auto usage = AgentHistoryUsage::FromReported(reported.inputTokens, reported.outputTokens);
                if (history_.HasRecovery())
                    history_.ReviewRecoveryAnswer(response_, usage);
                else if (!response_.empty() && submittedPrompt_)
                    history_.Review(submittedProject_, *submittedPrompt_, response_, usage);
            }

            std::string endpoint_;
            std::string model_;
            std::string prompt_;
            std::string response_;
            std::string visiblePrompt_;
            bool sentFromComposer_{};
            std::optional<ModelUsage> modelUsage_;
            std::map<std::string, ReviewButtonPresentation, std::less<>> buttonLabels_;
            std::shared_ptr<EditorCloudModelProfileStore> cloudProfiles_;
            ImGuiID lastActionFocus_{};
            bool modelOpen_{};
            bool toolsOpen_{};
            bool cloudMode_{};
            bool cloudProfileBusy_{};
            bool cloudProfileRead_{};
            bool cloudProfileAdmitted_{};
            std::string cloudEndpoint_;
            std::string cloudModel_;
            std::string cloudPrompt_;
            std::optional<EditorCloudModelProfile> cloudProfile_;
            std::optional<CloudTurnReview> cloudReview_;
            std::vector<ModelDescriptor> models_;
            decltype(PanelContext::sceneObjectCount) sceneCount_;
            std::function<std::optional<AgentSceneSelectionSnapshot>(AgentSceneSelectionPurpose)> captureSceneSelection_;
            decltype(PanelContext::captureAgentViewport) captureAgentViewport_;
            decltype(PanelContext::takeAgentViewportReview) takeAgentViewportReview_;
            std::function<std::optional<AgentEditorDiagnosticsSnapshot>()> captureEditorDiagnostics_;
            std::function<bool(SourceDocumentSnapshot &)> activeSource_;
            std::function<bool(SourceDocumentSnapshot &, SourceContextRange &)> activeSourceRange_;
            std::function<std::span<const SourceDocumentSnapshot>()> openSources_;
            decltype(PanelContext::requestSourceReview) requestSourceReview_;
            decltype(PanelContext::requestSourceReviewApply) requestSourceReviewApply_;
            decltype(PanelContext::requestSourceReviewUndo) requestSourceReviewUndo_;
            decltype(PanelContext::sourceReviewTransaction) sourceReviewTransaction_;
            decltype(PanelContext::requestSourceReviewValidation) requestSourceReviewValidation_;
            std::weak_ptr<const Proposals::SourceReviewAudit> sourceReviewActionAudit_;
            std::string sourceAuditLine_;
            Proposals::SourceReviewValidation sourceReviewActionValidation_{};
            bool sourceReviewActionCanRunTests_{};
            bool sourceReviewActionCanUndo_{};
            std::uint64_t sourceReviewActionRevision_{}; /**< Identifies the presented transaction and available actions. */
            decltype(PanelContext::requestMcpAudit) requestMcpAudit_;
            bool sourceApplyQueued_{};
            EditorLocalAgentPatchSource patchSource_;
            std::optional<EditorLocalAgentPatchReview> patchReview_;
            std::uint64_t patchApplyRevision_{}; /**< Changes with each presented review or accepted decision change. */
            std::optional<std::size_t> checkingFile_;
            std::vector<PatchDiagnostics> patchDiagnostics_;
            std::string patchDiagnosticLine_;
            std::string patchDestination_;
            std::vector<SourceDocumentId> patchDestinations_;
            std::shared_ptr<const Platform::IProjectReadFiles> projectFiles_;
            std::string projectReadIdentity_;
            std::string savedFilePath_;
            const IBuildOutputQuery *buildOutput_{};
            const Application::GameplayBuildService *gameplayBuilds_{};
            std::filesystem::path buildRoot_;
            std::string contextProject_;
            std::uint64_t contextGeneration_{};
            std::optional<CancellationSource> contextLifetime_;
            std::optional<EditorLocalAgentContext> contextPreview_;
            std::optional<SceneQueryReview> sceneQueryReview_;
            std::shared_ptr<BackgroundTurn> background_;
            const EditorModelProviderPolicy providerPolicy_;
            EditorProviderOperationBudget providerBudget_;
            std::optional<ModelRoute> activeModelRoute_;
            std::map<ModelRoute, std::chrono::steady_clock::time_point> modelRetryDeadlines_;
            EditorLocalAgentHistory history_;
            std::shared_ptr<AgentHistoryLiveDraft> liveDraft_;
            std::shared_ptr<SceneQueryProgress> sceneQuery_;
            std::size_t displayedDraftBytes_{};
            std::optional<PlainReplay> plainReplay_;
            Input::InputRouter *inputRouter_{};
            Input::InputContextToken textInput_;
            bool textFieldActive_{};
            std::optional<std::string> submittedPrompt_;
            std::optional<AgentHistoryReference> submittedReference_;
            AgentHistoryProjectRevision submittedProject_;
            int selection_{-1};
            const char *status_{};
            std::uint64_t turn_{};
            bool awaitingCheckpoint_{};
            BuildContextChoice buildContextChoice_{BuildContextChoice::ActiveOutput};
            SourcePickerMode sourcePicker_{SourcePickerMode::None};
            bool retiredSourceChoices_{};
            std::size_t sourcePage_{};
            std::vector<SourceDocumentSnapshot> selectedOpenFiles_;
            DurableFileSystem &files_;
            IExternalProcessRunner *processes_{};
            EditorLocalAgentXrPointingPort pointing_;
            EditorImmersiveEditPlanningPort editPlanning_;
            std::optional<ImmersiveAuthoringContext> editPlanContext_;
            std::optional<EditPlanOffer> editPlanOffer_;
            std::optional<EditPlanState> editPlan_;
            std::optional<EditPlanRevisionConflict> editPlanRevisionConflict_;
            PatchWorker patchCheckpoint_; /**< Joins before panel teardown while the host's file service is alive. */
        };
    }  // namespace

    /** @copydoc EditorLocalAgentXrPointingPort::AppendCandidate */
    bool EditorLocalAgentXrPointingPort::AppendCandidate(Capture &capture, const std::uint64_t object) noexcept {
        auto *evidence = std::get_if<EditorLocalAgentXrPointingEvidence>(&capture);
        if (!evidence || evidence->count > evidence->objects.size())
            return false;
        const auto candidates = std::span{evidence->objects}.first(evidence->count);
        if (std::ranges::find(candidates, object) != candidates.end())
            return true;
        if (evidence->count == evidence->objects.size()) {
            capture = RequiresNarrowerTarget{evidence->worldGeneration, evidence->structuralRevision, evidence->mounted};
            return false;
        }
        evidence->objects[evidence->count++] = object;
        return true;
    }

    /** @copydoc EditorLocalAgentPanelHost::RegisterWith */
    void EditorLocalAgentPanelHost::RegisterWith(WorkspacePanelRegistry &registry) const {
        if (panel)
            registry.RegisterPanel(panel);
    }

    /** @copydoc MakeEditorLocalAgentPanel */
    EditorLocalAgentPanelHost MakeEditorLocalAgentPanel(const JobSystem &jobs, DurableFileSystem &files,
                                                        std::shared_ptr<EditorCloudModelProfileStore> cloudProfiles,
                                                        IExternalProcessRunner *processes, EditorImmersiveListening *listening,
                                                        const EditorModelProviderOptions options, EditorLocalAgentXrPointingPort pointing,
                                                        EditorImmersiveEditPlanningPort editPlanning,
                                                        const std::uint32_t historyArchiveIdleDays) {
        auto background = std::make_shared<BackgroundTurn>();
        auto panel = std::make_shared<LocalAgentPanel>(jobs, files, background, std::move(cloudProfiles), processes, listening, options,
                                                       std::move(pointing), std::move(editPlanning), historyArchiveIdleDays);
        return {panel, [background = std::move(background), owner = std::weak_ptr{panel}] {
            if (const auto current = owner.lock()) {
                current->Poll();
            } else {
                background->Abandon();
                static_cast<void>(background->Poll());
            }
        }};
    }
}  // namespace Horo::Editor
