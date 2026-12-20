#include "EditorMcpCommandPanel.h"

#include "EditorBuildMcpTools.h"
#include "EditorDebugCaptureMcpTools.h"
#include "EditorInspectionMcpTools.h"
#include "EditorMcpWorkspaceHost.h"
#include "EditorSourceMcpTools.h"
#include "EditorTestMcpTools.h"
#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/WorkspacePanelContext.h"
#include "Horo/Mcp/McpInProcessAdapter.h"
#include "Horo/Platform/SecureRandom.h"
#include "Horo/Runtime/Input.h"
#include "Horo/Security/SecureMemory.h"
#include "WorkspaceLivePipe.h"
#include "WorkspaceLiveProtocol.h"

#include <array>
#include <optional>
#include <utility>

namespace Horo::Editor {
    /** @copydoc IWorkspacePanel::OnAttach */
    void EditorMcpCommandPanel::OnAttach(PanelContext &context) {
        Attach(context.projectIdentity, context.inputRouter);
    }

    /** @copydoc IWorkspacePanel::DrawPanel */
    void EditorMcpCommandPanel::DrawPanel(const ImVec2 &, const ImVec2 &size, const EditorWorkspaceViewModel &,
                                          EditorWorkspaceViewCommandData &, const EditorGuiContext &context) {
        Draw(size, context.localization, context.theme.fonts);
    }

    namespace {
        using Json = nlohmann::json;
        using Application::Internal::WorkspaceLivePipe;

        /** @brief Exact choices displayed at local client admission. */
        struct CommandPack {
            const char *label;
            std::array<std::string_view, 2> grants;
            EditorMcpWorkspaceSessionUse use{EditorMcpWorkspaceSessionUse::Commands};
        };

        constexpr std::array Packs{
            CommandPack{"open_source", {EditorSourcePresentationGrant, {}}},
            CommandPack{"open_build", {EditorBuildExecutionGrant, EditorBuildObservationGrant}},
            CommandPack{"open_tests", {EditorTestExecutionGrant, EditorTestObservationGrant}},
            CommandPack{"open_inspection", {EditorSceneInspectionGrant, {}}},
            CommandPack{"open_scene_proposals",
                        {EditorSceneInspectionGrant, EditorSceneProposalGrant},
                        EditorMcpWorkspaceSessionUse::LocalScenePlanning},
            CommandPack{"open_debug_capture", {EditorDebugCaptureGrant, {}}},
        };
        constexpr CommandPack LiveScenePack{"open_live_workspace", {EditorSceneInspectionGrant, EditorSceneProposalGrant}};

        /** @brief Creates an isolated local address scoped to this explicitly enabled session. */
        std::optional<std::string> NewWorkspaceAddress() {
            auto random = Platform::CreateNativeSecureRandomSource();
            std::array<std::byte, WorkspaceLivePipe::TokenLength / 2> bytes{};
            if (!random || random->Fill(bytes).HasError())
                return std::nullopt;
            constexpr std::string_view hex{"0123456789abcdef"};
            std::string value;
            value.reserve(WorkspaceLivePipe::TokenLength);
            for (const auto byte : bytes) {
                const auto number = std::to_integer<unsigned>(byte);
                value.push_back(hex[number >> 4]);
                value.push_back(hex[number & 15]);
            }
            return value;
        }

        /** @brief Keeps approved bytes independent of the editor input widgets. */
        struct Review {
            Mcp::McpRequest request;
            std::uint64_t challenge{};
        };

        /** @brief Keep polling an approved operation even if the user has moved to another draft. */
        struct PendingCommand {
            std::uint64_t id;
            bool showFeedback{true};
        };

        /** @brief Authenticated, editor-local client and explicit per-request approval surface. */
        class CommandPanel final : public EditorMcpCommandPanel {
        public:
            explicit CommandPanel(EditorMcpWorkspaceHost &host) : EditorMcpCommandPanel("workspace.mcp_commands"), host_(host) {}

            std::string GetId() const override {
                return "horo.mcp_commands";
            }

            std::string GetDisplayName() const override {
                return "workspace.mcp_commands.title";
            }

            WorkspaceDockArea GetDefaultDockArea() const override {
                return WorkspaceDockArea::Right;
            }

            std::vector<std::string> GetObservedEventTypes() const override {
                return {};
            }

            void Attach(const std::string_view project, Input::InputRouter *input) override {
                OnDetach();
                project_ = project;
                input_ = input;
            }

            void OnDetach() override {
                CloseClient();
                project_.clear();
                input_ = nullptr;
            }

            void Hide() override {
                inputFocus_.Reset();
                if (!external_)
                    Decide(false);
            }

            void Pump() override {
                if (client_ && !client_->Session().IsValid())
                    CloseClient();
                if (client_) {
                    PumpExternal();
                    PollOperation();
                }
            }

            void DrawIcon(ImDrawList *draw, const ImVec2 &p, const ImVec2 &size, const ImU32 color) override {
                const auto point = [&](const float x, const float y) {
                    return ImVec2{p.x + x * size.x, p.y + y * size.y};
                };
                draw->AddRect(point(0.12F, 0.22F), point(0.88F, 0.78F), color, size.x * 0.1F);
                draw->AddLine(point(0.3F, 0.39F), point(0.43F, 0.5F), color);
                draw->AddLine(point(0.43F, 0.5F), point(0.3F, 0.61F), color);
                draw->AddLine(point(0.53F, 0.61F), point(0.71F, 0.61F), color);
            }

            void Draw(const ImVec2 &size, const ILocalizationService &locale, const Theme::Fonts &fonts) override {
                ImGui::BeginChild("##McpCommands", size, false, ImGuiWindowFlags_NoSavedSettings);
                ImGui::TextUnformatted(LocalizedText(locale, "project").c_str());
                Describe(fonts, project_);
                if (client_) {
                    DrawSession(locale, fonts);
                } else {
                    for (const auto &pack : Packs)
                        if (Button(locale, pack.label, !project_.empty()))
                            Open(pack);
                    if (WorkspaceLivePipe::Supported() && Button(locale, LiveScenePack.label, !project_.empty()))
                        OpenExternal();
                }
                if (message_)
                    Describe(fonts, LocalizedText(locale, message_));
                if (!result_.empty())
                    Describe(fonts, result_);
                ImGui::EndChild();
            }

        private:
            /** @brief Presents locale-independent protocol values without format-string interpretation. */
            static void Describe(const Theme::Fonts &fonts, const std::string &text) {
                Ui::WrappedText(ImGui::GetContentRegionAvail().x, text, Theme::Text(), fonts);
            }

            /** @brief Draws a stable, translated action using the shared editor control. */
            bool Button(const ILocalizationService &locale, const char *key, const bool enabled = true) const {
                const auto label = LocalizedText(locale, key) + "###" + key;
                return Ui::Button({.label = label.c_str(),
                                   .variant = Ui::ButtonVariant::Secondary,
                                   .enabled = enabled,
                                   .style = {.width = Ui::StyleWidth::FillAvailable}});
            }

            /** @brief Opens only the capability group explicitly chosen by the operator. */
            void Open(const CommandPack &pack, std::string client = "editor-command-panel") {
                std::vector<std::string> grants;
                for (const auto grant : pack.grants)
                    if (!grant.empty())
                        grants.emplace_back(grant);
                auto opened = host_.Open(std::move(client), std::move(grants), pack.use);
                if (opened.HasError()) {
                    message_ = "unavailable";
                    return;
                }
                client_ = std::move(opened).Value();
                auto listed = client_->Call({.id = "list", .method = "tools/list"});
                if (listed.HasError()) {
                    CloseClient();
                    message_ = "unavailable";
                    return;
                }
                for (const auto &entry : listed.Value().at("tools"))
                    tools_.push_back(entry.at("name").get<std::string>());
                message_ = nullptr;
            }

            /** @brief Opens a local peer route only after the operator explicitly enables it. */
            void OpenExternal() {
                auto address = NewWorkspaceAddress();
                if (!address) {
                    message_ = "unavailable";
                    return;
                }
                auto pipe = WorkspaceLivePipe::Listen(*address);
                if (pipe.HasError()) {
                    message_ = "unavailable";
                    return;
                }
                Open(LiveScenePack, "workspace-cli");
                if (client_) {
                    address_ = std::move(*address);
                    external_.emplace(std::move(pipe).Value());
                }
            }

            /** @brief Withdraws exact approval and closes only the active panel client. */
            void CloseClient() {
                Decide(false);
                external_.reset();
                address_.clear();
                externalPhase_ = ExternalPhase::Waiting;
                inputFocus_.Reset();
                if (client_ && client_->Session().IsValid())
                    static_cast<void>(host_.CloseSession());
                client_.reset();
                tools_.clear();
                selected_.clear();
                arguments_.clear();
                operation_.reset();
                ClearFeedback();
            }

            /** @brief A different tool or argument edit retires only the previous draft's feedback. */
            void ClearFeedback() {
                result_.clear();
                message_ = nullptr;
                if (operation_)
                    operation_->showFeedback = false;
            }

            /** @brief Renders either the exact pending request or the editable command draft. */
            void DrawSession(const ILocalizationService &locale, const Theme::Fonts &fonts) {
                if (Button(locale, "close")) {
                    CloseClient();
                    return;
                }
                if (review_) {
                    Describe(fonts, LocalizedText(locale, "approve_hint"));
                    Describe(fonts, review_->request.params.dump());
                    if (Button(locale, "approve")) {
                        Decide(true);
                    } else if (Button(locale, "deny")) {
                        Decide(false);
                    }
                    return;
                }
                if (external_) {
                    Describe(fonts, LocalizedText(locale, "live_workspace_session"));
                    Describe(fonts, address_);
                    if (Button(locale, "copy_live_workspace_session"))
                        ImGui::SetClipboardText(address_.c_str());
                    return;
                }
                DrawDraft(locale, fonts);
            }

            /** @brief Keeps a completed reply visible only while its command draft is unchanged. */
            void DrawDraft(const ILocalizationService &locale, const Theme::Fonts &fonts) {
                for (const auto &tool : tools_) {
                    if (Ui::Button({.label = tool.c_str(),
                                    .variant = Ui::ButtonVariant::Secondary,
                                    .style = {.width = Ui::StyleWidth::FillAvailable}}) &&
                        selected_ != tool) {
                        selected_ = tool;
                        ClearFeedback();
                    }
                }
                if (!selected_.empty()) {
                    Describe(fonts, selected_);
                    DrawArguments(locale, fonts);
                }
            }

            /** @brief Captures bounded JSON and holds the text keyboard context only while the widget is active. */
            void DrawArguments(const ILocalizationService &locale, const Theme::Fonts &fonts) {
                ImGui::TextUnformatted(LocalizedText(locale, "arguments").c_str());
                if (Ui::InputTextControl("##CommandArguments", arguments_, 4096, fonts))
                    ClearFeedback();
                if (!ImGui::IsItemActive())
                    inputFocus_.Reset();
                else if (input_ && !inputFocus_.IsActive())
                    inputFocus_ =
                        input_->PushContext(Input::InputContextId{"editor.mcp_commands.text"}, Input::InputContextKind::FocusedGuiWidget);
                if (Button(locale, "review", !operation_))
                    BeginRequest();
            }

            /** @brief Validates the selected tool and stages exact approval for side effects. */
            void BeginRequest() {
                auto args = arguments_.empty() ? Json::object() : Json::parse(arguments_, nullptr, false);
                if (!args.is_object()) {
                    message_ = "invalid";
                    return;
                }
                BeginRequest(selected_, std::move(args));
            }

            /** @brief Reuses the existing project-bound owner and visible approval for local and terminal requests. */
            void BeginRequest(const std::string &tool, Json arguments) {
                auto *session = host_.ActiveSession();
                if (!session)
                    return;
                const auto effect = session->ToolEffect(tool);
                if (effect.HasError()) {
                    message_ = "unavailable";
                    ReplyToExternal(false);
                    return;
                }
                Mcp::McpRequest request{.id = ++requestId_,
                                        .method = "tools/call",
                                        .params = {{"name", tool}, {"arguments", std::move(arguments)}}};
                ClearFeedback();
                inputFocus_.Reset();
                if (effect.Value() == Mcp::McpToolEffect::Query) {
                    Submit(request);
                    return;
                }
                const auto challenge = session->RequestApproval(request);
                if (challenge.HasError()) {
                    message_ = "unavailable";
                    ReplyToExternal(false);
                    return;
                }
                review_ = Review{std::move(request), challenge.Value()};
            }

            /** @brief Submits the exact approved request and tracks its controller result across frames. */
            void Submit(const Mcp::McpRequest &request) {
                const auto accepted = client_->Call(request);
                if (accepted.HasError()) {
                    message_ = "rejected";
                    ReplyToExternal(false);
                    return;
                }
                operation_ = PendingCommand{accepted.Value().at("operationId").get<std::uint64_t>()};
                message_ = "queued";
            }

            /** @brief Consumes this panel's visible review once and drops it on denial or departure. */
            void Decide(const bool approved) {
                auto review = std::exchange(review_, std::nullopt);
                if (!review)
                    return;
                auto *session = host_.ActiveSession();
                if (!session || !client_ || !client_->Session().IsValid() || session->Decide(review->challenge, approved).HasError()) {
                    message_ = "rejected";
                    ReplyToExternal(false);
                    return;
                }
                if (approved) {
                    Submit(review->request);
                } else {
                    message_ = "denied";
                    ReplyToExternal(false);
                }
            }

            /** @brief Polls one bounded controller result; native work remains owned by its application service. */
            void PollOperation() {
                if (!operation_)
                    return;
                const auto status = client_->Call({.id = "read", .method = "operations/get", .params = {{"operationId", operation_->id}}});
                if (status.HasError()) {
                    FinishOperation(false, Json{});
                    return;
                }
                const auto &view = status.Value();
                const auto &state = view.at("status").get_ref<const std::string &>();
                if (state == "queued" || state == "running")
                    return;
                const bool succeeded = state == "succeeded";
                FinishOperation(succeeded, view.at(succeeded ? "result" : "error"));
            }

            /** @brief Finish delivery independently of whether the local draft still shows this response. */
            void FinishOperation(const bool succeeded, const Json &payload) {
                if (operation_->showFeedback) {
                    message_ = succeeded ? "completed" : "rejected";
                    if (!payload.is_null())
                        result_ = payload.dump();
                }
                ReplyToExternal(succeeded, payload);
                operation_.reset();
            }

            /** @brief Keeps one request outstanding until its owner replies or the terminal disconnects. */
            void PumpExternal() {
                if (!external_)
                    return;
                auto packet = external_->Receive();
                if (packet.HasError()) {
                    DropExternalPeer();
                    return;
                }
                if (!packet.Value())
                    return;
                if (externalPhase_ != ExternalPhase::Waiting) {
                    DropExternalPeer();
                    return;
                }
                externalPhase_ = ExternalPhase::InFlight;
                auto message = Application::Internal::DecodeWorkspaceLiveRequest(*packet.Value());
                if (!message) {
                    ReplyToExternal(false);
                    return;
                }
                BeginRequest(message->tool, std::move(message->arguments));
            }

            /** @brief Drops rejected or disconnected peers without retiring the GUI workspace. */
            void DropExternalPeer() {
                external_->DropPeer();
                externalPhase_ = ExternalPhase::Waiting;
                Decide(false);
                if (operation_) {
                    if (auto *session = host_.ActiveSession())
                        static_cast<void>(session->CancelRequest(operation_->id));
                    operation_.reset();
                }
            }

            /** @brief Leaves the connection alive until the terminal has read its reply. */
            void ReplyToExternal(const bool succeeded, const Json &result = {}) {
                if (!external_ || externalPhase_ != ExternalPhase::InFlight)
                    return;
                const auto reply = Application::Internal::EncodeWorkspaceLiveReply(succeeded, result);
                externalPhase_ = ExternalPhase::Replied;
                if (external_->Send(reply).HasError()) {
                    external_->DropPeer();
                    externalPhase_ = ExternalPhase::Waiting;
                }
            }

            EditorMcpWorkspaceHost &host_;
            Input::InputRouter *input_{};
            Input::InputContextToken inputFocus_;
            std::shared_ptr<const Mcp::McpInProcessAdapter> client_;
            std::string project_;
            std::vector<std::string> tools_;
            std::string selected_;
            std::string arguments_;
            std::string result_;
            std::optional<Review> review_;
            std::optional<PendingCommand> operation_;
            enum class ExternalPhase {
                Waiting,
                InFlight,
                Replied
            };
            std::optional<WorkspaceLivePipe> external_;
            std::string address_;
            ExternalPhase externalPhase_{ExternalPhase::Waiting};
            std::uint64_t requestId_{};
            const char *message_{};
        };
    }  // namespace

    /** @copydoc MakeEditorMcpCommandPanel */
    std::shared_ptr<EditorMcpCommandPanel> MakeEditorMcpCommandPanel(EditorMcpWorkspaceHost &host) {
        return std::make_shared<CommandPanel>(host);
    }
}  // namespace Horo::Editor
