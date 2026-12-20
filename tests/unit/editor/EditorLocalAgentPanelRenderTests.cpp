#include "../../../apps/HoroEditor/app/EditorCloudModelProfile.h"
#include "../../../apps/HoroEditor/app/EditorLocalAgentPanel.h"
#include "../../../apps/HoroEditor/app/EditorLocalAgentPatch.h"
#include "../../../apps/HoroEditor/app/EditorLocalAgentPatchCheckpoint.h"
#include "../../support/AllocationProbe.h"
#include "../../support/CloudModelCredentialProbe.h"
#include "../../support/NativePublicationFiles.h"
#include "../../support/OwnedTestDirectory.h"
#include "../../support/SourceDocumentTestProject.h"
#include "../mcp/McpAuthorizationTestSupport.h"
#include "EditorCommandMcpSession.h"
#include "EditorInspectionMcpTools.h"
#include "EditorLocalAgentContext.h"
#include "EditorLocalAgentHistory.h"
#include "Horo/Editor/IWorkspacePanel.h"
#include "Horo/Editor/ProjectMutation.h"
#include "Horo/Editor/SceneTransactionPolicy.h"
#include "Horo/Editor/SourceFileOpenService.h"
#include "Horo/Editor/WorkspaceMcpControls.h"
#include "Horo/Editor/WorkspacePanelContext.h"
#include "Horo/Editor/WorkspacePanelHost.h"
#include "Horo/Editor/WorkspacePanelPresentation.h"
#include "Horo/Editor/WorkspacePanelRegistry.h"
#include "Horo/Foundation/Logging/Logger.h"
#include "Horo/Foundation/Logging/StructuredLogStore.h"
#include "Horo/Foundation/Platform.h"
#include "Horo/Mcp/McpErrors.h"
#include "Horo/Platform/SecureRandom.h"
#include "Horo/Security/CredentialStore.h"
#include "Horo/XR/XRTrackingSnapshot.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/source/EditorSourceReviewCommands.h"
#include "editor/source_editor/SourceEditorSession.h"
#include "editor/source_editor/SourceReviewApplication.h"
#include "editor/source_editor/SourceReviewHistory.h"
#include "editor/source_editor/SourceReviewOverlay.h"
#include "helpers/editor_ui/HeadlessEditorGuiFixture.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstdlib>
#include <format>
#include <fstream>
#include <functional>
#include <future>
#include <imgui_internal.h>
#include <span>
#include <stdexcept>
#include <thread>
#include <utility>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;
    using Horo::TestSupport::CloudCredentialProbe;

    struct LocalAgentFixture final {
        Editor::Tests::EditorGuiContextFixture gui;
        JobSystem jobs;
        NativeDurableFileSystem files;
        WorkspacePanelRegistry panels;
        Input::InputContextToken workspace{
            gui.input.PushContext(Input::InputContextId{"workspace"}, Input::InputContextKind::EditorWorkspace)};
        Input::RawInputCollector collector;
        WorkspacePanelPresentation presentation;
        DocumentIdentityRegistry documents;
        WorkspacePanelHost tabHost{presentation, documents};
        EditorWorkspaceViewCommandData command;
        EditorLocalAgentPanelHost agent;

        explicit LocalAgentFixture(const std::string locale, const std::function<void(PanelContext &)> &configure = {},
                                   std::shared_ptr<EditorCloudModelProfileStore> profiles = {}, EditorModelProviderOptions options = {},
                                   const bool enabled = true, EditorLocalAgentXrPointingPort pointing = {},
                                   EditorImmersiveEditPlanningPort editPlanning = {}, const std::size_t ioWorkerCount = 0)
            : jobs(JobSystemConfig{.workerCount = 1, .maxQueuedJobs = 8, .ioWorkerCount = ioWorkerCount}),
              agent(enabled ? MakeEditorLocalAgentPanel(jobs, files, std::move(profiles), nullptr, nullptr, options, std::move(pointing),
                                                        std::move(editPlanning))
                            : EditorLocalAgentPanelHost{}) {
            ImGui::GetIO().IniFilename = nullptr;
            ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
            const auto catalog = std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor" / (locale + ".json");
            REQUIRE(gui.localization.LoadCatalogFile(catalog));
            REQUIRE(gui.localization.Prepare(LocaleTag{locale}));
            REQUIRE(gui.localization.ActivatePrepared());
            agent.RegisterWith(panels);
            PanelContext ctx{.dataBus = gui.editorEvents,
                             .inputRouter = &gui.input,
                             .workspaceInputContext = &workspace,
                             .projectIdentity = "layout-test"};
            if (configure)
                configure(ctx);
            panels.AttachAll(ctx);
            InputFrame(1);
        }

        ~LocalAgentFixture() {
            panels.DetachAll();
            Theme::ApplyUiScale(100, 1.0F);
        }

        void InputFrame(const Input::FrameNumber number) {
            collector.BeginFrame(number);
            gui.input.BeginFrame(collector.Commit());
        }

        void Draw(const float width, const bool show = true, std::string *drawnText = nullptr) {
            agent.Poll();
            gui.imgui.BeginFrame();
            ImGui::SetNextWindowPos({0, 0});
            ImGui::SetNextWindowSize({width, 750});
            ImGui::Begin("Chat dock fixture", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
            if (drawnText)
                ImGui::LogToBuffer();
            if (show && agent.panel)
                agent.panel->DrawChat(ImGui::GetContentRegionAvail(), command, gui.context);
            if (drawnText) {
                *drawnText = ImGui::GetCurrentContext()->LogBuffer.c_str();
                ImGui::LogFinish();
            }
            ImGui::End();
            gui.imgui.EndFrame();
        }

        ImGuiWindow *ChatWindow() const {
            for (auto *window : ImGui::GetCurrentContext()->Windows) {
                if (window->Active && window->ParentWindow && std::string_view{window->Name}.find("##LocalAgent") != std::string_view::npos)
                    return window;
            }
            return nullptr;
        }

        ImGuiWindow *Composer() const {
            for (auto *window : ImGui::GetCurrentContext()->Windows)
                if (window->Active && window->ParentWindow &&
                    std::string_view{window->Name}.find("##ChatComposer") != std::string_view::npos &&
                    window->ParentWindow->ParentWindow == nullptr)
                    return window;
            return nullptr;
        }

        void OpenModel(const bool cloud = false) {
            Draw(420);
            auto *composer = Composer();
            REQUIRE(composer);
            ImGui::FocusWindow(composer);
            ImGui::ActivateItemByID(composer->GetID(
                gui.localization.Get("editor", cloud ? "workspace.local_agent.chat_cloud" : "workspace.local_agent.chat_local").c_str()));
            Draw(420);
            Draw(420);
        }

        void ToggleTools() {
            auto *composer = Composer();
            REQUIRE(composer);
            ImGui::FocusWindow(composer);
            ImGui::ActivateItemByID(ImHashStr("##icon-button", 0, composer->GetID("##Attachments")));
            Draw(420);
            Draw(420);
        }

        ImGuiWindow *Owner(const std::string_view id) const {
            if (id == "##Prompt" || id == "##CloudPrompt" || id == "###ask" || id == "###cloud_review")
                return Composer();
            return ChatWindow();
        }

        void Activate(const char *id, const bool text = false) {
            auto *chat = Owner(id);
            REQUIRE(chat);
            ImGui::FocusWindow(chat);
            ImGui::ActivateItemByID(chat->GetID(id));
            if (text)
                ImGui::GetCurrentContext()->NavNextActivateFlags = ImGuiActivateFlags_PreferInput;
            Draw(420);
        }

        /** @brief Selects a source row in this fixture's initial workspace attachment. */
        void SelectOpenFile(const SourceDocumentSnapshot &source) {
            auto *chat = ChatWindow();
            REQUIRE(chat);
            constexpr std::uint64_t InitialWorkspaceGeneration = 1;
            const auto row =
                std::format("{:x}/{:x}/{:x}", InitialWorkspaceGeneration, source.Identity().instance.Value(), source.Revision());
            ImGui::FocusWindow(chat);
            ImGui::ActivateItemByID(ImHashStr("###context_file_add", 0, chat->GetID(row.c_str())));
            Draw(420);
        }

        ImGuiID SourceApplyId(const std::uint64_t revision, const char *label = "###source_patch_apply") const {
            auto *chat = ChatWindow();
            REQUIRE(chat);
            const int high = static_cast<int>(revision >> 32U);
            const int low = static_cast<int>(revision & 0xffffffffU);
            const auto seed = ImHashData(&low, sizeof low, chat->GetID(high));
            return ImHashStr(label, 0, seed);
        }

        void ActivateSourceApply(const std::uint64_t revision, const char *label = "###source_patch_apply") {
            ImGui::FocusWindow(ChatWindow());
            ImGui::ActivateItemByID(SourceApplyId(revision, label));
            Draw(420);
        }

        void Enter(const char *id, const char *value) {
            Activate(id, true);
            REQUIRE(ImGui::GetActiveID() == Owner(id)->GetID(id));
            ImGui::GetIO().AddInputCharactersUTF8(value);
            Draw(420);
        }

        std::string DrawnText(const float width = 420) {
            std::string text;
            Draw(width, true, &text);
            return text;
        }
    };

    /** @brief Pumps until an observable transport or presentation condition occurs, with a finite test deadline. */
    template <typename Condition> bool Await(Condition condition) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{5};
        do {
            if (condition())
                return true;
            std::this_thread::sleep_for(std::chrono::milliseconds{5});
        } while (std::chrono::steady_clock::now() < deadline);
        return false;
    }

    TEST_CASE("Agent history settles the original response after write queue pressure", "[editor][agent][gui][history]") {
        using Agent::AgentHistoryMessageState;
        const bool manualRetry = GENERATE(false, true);
        Horo::Tests::OwnedTestDirectory directory{"agent-history-settlement"};
        const auto root = std::filesystem::canonical(directory.Path());
        NativeDurableFileSystem files;
        JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 1, .ioWorkerCount = 1}};
        Editor::Tests::EditorGuiContextFixture gui;
        const auto catalog = std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor/en-US.json";
        REQUIRE(gui.localization.LoadCatalogFile(catalog));
        REQUIRE(gui.localization.Prepare(LocaleTag{"en-US"}));
        REQUIRE(gui.localization.ActivatePrepared());
        ImGui::GetIO().IniFilename = nullptr;
        ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        {
            EditorLocalAgentHistory history{jobs, files};
            history.Attach({root, "history-pressure"});
            REQUIRE(Await([&] {
                static_cast<void>(history.Poll());
                return history.CanReviewRecovery();
            }));
            REQUIRE(history.ReviewRecoveryPrompt("A recoverable prompt"));
            const auto draw = [&](const char *action = nullptr) {
                constexpr auto windowName = "History settlement fixture";
                if (action) {
                    auto *window = ImGui::FindWindowByName(windowName);
                    REQUIRE(window);
                    ImGui::FocusWindow(window);
                    ImGui::ActivateItemByID(window->GetID(action));
                }
                gui.imgui.BeginFrame();
                ImGui::SetNextWindowPos({0, 0});
                ImGui::SetNextWindowSize({460, 500});
                ImGui::Begin(windowName);
                ImGui::LogToBuffer();
                static_cast<void>(history.Draw(gui.context));
                const std::string text{ImGui::GetCurrentContext()->LogBuffer.c_str()};
                ImGui::LogFinish();
                ImGui::End();
                gui.imgui.EndFrame();
                return text;
            };
            static_cast<void>(draw());
            static_cast<void>(draw("Save and send request##history_recovery_start"));
            REQUIRE(Await([&] {
                return history.Poll();
            }));

            const auto release = std::make_shared<std::atomic_bool>();
            const auto started = std::make_shared<std::promise<void>>();
            auto running = started->get_future();
            auto blocker = jobs.Submit({.resource = JobResource::Io}, [release, started](const CancellationToken &stop) {
                started->set_value();
                while (!stop.IsCancellationRequested() && !release->load())
                    std::this_thread::sleep_for(std::chrono::milliseconds{1});
            });
            REQUIRE(blocker.HasValue());
            REQUIRE(running.wait_for(std::chrono::seconds{5}) == std::future_status::ready);
            auto queued = jobs.Submit({.resource = JobResource::Io}, [](const CancellationToken &) {
            });
            REQUIRE(queued.HasValue());

            history.FinishRecovery(AgentHistoryMessageState::Cancelled);
            CHECK(history.HasRecovery());
            if (manualRetry) {
                REQUIRE(Await([&] {
                    static_cast<void>(history.Poll());
                    return draw().find("Retry saving turn status") != std::string::npos;
                }));
            }
            release->store(true);
            REQUIRE(queued.Value().Wait().HasValue());
            if (manualRetry)
                static_cast<void>(draw("Retry saving turn status##history_recovery_retry_settlement"));
            REQUIRE(Await([&] {
                static_cast<void>(history.Poll());
                return !history.HasRecovery();
            }));
        }

        const auto reopened = Agent::AgentConversationStore::Open(files, root, "history-pressure", Agent::RedactHistoryDisplayText);
        const auto conversations = reopened.Conversations();
        REQUIRE(conversations.size() == 1);
        const auto &messages = conversations.front().messages;
        REQUIRE(messages.size() == 2);
        CHECK(messages.front().text == "A recoverable prompt");
        CHECK(messages.back().state == AgentHistoryMessageState::Cancelled);
        CHECK(messages.back().text.empty());
    }

    std::string_view FindLoggedButton(std::string_view log, std::string_view label);

    TEST_CASE("Saved conversations can page older recovered messages within their current project", "[editor][agent][gui][history]") {
        using namespace Agent;
        Horo::Tests::OwnedTestDirectory firstProject{"history-page-first"};
        Horo::Tests::OwnedTestDirectory secondProject{"history-page-second"};
        const auto firstRoot = std::filesystem::canonical(firstProject.Path());
        const auto secondRoot = std::filesystem::canonical(secondProject.Path());
        NativeDurableFileSystem files;
        AgentConversationId firstConversation;
        {
            auto store = AgentConversationStore::Open(files, firstRoot, "layout-test", RedactHistoryDisplayText);
            REQUIRE(store.Availability() == AgentHistoryAvailability::Ready);
            const auto created = store.Create("First conversation", 1);
            REQUIRE(created.HasValue());
            firstConversation = created.Value();
            const auto begun = store.BeginTurn(firstConversation, "Original approved prompt", {}, 2);
            REQUIRE(begun.HasValue());
            const std::array references{AgentHistoryReference{AgentHistoryReferenceKind::Document, 41, 12}};
            REQUIRE(store
                        .Checkpoint(firstConversation, begun.Value(), AgentHistoryMessageState::Streaming, "Original approved draft",
                                    references, {15, 2}, 3)
                        .HasValue());
        }
        const auto recordTurns = [](AgentConversationStore &store, const AgentConversationId conversation, const std::string_view label) {
            for (std::size_t turn = 1; turn <= 5; ++turn) {
                const auto prompt = std::string{label} + " prompt " + std::to_string(turn);
                const auto answer = std::string{label} + " answer " + std::to_string(turn);
                REQUIRE(
                    store.RecordCompleted({.conversation = conversation, .userText = prompt, .now = turn + 3}, {answer, {}}).HasValue());
            }
        };
        {
            auto store = AgentConversationStore::Open(files, firstRoot, "layout-test", RedactHistoryDisplayText);
            REQUIRE(store.Availability() == AgentHistoryAvailability::Recovered);
            recordTurns(store, firstConversation, "First follow-up");
        }
        {
            auto store = AgentConversationStore::Open(files, secondRoot, "replacement-history", RedactHistoryDisplayText);
            REQUIRE(store.Availability() == AgentHistoryAvailability::Ready);
            const auto created = store.Create("Replacement conversation", 1);
            REQUIRE(created.HasValue());
            REQUIRE(created.Value() == firstConversation);
            recordTurns(store, created.Value(), "Replacement");
        }
        {
            const auto persisted = AgentConversationStore::Open(files, firstRoot, "layout-test", RedactHistoryDisplayText);
            REQUIRE(persisted.Availability() == AgentHistoryAvailability::Ready);
            REQUIRE(persisted.Conversations().size() == 1);
            REQUIRE(persisted.Conversations().front().messages.size() == 12);
        }

        LocalAgentFixture fixture{"en-US", [&](PanelContext &context) {
            context.projectFileRoot = &firstRoot;
        }, {}, {}, true, {}, {}, 1};
        const auto openSaved = [&] {
            std::string rendered;
            const bool available = Await([&] {
                rendered = fixture.DrawnText();
                return rendered.find("Saved conversations") != std::string::npos;
            });
            if (!available)
                UNSCOPED_INFO(rendered);
            REQUIRE(available);
            fixture.Activate("Saved conversations##history_manage");
            return fixture.DrawnText();
        };
        const auto press = [&](const ImGuiKey key) {
            ImGui::GetIO().AddKeyEvent(key, true);
            fixture.Draw(420);
            ImGui::GetIO().AddKeyEvent(key, false);
            fixture.Draw(420);
            fixture.Draw(420);
        };
        const auto activatePageAction = [&] {
            auto *chat = fixture.ChatWindow();
            REQUIRE(chat);
            const auto preceding = chat->GetID("Delete conversation##history_delete");
            ImGui::ClearActiveID();
            ImGui::FocusWindow(chat);
            ImGui::SetFocusID(preceding, chat);
            ImGui::SetNavCursorVisible(true);
            fixture.Draw(420);
            const auto *context = ImGui::GetCurrentContext();
            REQUIRE(context->NavWindow == chat);
            REQUIRE(context->NavId == preceding);
            REQUIRE(context->NavIdIsAlive);
            REQUIRE(context->NavFocusScopeId == chat->NavRootFocusScopeId);
            press(ImGuiKey_Tab);
            REQUIRE(context->NavWindow == chat);
            REQUIRE(context->NavId != preceding);
            REQUIRE(context->NavIdIsAlive);
            const auto focused = ImGui::WindowRectRelToAbs(chat, chat->NavRectRel[ImGuiNavLayer_Main]);
            CHECK(focused.GetHeight() > 0.0F);
            CHECK(focused.Min.y >= chat->InnerClipRect.Min.y - 1.0F);
            CHECK(focused.Max.y <= chat->InnerClipRect.Max.y + 1.0F);
            const auto action = context->NavId;
            press(ImGuiKey_Enter);
            return action;
        };

        const auto newest = openSaved();
        CHECK(newest.find("First follow-up prompt 2") != std::string::npos);
        CHECK(newest.find("First follow-up answer 5") != std::string::npos);
        CHECK(newest.find("First follow-up answer 1") == std::string::npos);
        CHECK(newest.find("Incomplete response") == std::string::npos);
        CHECK(newest.find("Messages 5–12 of 12") != std::string::npos);
        REQUIRE_FALSE(FindLoggedButton(newest, "Older messages").empty());
        const auto retiredOlderAction = activatePageAction();
        const auto older = fixture.DrawnText();
        CHECK(older.find("Messages 1–4 of 12") != std::string::npos);
        CHECK(older.find("Original approved prompt") != std::string::npos);
        CHECK(older.find("Original approved draft") != std::string::npos);
        CHECK(older.find("Incomplete response") != std::string::npos);
        CHECK(older.find("Source document reference #41 (revision 12)") != std::string::npos);
        CHECK(older.find("Input tokens 15") != std::string::npos);
        CHECK(older.find("First follow-up prompt 2") == std::string::npos);
        activatePageAction();
        CHECK(fixture.DrawnText().find("Messages 5–12 of 12") != std::string::npos);
        activatePageAction();
        CHECK(fixture.DrawnText().find("Original approved draft") != std::string::npos);

        fixture.panels.DetachAll();
        PanelContext replacement{.dataBus = fixture.gui.editorEvents,
                                 .inputRouter = &fixture.gui.input,
                                 .workspaceInputContext = &fixture.workspace,
                                 .projectIdentity = "replacement-history",
                                 .projectFileRoot = &secondRoot};
        fixture.panels.AttachAll(replacement);
        const auto replaced = openSaved();
        CHECK(replaced.find("Messages 3–10 of 10") != std::string::npos);
        CHECK(replaced.find("Original approved draft") == std::string::npos);
        CHECK(replaced.find("Source document reference #41") == std::string::npos);
        ImGui::FocusWindow(fixture.ChatWindow());
        ImGui::ActivateItemByID(retiredOlderAction);
        const auto stillNewest = fixture.DrawnText();
        CHECK(stillNewest.find("Replacement prompt 1") == std::string::npos);
        CHECK(stillNewest.find("Replacement answer 5") != std::string::npos);
        activatePageAction();
        const auto replacementOlder = fixture.DrawnText();
        CHECK(replacementOlder.find("Messages 1–2 of 10") != std::string::npos);
        CHECK(replacementOlder.find("Replacement prompt 1") != std::string::npos);
        CHECK(replacementOlder.find("Source document reference #41") == std::string::npos);
        CHECK(fixture.command.command == EditorWorkspaceViewCommand::None);
    }

    TEST_CASE("Saved history search opens an older matching message within its current project", "[editor][agent][gui][history]") {
        using namespace Agent;
        const std::string locale = GENERATE("en-US", "tr-TR");
        CAPTURE(locale);
        Horo::Tests::OwnedTestDirectory firstProject{"history-search-first"};
        Horo::Tests::OwnedTestDirectory secondProject{"history-search-second"};
        const auto firstRoot = std::filesystem::canonical(firstProject.Path());
        const auto secondRoot = std::filesystem::canonical(secondProject.Path());
        NativeDurableFileSystem files;
        AgentConversationId searchedConversation;
        {
            auto store = AgentConversationStore::Open(files, firstRoot, "layout-test", RedactHistoryDisplayText);
            REQUIRE(store.Availability() == AgentHistoryAvailability::Ready);
            const auto searched = store.RecordCompleted({.title = "First owner title", .userText = "First older prompt", .now = 1},
                                                        {"Earlier answer contains eski öğe 41.", {}});
            REQUIRE(searched.HasValue());
            searchedConversation = searched.Value().conversation;
            for (std::size_t turn = 2; turn <= 5; ++turn) {
                REQUIRE(store
                            .RecordCompleted({.conversation = searchedConversation, .userText = "Other prompt", .now = turn},
                                             {"Recent answer without the queried words.", {}})
                            .HasValue());
            }
            REQUIRE(store
                        .RecordCompleted({.title = "Most recent conversation", .userText = "Default conversation prompt", .now = 6},
                                         {"Default conversation answer", {}})
                        .HasValue());
        }
        {
            auto store = AgentConversationStore::Open(files, secondRoot, "replacement-history", RedactHistoryDisplayText);
            REQUIRE(store.Availability() == AgentHistoryAvailability::Ready);
            const auto replacement =
                store.RecordCompleted({.title = "Replacement title", .userText = "Replacement conversation prompt", .now = 1},
                                      {"Replacement conversation answer", {}});
            REQUIRE(replacement.HasValue());
            REQUIRE(replacement.Value().conversation == searchedConversation);
        }

        LocalAgentFixture fixture{locale, [&](PanelContext &context) {
            context.projectFileRoot = &firstRoot;
        }, {}, {}, true, {}, {}, 1};
        const auto label = [&](const std::string_view key) -> const std::string & {
            return fixture.gui.localization.Get("editor", std::string{"workspace.local_agent."} + std::string{key});
        };
        const auto activateHistory = [&](const std::string_view key) {
            const auto action = label(key) + "##" + std::string{key};
            fixture.Activate(action.c_str());
        };
        const auto openSaved = [&] {
            REQUIRE(Await([&] {
                return fixture.DrawnText().find(label("history_manage")) != std::string::npos;
            }));
            activateHistory("history_manage");
            return fixture.DrawnText();
        };
        const auto search = [&](const char *query, const bool submitWithEnter = false) {
            fixture.Activate("##LocalHistorySearch", true);
            REQUIRE(ImGui::GetActiveID() == fixture.ChatWindow()->GetID("##LocalHistorySearch"));
            auto &io = ImGui::GetIO();
            const auto selectAll = io.ConfigMacOSXBehaviors ? ImGuiMod_Super : ImGuiMod_Ctrl;
            io.AddKeyEvent(selectAll, true);
            io.AddKeyEvent(ImGuiKey_A, true);
            fixture.Draw(420);
            io.AddKeyEvent(ImGuiKey_A, false);
            io.AddKeyEvent(selectAll, false);
            fixture.Draw(420);
            io.AddInputCharactersUTF8(query);
            fixture.Draw(420);
            if (submitWithEnter) {
                io.AddKeyEvent(ImGuiKey_Enter, true);
                fixture.Draw(420);
                io.AddKeyEvent(ImGuiKey_Enter, false);
            } else {
                activateHistory("history_search");
            }
            return fixture.DrawnText();
        };

        const auto newest = openSaved();
        CHECK(newest.find("Default conversation answer") != std::string::npos);
        CHECK(newest.find("Earlier answer contains") == std::string::npos);
        REQUIRE_FALSE(FindLoggedButton(newest, label("history_search")).empty());

        const auto found = search("eski öğe 41", true);
        CHECK(found.find("First older prompt") != std::string::npos);
        CHECK(found.find("Earlier answer contains eski öğe 41.") != std::string::npos);
        const auto olderRange = locale == "tr-TR" ? "10 mesajdan 1–2 arası" : "Messages 1–2 of 10";
        CHECK(found.find(olderRange) != std::string::npos);
        CHECK(found.find("Default conversation answer") == std::string::npos);
        CHECK(found.find("Recent answer without the queried words.") == std::string::npos);

        const auto titleMatch = search("Most recent conversation");
        CHECK(titleMatch.find("Default conversation answer") != std::string::npos);
        CHECK(titleMatch.find("Earlier answer contains") == std::string::npos);
        const auto missing = search("absent history phrase");
        CHECK(missing.find(label("history_search_not_found")) != std::string::npos);
        CHECK(missing.find("Default conversation answer") != std::string::npos);
        const auto foundAgain = search("eski öğe 41");
        CHECK(foundAgain.find("Earlier answer contains eski öğe 41.") != std::string::npos);
        CHECK(foundAgain.find(label("history_search_not_found")) == std::string::npos);

        fixture.panels.DetachAll();
        PanelContext replacement{.dataBus = fixture.gui.editorEvents,
                                 .inputRouter = &fixture.gui.input,
                                 .workspaceInputContext = &fixture.workspace,
                                 .projectIdentity = "replacement-history",
                                 .projectFileRoot = &secondRoot};
        fixture.panels.AttachAll(replacement);
        const auto replaced = openSaved();
        CHECK(replaced.find("Replacement conversation answer") != std::string::npos);
        CHECK(replaced.find("Earlier answer contains") == std::string::npos);
        activateHistory("history_search");
        CHECK(fixture.DrawnText().find(label("history_search_not_found")) == std::string::npos);
        const auto otherProject = search("eski öğe 41");
        CHECK(otherProject.find(label("history_search_not_found")) != std::string::npos);
        CHECK(otherProject.find("Replacement conversation answer") != std::string::npos);
        CHECK(otherProject.find("Earlier answer contains") == std::string::npos);
        CHECK(fixture.command.command == EditorWorkspaceViewCommand::None);
    }

    TEST_CASE("Saved conversation search advances through exact literal matches within the current project",
              "[editor][agent][gui][history][keyboard]") {
        using namespace Agent;
        const bool narrow = GENERATE(false, true);
        const std::string locale = narrow ? "tr-TR" : "en-US";
        const float width = narrow ? 185.0F : 420.0F;
        CAPTURE(locale, width);
        constexpr auto query = "same stored phrase";
        const auto *nextLabel = narrow ? "Sonraki eşleşme" : "Next match";
        const auto *currentMatch = narrow ? "Geçerli arama eşleşmesi" : "Current search match";
        Horo::Tests::OwnedTestDirectory firstProject{"saved-match-next"};
        Horo::Tests::OwnedTestDirectory secondProject{"saved-match-replacement"};
        const auto firstRoot = std::filesystem::canonical(firstProject.Path());
        const auto secondRoot = std::filesystem::canonical(secondProject.Path());
        NativeDurableFileSystem files;
        AgentConversationId latest;
        {
            auto store = AgentConversationStore::Open(files, firstRoot, "layout-test", RedactHistoryDisplayText);
            REQUIRE(store.Availability() == AgentHistoryAvailability::Ready);
            REQUIRE(store
                        .RecordCompleted({.title = "First conversation", .userText = "Prior prompt", .now = 1},
                                         {"Third answer with same stored phrase and alternate search text.", {}})
                        .HasValue());
            const auto older = store.RecordCompleted({.title = "Latest conversation", .userText = "Early prompt", .now = 2},
                                                     {"Older same-page answer with same stored phrase.", {}});
            REQUIRE(older.HasValue());
            latest = older.Value().conversation;
            REQUIRE(store
                        .RecordCompleted({.conversation = latest, .userText = "Other early prompt", .now = 3},
                                         {"Second answer with same stored phrase.", {}})
                        .HasValue());
            for (std::size_t turn = 4; turn <= 7; ++turn) {
                REQUIRE(store
                            .RecordCompleted({.conversation = latest, .userText = "Later prompt", .now = turn},
                                             {turn != 7 ? "Unrelated answer." : "First answer with same stored phrase.", {}})
                            .HasValue());
            }
        }
        {
            auto store = AgentConversationStore::Open(files, secondRoot, "replacement-matches", RedactHistoryDisplayText);
            REQUIRE(store.Availability() == AgentHistoryAvailability::Ready);
            REQUIRE(store
                        .RecordCompleted({.title = "Prior replacement", .userText = "Other prompt", .now = 1},
                                         {"Replacement second answer with same stored phrase.", {}})
                        .HasValue());
            const auto current = store.RecordCompleted({.title = "Latest replacement", .userText = "Replacement prompt", .now = 2},
                                                       {"Replacement first answer with same stored phrase.", {}});
            REQUIRE(current.HasValue());
            REQUIRE(current.Value().conversation == latest);
        }
        const auto readHistory = [](const std::filesystem::path &root) {
            std::ifstream disk{root / ".horo/local/agent/conversations.sqlite", std::ios::binary};
            REQUIRE(disk.good());
            return std::string(std::istreambuf_iterator<char>{disk}, {});
        };
        const auto firstBytes = readHistory(firstRoot);
        const auto secondBytes = readHistory(secondRoot);

        LocalAgentFixture fixture{locale, [&](PanelContext &context) {
            context.projectFileRoot = &firstRoot;
        }, {}, {}, true, {}, {}, 1};
        const auto label = [&](const std::string_view key) -> const std::string & {
            return fixture.gui.localization.Get("editor", std::string{"workspace.local_agent."}.append(key));
        };
        const auto action = [&](const std::string_view key) {
            return label(key) + "##" + std::string{key};
        };
        const auto openSaved = [&] {
            REQUIRE(Await([&] {
                return !FindLoggedButton(fixture.DrawnText(width), label("history_manage")).empty();
            }));
            fixture.Activate(action("history_manage").c_str());
            return fixture.DrawnText(width);
        };
        const auto press = [&](const ImGuiKey key) {
            auto &io = ImGui::GetIO();
            io.AddKeyEvent(key, true);
            fixture.Draw(width);
            io.AddKeyEvent(key, false);
            fixture.Draw(width);
            fixture.Draw(width);
        };
        const auto editQuery = [&](const char *text, const bool submit) {
            fixture.Activate("##LocalHistorySearch", true);
            REQUIRE(ImGui::GetActiveID() == fixture.ChatWindow()->GetID("##LocalHistorySearch"));
            auto &io = ImGui::GetIO();
            const auto selectAll = io.ConfigMacOSXBehaviors ? ImGuiMod_Super : ImGuiMod_Ctrl;
            io.AddKeyEvent(selectAll, true);
            io.AddKeyEvent(ImGuiKey_A, true);
            fixture.Draw(width);
            io.AddKeyEvent(ImGuiKey_A, false);
            io.AddKeyEvent(selectAll, false);
            fixture.Draw(width);
            io.AddInputCharactersUTF8(text);
            fixture.Draw(width);
            if (submit)
                press(ImGuiKey_Enter);
        };
        const auto nextMatch = [&] {
            const auto log = fixture.DrawnText(width);
            REQUIRE_FALSE(FindLoggedButton(log, nextLabel).empty());
            auto *chat = fixture.ChatWindow();
            REQUIRE(chat);
            const auto search = chat->GetID(action("history_search").c_str());
            ImGui::ClearActiveID();
            ImGui::FocusWindow(chat);
            ImGui::SetFocusID(search, chat);
            ImGui::SetNavCursorVisible(true);
            fixture.Draw(width);
            const auto *context = ImGui::GetCurrentContext();
            REQUIRE(context->NavWindow == chat);
            REQUIRE(context->NavId == search);
            REQUIRE(context->NavIdIsAlive);
            press(ImGuiKey_Tab);
            REQUIRE(context->NavWindow == chat);
            REQUIRE(context->NavId != search);
            REQUIRE(context->NavIdIsAlive);
            const auto item = ImGui::WindowRectRelToAbs(chat, chat->NavRectRel[ImGuiNavLayer_Main]);
            CHECK(item.Min.y >= chat->InnerClipRect.Min.y - 1.0F);
            CHECK(item.Max.y <= chat->InnerClipRect.Max.y + 1.0F);
            const auto activated = context->NavId;
            press(ImGuiKey_Enter);
            return activated;
        };
        const auto visible = [&](const std::string_view text) {
            CHECK(fixture.DrawnText(width).find(text) != std::string::npos);
        };
        const auto marked = [&](const std::string_view text) {
            const auto log = fixture.DrawnText(width);
            const auto marker = log.find(currentMatch);
            REQUIRE(marker != std::string::npos);
            const auto following = marker + std::string_view{currentMatch}.size();
            const auto match = log.find(text, following);
            REQUIRE(match != std::string::npos);
            CHECK(std::string_view{log}.substr(following, match - following).find_first_not_of(" \t\r\n") == std::string_view::npos);
        };
        const auto sendQueued = [&](const ImGuiID id) {
            ImGui::ClearActiveID();
            ImGui::FocusWindow(fixture.ChatWindow());
            ImGui::ActivateItemByID(id);
            fixture.Draw(width);
        };

        CHECK(openSaved().find("First answer with same stored phrase") != std::string::npos);
        editQuery(query, true);
        marked("First answer with same stored phrase");
        const auto originalNext = nextMatch();
        marked("Second answer with same stored phrase");
        visible("Older same-page answer with same stored phrase");
        fixture.Activate(action("history_manage").c_str());
        CHECK(fixture.DrawnText(width).find("Second answer with same stored phrase") == std::string::npos);
        CHECK(openSaved().find("Second answer with same stored phrase") != std::string::npos);
        nextMatch();
        marked("Older same-page answer with same stored phrase");
        nextMatch();
        marked("Third answer with same stored phrase");
        nextMatch();
        marked("First answer with same stored phrase");

        editQuery("alternate search text", false);
        sendQueued(originalNext);
        visible("First answer with same stored phrase");
        editQuery("alternate search text", true);
        visible("Third answer with same stored phrase");

        fixture.panels.DetachAll();
        PanelContext replacement{.dataBus = fixture.gui.editorEvents,
                                 .inputRouter = &fixture.gui.input,
                                 .workspaceInputContext = &fixture.workspace,
                                 .projectIdentity = "replacement-matches",
                                 .projectFileRoot = &secondRoot};
        fixture.panels.AttachAll(replacement);
        CHECK(openSaved().find("Replacement first answer with same stored phrase") != std::string::npos);
        editQuery(query, true);
        sendQueued(originalNext);
        visible("Replacement first answer with same stored phrase");
        CHECK(nextMatch() != originalNext);
        marked("Replacement second answer with same stored phrase");
        CHECK(fixture.command.command == EditorWorkspaceViewCommand::None);
        CHECK(readHistory(firstRoot) == firstBytes);
        CHECK(readHistory(secondRoot) == secondBytes);
    }

    TEST_CASE("Saved conversation search preserves read-only review state within its owner", "[editor][agent][gui][history]") {
        using namespace Agent;
        constexpr auto mainTitle = "Continuity owner";
        constexpr auto otherTitle = "Other conversation";
        constexpr auto draftTitle = "Unsaved continuity title";
        constexpr auto query = "shared continuity phrase";
        constexpr auto newestAnswer = "Newest answer with shared continuity phrase.";
        constexpr auto olderAnswer = "Older answer with shared continuity phrase.";
        constexpr auto otherAnswer = "Other owner's answer with shared continuity phrase.";
        Horo::Tests::OwnedTestDirectory project{"saved-search-owner-continuity"};
        const auto root = std::filesystem::canonical(project.Path());
        NativeDurableFileSystem files;
        const auto now = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count());
        {
            auto store = AgentConversationStore::Open(files, root, "layout-test", RedactHistoryDisplayText);
            REQUIRE(store.Availability() == AgentHistoryAvailability::Ready);
            REQUIRE(store.RecordCompleted({.title = otherTitle, .userText = "Other prompt", .now = now - 7}, {otherAnswer, {}}).HasValue());
            const auto older = store.RecordCompleted({.title = mainTitle, .userText = "Older prompt", .now = now - 6}, {olderAnswer, {}});
            REQUIRE(older.HasValue());
            const auto owner = older.Value().conversation;
            for (std::uint64_t offset = 5; offset != 1; --offset) {
                REQUIRE(store
                            .RecordCompleted({.conversation = owner, .userText = "Ordinary prompt", .now = now - offset},
                                             {"Unrelated answer.", {}})
                            .HasValue());
            }
            REQUIRE(
                store.RecordCompleted({.conversation = owner, .userText = "Newest prompt", .now = now - 1}, {newestAnswer, {}}).HasValue());
        }
        const auto diskPath = root / ".horo/local/agent/conversations.sqlite";
        const auto readHistory = [&] {
            std::ifstream disk{diskPath, std::ios::binary};
            REQUIRE(disk.good());
            return std::string(std::istreambuf_iterator<char>{disk}, {});
        };
        const auto stored = readHistory();
        LocalAgentFixture fixture{"en-US", [&](PanelContext &context) {
            context.projectFileRoot = &root;
        }, {}, {}, true, {}, {}, 1};
        REQUIRE(Await([&] {
            return !FindLoggedButton(fixture.DrawnText(), "Saved conversations").empty();
        }));
        fixture.Activate("Saved conversations##history_manage");
        const auto initial = fixture.DrawnText();
        REQUIRE(initial.find(mainTitle) != std::string::npos);
        REQUIRE(initial.find(newestAnswer) != std::string::npos);
        REQUIRE(initial.find(olderAnswer) == std::string::npos);
        REQUIRE_FALSE(FindLoggedButton(initial, "Preview JSON export").empty());

        constexpr auto exportControl = "Copy JSON export";
        constexpr auto exportOwner = "\"title\":\"Continuity owner\"";
        fixture.Activate("Preview JSON export##history_export");
        REQUIRE(Await([&] {
            const auto rendered = fixture.DrawnText();
            return !FindLoggedButton(rendered, exportControl).empty() && rendered.find(exportOwner) != std::string::npos;
        }));

        const auto press = [&](const ImGuiKey key) {
            auto &io = ImGui::GetIO();
            io.AddKeyEvent(key, true);
            fixture.Draw(420);
            io.AddKeyEvent(key, false);
            fixture.Draw(420);
            fixture.Draw(420);
        };
        constexpr auto nameField = "##LocalHistoryName";
        {
            INFO("Seed the unsaved title in the real name field");
            fixture.Activate(nameField, true);
            REQUIRE(ImGui::GetActiveID() == fixture.ChatWindow()->GetID(nameField));
            auto &io = ImGui::GetIO();
            const auto selectAll = io.ConfigMacOSXBehaviors ? ImGuiMod_Super : ImGuiMod_Ctrl;
            io.AddKeyEvent(selectAll, true);
            io.AddKeyEvent(ImGuiKey_A, true);
            fixture.Draw(420);
            const auto *selected = ImGui::GetInputTextState(ImGui::GetActiveID());
            REQUIRE(selected);
            REQUIRE(selected->HasSelection());
            io.AddKeyEvent(ImGuiKey_A, false);
            io.AddKeyEvent(selectAll, false);
            fixture.Draw(420);
            io.AddInputCharactersUTF8(draftTitle);
            fixture.Draw(420);
            const auto *edited = ImGui::GetInputTextState(ImGui::GetActiveID());
            REQUIRE(edited);
            REQUIRE(std::string_view{edited->TextA.Data} == draftTitle);
            ImGui::ClearActiveID();
        }

        const auto readName = [&] {
            fixture.Activate(nameField, true);
            const auto id = fixture.ChatWindow()->GetID(nameField);
            REQUIRE(ImGui::GetActiveID() == id);
            const auto *input = ImGui::GetInputTextState(id);
            REQUIRE(input);
            std::string name{input->TextA.Data};
            ImGui::ClearActiveID();
            return name;
        };
        const auto nextMatch = [&] {
            REQUIRE_FALSE(FindLoggedButton(fixture.DrawnText(), "Next match").empty());
            auto *chat = fixture.ChatWindow();
            REQUIRE(chat);
            const auto search = chat->GetID("Search##history_search");
            ImGui::FocusWindow(chat);
            ImGui::SetFocusID(search, chat);
            ImGui::SetNavCursorVisible(true);
            fixture.Draw(420);
            const auto *navigation = ImGui::GetCurrentContext();
            REQUIRE(navigation->NavId == search);
            REQUIRE(navigation->NavIdIsAlive);
            press(ImGuiKey_Tab);
            REQUIRE(navigation->NavWindow == chat);
            REQUIRE(navigation->NavId != search);
            REQUIRE(navigation->NavIdIsAlive);
            press(ImGuiKey_Enter);
        };

        {
            INFO("Search finds the latest message in the current conversation");
            fixture.Enter("##LocalHistorySearch", query);
            fixture.Activate("Search##history_search");
            const auto firstHit = fixture.DrawnText();
            REQUIRE(firstHit.find("Current search match") != std::string::npos);
            REQUIRE(firstHit.find(newestAnswer) != std::string::npos);
            CHECK(readName() == draftTitle);
            CHECK_FALSE(FindLoggedButton(firstHit, exportControl).empty());
            CHECK(firstHit.find(exportOwner) != std::string::npos);
        }
        {
            INFO("Next match opens an older page in the same conversation");
            nextMatch();
            const auto sameOwner = fixture.DrawnText();
            REQUIRE(sameOwner.find("Current search match") != std::string::npos);
            REQUIRE(sameOwner.find(olderAnswer) != std::string::npos);
            REQUIRE(sameOwner.find("Messages 1–4 of 12") != std::string::npos);
            CHECK(readName() == draftTitle);
            CHECK_FALSE(FindLoggedButton(sameOwner, exportControl).empty());
            CHECK(sameOwner.find(exportOwner) != std::string::npos);
        }
        {
            INFO("Next match switches to a different conversation");
            nextMatch();
            const auto crossOwner = fixture.DrawnText();
            REQUIRE(crossOwner.find("Current search match") != std::string::npos);
            REQUIRE(crossOwner.find(otherAnswer) != std::string::npos);
            CHECK(readName() == otherTitle);
            CHECK(FindLoggedButton(crossOwner, exportControl).empty());
            CHECK(crossOwner.find(exportOwner) == std::string::npos);
        }
        CHECK(fixture.command.command == EditorWorkspaceViewCommand::None);
        CHECK(readHistory() == stored);
    }

    TEST_CASE("Saved conversation rename preserves maximum-length UTF-8 titles", "[editor][agent][gui][history]") {
        using namespace Agent;
        constexpr auto accent = "\xc3\xa9";
        constexpr auto prompt = "Original saved prompt";
        constexpr auto answer = "Original saved response";
        const auto titleBytes = AgentHistoryLimits::MaximumTitleBytes;
        const auto originalTitle = std::string(titleBytes - 2U, 'A') + accent;
        const auto editedTitle = std::string(titleBytes - 2U, 'B') + accent;
        REQUIRE(originalTitle.size() == titleBytes);
        REQUIRE(editedTitle.size() == titleBytes);
        Horo::Tests::OwnedTestDirectory project{"saved-maximum-title"};
        const auto root = std::filesystem::canonical(project.Path());
        NativeDurableFileSystem files;
        const auto now = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count());
        AgentConversationId owner;
        {
            auto store = AgentConversationStore::Open(files, root, "layout-test", RedactHistoryDisplayText);
            REQUIRE(store.Availability() == AgentHistoryAvailability::Ready);
            const auto saved = store.RecordCompleted({.title = originalTitle, .userText = prompt, .now = now}, {answer, {}});
            REQUIRE(saved.HasValue());
            owner = saved.Value().conversation;
        }

        {
            LocalAgentFixture fixture{"en-US", [&](PanelContext &context) {
                context.projectFileRoot = &root;
            }, {}, {}, true, {}, {}, 1};
            REQUIRE(Await([&] {
                return !FindLoggedButton(fixture.DrawnText(), "Saved conversations").empty();
            }));
            fixture.Activate("Saved conversations##history_manage");
            REQUIRE(fixture.DrawnText().find(answer) != std::string::npos);

            constexpr auto nameField = "##LocalHistoryName";
            fixture.Activate(nameField, true);
            const auto id = fixture.ChatWindow()->GetID(nameField);
            REQUIRE(ImGui::GetActiveID() == id);
            auto *input = ImGui::GetInputTextState(id);
            REQUIRE(input);
            CHECK(std::string_view{input->TextA.Data} == originalTitle);

            auto &io = ImGui::GetIO();
            const auto selectAll = io.ConfigMacOSXBehaviors ? ImGuiMod_Super : ImGuiMod_Ctrl;
            io.AddKeyEvent(selectAll, true);
            io.AddKeyEvent(ImGuiKey_A, true);
            fixture.Draw(420);
            REQUIRE(input->HasSelection());
            io.AddKeyEvent(ImGuiKey_A, false);
            io.AddKeyEvent(selectAll, false);
            fixture.Draw(420);
            io.AddInputCharactersUTF8(editedTitle.c_str());
            fixture.Draw(420);
            CHECK(std::string_view{input->TextA.Data} == editedTitle);
            ImGui::ClearActiveID();

            fixture.Activate("Rename##history_rename");
            REQUIRE(Await([&] {
                return fixture.DrawnText().find("Conversation history updated.") != std::string::npos;
            }));
            CHECK(fixture.command.command == EditorWorkspaceViewCommand::None);
        }

        const auto reopened = AgentConversationStore::Open(files, root, "layout-test", RedactHistoryDisplayText);
        REQUIRE(reopened.Availability() == AgentHistoryAvailability::Ready);
        const auto conversations = reopened.ConversationSnapshot();
        REQUIRE(conversations);
        REQUIRE(conversations->size() == 1);
        const auto &conversation = conversations->front();
        CHECK(conversation.id == owner);
        CHECK(conversation.title == editedTitle);
        REQUIRE(conversation.messages.size() == 2);
        CHECK(conversation.messages[0].text == prompt);
        CHECK(conversation.messages[1].text == answer);
    }

    TEST_CASE("Saved conversations report unavailable history only for the current project", "[editor][agent][gui][history]") {
        using namespace Agent;
        const std::string locale = GENERATE("en-US", "tr-TR");
        CAPTURE(locale);
        constexpr std::string_view invalidImage{"Synthetic malformed history image"};
        constexpr auto healthyAnswer = "Answer from the healthy project";
        Horo::Tests::OwnedTestDirectory damaged{"saved-unavailable-history"};
        Horo::Tests::OwnedTestDirectory healthy{"saved-available-history"};
        const auto damagedRoot = std::filesystem::canonical(damaged.Path());
        const auto healthyRoot = std::filesystem::canonical(healthy.Path());
        const auto damagedImage = damagedRoot / ".horo/local/agent/conversations.sqlite";
        NativeDurableFileSystem files;
        REQUIRE(files.CreateDirectoryPath(damagedImage.parent_path(), DirectoryCreationMode::Parents).HasValue());
        REQUIRE(files.WriteDurable(damagedImage, std::as_bytes(std::span{invalidImage})).HasValue());
        const auto original = files.ReadFileBounded(damagedImage, 1024);
        REQUIRE(original.HasValue());
        {
            const auto store = AgentConversationStore::Open(files, damagedRoot, "layout-test", RedactHistoryDisplayText);
            REQUIRE(store.Availability() == AgentHistoryAvailability::Corrupt);
        }
        {
            auto store = AgentConversationStore::Open(files, healthyRoot, "healthy-history", RedactHistoryDisplayText);
            REQUIRE(store.Availability() == AgentHistoryAvailability::Ready);
            REQUIRE(
                store.RecordCompleted({.title = "Healthy history", .userText = "Saved prompt", .now = 1}, {healthyAnswer, {}}).HasValue());
        }

        LocalAgentFixture fixture{locale, [&](PanelContext &context) {
            context.projectFileRoot = &damagedRoot;
        }, {}, {}, true, {}, {}, 1};
        const auto unavailable = fixture.gui.localization.Get("editor", "workspace.local_agent.history_unavailable");
        const auto manage = fixture.gui.localization.Get("editor", "workspace.local_agent.history_manage");
        REQUIRE(Await([&] {
            return fixture.DrawnText().find(unavailable) != std::string::npos;
        }));
        const auto unavailableFrame = fixture.DrawnText();
        CHECK(unavailableFrame.find(invalidImage) == std::string::npos);
        CHECK(FindLoggedButton(unavailableFrame, manage).empty());

        fixture.panels.DetachAll();
        PanelContext replacement{.dataBus = fixture.gui.editorEvents,
                                 .inputRouter = &fixture.gui.input,
                                 .workspaceInputContext = &fixture.workspace,
                                 .projectIdentity = "healthy-history",
                                 .projectFileRoot = &healthyRoot};
        fixture.panels.AttachAll(replacement);
        CHECK(fixture.DrawnText().find(unavailable) == std::string::npos);
        REQUIRE(Await([&] {
            return !FindLoggedButton(fixture.DrawnText(), manage).empty();
        }));
        fixture.Activate((manage + "##history_manage").c_str());
        const auto healthyFrame = fixture.DrawnText();
        CHECK(healthyFrame.find(healthyAnswer) != std::string::npos);
        CHECK(healthyFrame.find(unavailable) == std::string::npos);
        CHECK(fixture.command.command == EditorWorkspaceViewCommand::None);

        const auto retained = files.ReadFileBounded(damagedImage, 1024);
        REQUIRE(retained.HasValue());
        CHECK(retained.Value() == original.Value());
    }

    TEST_CASE("Cloud chat asks before looking up credentials for either approved operation", "[editor][agent][gui][cloud]") {
        Horo::Tests::OwnedTestDirectory directory{"cloud-profile"};
        const auto path = directory.Path() / "connection.profile";
        const auto probe = std::make_shared<CloudCredentialProbe>();
        const auto makeStore = [&] {
            return std::make_shared<
                EditorCloudModelProfileStore>(path,
                                              std::make_shared<
                                                  Security::PersistentCredentialStore>(probe, Platform::CreateNativeSecureRandomSource()));
        };
        const auto switchToCloud = [](LocalAgentFixture &fixture) {
            fixture.Draw(420);
            fixture.OpenModel();
            fixture.Activate("###cloud_use");
            REQUIRE(Await([&] {
                return fixture.DrawnText().find("Updating cloud connection") == std::string::npos;
            }));
            CHECK(fixture.DrawnText().find("Could not update the saved cloud connection") == std::string::npos);
        };
        const auto store = makeStore();
        {
            LocalAgentFixture first{"en-US", {}, store};
            ImGui::GetPlatformIO().Platform_GetClipboardTextFn = [](ImGuiContext *) {
                return CloudCredentialProbe::Key.data();
            };
            switchToCloud(first);
            first.Enter("##CloudEndpoint", "https://provider.invalid");
            first.Activate("###cloud_key_enroll");
            REQUIRE(Await([&] {
                return first.DrawnText().find("Access key saved") != std::string::npos;
            }));
            REQUIRE(probe->enrolled);
            first.Enter("##CloudModel", "fixture-model");
            first.Activate("###cloud_model_save");
            REQUIRE(Await([&] {
                return first.DrawnText().find("Model saved for this cloud connection") != std::string::npos;
            }));
        }
        const auto retained = store->Load();
        REQUIRE(retained.HasValue());
        REQUIRE(retained.Value());
        CHECK(retained.Value()->model == "fixture-model");
        CHECK(retained.Value()->endpoint == "https://provider.invalid");
        std::ifstream profile{path, std::ios::binary};
        const std::string serialized{std::istreambuf_iterator<char>{profile}, std::istreambuf_iterator<char>{}};
        profile.close();
        CHECK(serialized.find(CloudCredentialProbe::Key) == std::string::npos);
        CHECK(serialized.find(retained.Value()->credential.Value()) != std::string::npos);

        {
            LocalAgentFixture offline{"en-US", {}, makeStore(), {.policy = EditorModelProviderPolicy::LocalOnly}};
            offline.OpenModel();
            const auto text = offline.DrawnText();
            CHECK(text.find("Local-only AI mode.") != std::string::npos);
            CHECK(text.find("Loopback service address") != std::string::npos);
            CHECK(text.find("Use a cloud model") == std::string::npos);
            CHECK(probe->resolutions == 0);
        }

        LocalAgentFixture fixture{"en-US", {}, makeStore()};
        switchToCloud(fixture);
        CHECK(probe->resolutions == 0);
        fixture.Enter("##CloudPrompt", "Review this exact prompt");
        ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, true);
        fixture.Draw(420);
        ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, false);
        const auto review = fixture.DrawnText();
        CHECK(review.find("https://provider.invalid") != std::string::npos);
        CHECK(review.find("fixture-model") != std::string::npos);
        CHECK(review.find("Review this exact prompt") != std::string::npos);
        CHECK(review.find("Message size in UTF-8 bytes 24") != std::string::npos);
        CHECK(review.find("Maximum output tokens 1024") != std::string::npos);
        CHECK(review.find(CloudCredentialProbe::Key) == std::string::npos);
        CHECK(probe->resolutions == 0);
        fixture.Activate("###cloud_discard");
        fixture.OpenModel(true);
        CHECK(probe->resolutions == 0);

        fixture.Activate("###discover");
        CHECK(probe->resolutions == 0);
        fixture.Activate("###cloud_approve");
        const auto failed = [&] {
            return fixture.DrawnText().find("Cloud authentication failed") != std::string::npos;
        };
        REQUIRE(Await(failed));
        CHECK(probe->resolutions == 1);

        fixture.Activate("###cloud_review");
        CHECK(probe->resolutions == 1);
        fixture.Activate("###cloud_approve");
        REQUIRE(Await(failed));
        CHECK(probe->resolutions == 2);
        fixture.OpenModel(true);
        fixture.Activate("###cloud_key_revoke");
        REQUIRE(Await([&] {
            return fixture.DrawnText().find("Cloud access key removed") != std::string::npos;
        }));
        CHECK_FALSE(probe->enrolled);
        CHECK_FALSE(std::filesystem::exists(path));
    }

#if HORO_ENABLE_TELEMETRY
    /** @brief Captures production MCP events for the duration of one chat scenario. */
    struct SceneChatAuditLog {
        Horo::Tests::OwnedTestDirectory directory{"scene-chat-audit"};
        std::shared_ptr<Log::StructuredLogStore> records{std::make_shared<Log::StructuredLogStore>(32)};

        SceneChatAuditLog() {
            REQUIRE(Log::Logger::Init({.logDirectory = directory.Path(), .writeSessionMarkers = false, .echoToStderr = false}));
            Log::Logger::SetStructuredLogStore(records);
        }

        ~SceneChatAuditLog() {
            Log::Logger::Shutdown();
            Log::Logger::SetStructuredLogStore(nullptr);
        }

        bool ContainsCompletion(const WorkspaceMcpAuditReference &reference) const {
            const auto snapshot = records->SnapshotIfChanged(0);
            if (!snapshot)
                return false;
            return std::ranges::any_of(snapshot->records, [&](const auto &entry) {
                const auto matches = [&](const std::string_view name, const std::uint64_t value) {
                    const auto found = std::ranges::find(entry->fields, name, &Telemetry::Field::key);
                    return found != entry->fields.end() && found->value == Telemetry::FieldValue{value};
                };
                return entry->category == "mcp.audit" && entry->message == "operation.finished" &&
                       matches("principal_id", reference.session.principal) && matches("session_id", reference.session.session) &&
                       matches("session_generation", reference.session.generation) && matches("operation_id", reference.operation);
            });
        }
    };
#endif

    TEST_CASE("Idle local chat keeps frame allocations bounded", "[editor][agent][gui][performance]") {
        const auto *locale = GENERATE("en-US", "tr-TR");
        LocalAgentFixture local{locale};
        for (int warmup = 0; warmup < 8; ++warmup)
            local.Draw(420);

        constexpr std::size_t frames = 120;
        Horo::Tests::AllocationProbe::Measurement idle;
        {
            const Horo::Tests::AllocationProbe::ScopedMeasurement measurement;
            for (std::size_t frame = 0; frame < frames; ++frame)
                local.agent.Poll();
            idle = measurement.Snapshot();
        }
        CHECK(idle.requests == 0);
        Horo::Tests::AllocationProbe::Measurement visible;
        {
            const Horo::Tests::AllocationProbe::ScopedMeasurement measurement;
            for (std::size_t frame = 0; frame < frames; ++frame)
                local.Draw(420);
            visible = measurement.Snapshot();
        }
        CAPTURE(locale, visible.requests, visible.requestedBytes);
        CHECK(visible.requests <= 4 * frames);
        CHECK(visible.requestedBytes <= 256 * frames);
    }

    /** @brief Measures settled frames only. Dock transitions, input and ImGui text logging stay outside the probes. */
    void CheckIdleFrameAllocations(LocalAgentFixture &fixture, const bool show) {
        using namespace Horo::Tests::AllocationProbe;
        const bool visible = show && fixture.agent.panel;
        for (int warmup = 0; warmup < 12; ++warmup)
            fixture.Draw(420, show);

        constexpr std::size_t frames = 120;
        Measurement requests;
        LiveMeasurement retained;
        std::array<LiveAllocation, 256> storage{};
        std::chrono::steady_clock::duration elapsed;
        {
            ScopedMeasurement allocationProbe;
            ScopedLiveMeasurement liveProbe{storage};
            const auto start = std::chrono::steady_clock::now();
            for (std::size_t frame = 0; frame < frames; ++frame)
                fixture.Draw(420, show);
            elapsed = std::chrono::steady_clock::now() - start;
            requests = allocationProbe.Snapshot();
            retained = liveProbe.Snapshot();
        }
        const auto meanFrameMicroseconds = std::chrono::duration<double, std::micro>{elapsed}.count() / frames;
        CAPTURE(show, visible, frames, meanFrameMicroseconds, requests.requests, requests.requestedBytes, retained.liveBytes,
                retained.peakBytes);
        CHECK_FALSE(retained.incomplete);
        CHECK(retained.liveBytes == 0);
        CHECK(requests.requests <= (visible ? 4 * frames : 0));
        CHECK(requests.requestedBytes <= (visible ? 256 * frames : 0));
    }

    TEST_CASE("Disabled and local-only agent frames do not retain idle allocations", "[editor][agent][gui][performance]") {
        const bool enabled = GENERATE(false, true);
        LocalAgentFixture fixture{"en-US", {}, {}, {.policy = EditorModelProviderPolicy::LocalOnly}, enabled};
        const auto &right = fixture.panels.GetPanelsForArea(WorkspaceDockArea::Right);
        REQUIRE(right.size() == (enabled ? 1U : 0U));
        fixture.Draw(420);
        CHECK((fixture.ChatWindow() != nullptr) == enabled);
        if (enabled)
            fixture.OpenModel();
        const auto ui = fixture.DrawnText();
        CHECK((ui.find("Local-only AI mode.") != std::string::npos) == enabled);
        CHECK(ui.find("Use a cloud model") == std::string::npos);
        CheckIdleFrameAllocations(fixture, true);
    }

    TEST_CASE("Local-only chat returns to idle allocation budgets with an unsent draft after hiding and reopening",
              "[editor][agent][gui][performance]") {
        LocalAgentFixture fixture{"en-US", {}, {}, {.policy = EditorModelProviderPolicy::LocalOnly}};
        auto &host = fixture.tabHost;
        const auto id = fixture.agent.panel->GetId();
        REQUIRE(host.OpenPanel(id, "workspace.right").Succeeded());
        fixture.Draw(420);
        const std::string draft(2048, 'x');
        fixture.Enter("##Prompt", draft.c_str());
        REQUIRE_FALSE(fixture.gui.input.IsContextActive(fixture.workspace));

        REQUIRE(host.ClosePanel(id).Succeeded());
        fixture.agent.panel->OnPresentationHidden(fixture.command);
        fixture.InputFrame(2);
        CheckIdleFrameAllocations(fixture, false);
        CHECK_FALSE(fixture.ChatWindow());
        CHECK(fixture.gui.input.IsContextActive(fixture.workspace));

        REQUIRE(host.OpenPanel(id, "workspace.left").Succeeded());
        fixture.InputFrame(3);
        CheckIdleFrameAllocations(fixture, true);
        fixture.Activate("##Prompt", true);
        REQUIRE(fixture.ChatWindow());
        const auto *input = ImGui::GetInputTextState(fixture.Composer()->GetID("##Prompt"));
        REQUIRE(input);
        CHECK(std::string_view{input->TextA.Data} == draft);
    }

    TEST_CASE("Local chat owns keyboard input only while its text field is presented", "[editor][agent][gui]") {
        LocalAgentFixture fixture{"en-US"};
        fixture.Draw(420);
        auto *chat = fixture.Composer();
        REQUIRE(chat);
        ImGui::FocusWindow(chat);
        ImGui::ActivateItemByID(chat->GetID("##Prompt"));
        ImGui::GetCurrentContext()->NavNextActivateFlags = ImGuiActivateFlags_PreferInput;
        fixture.Draw(420);
        REQUIRE_FALSE(fixture.gui.input.IsContextActive(fixture.workspace));

        auto modal = fixture.gui.input.PushContext(Input::InputContextId{"modal"}, Input::InputContextKind::ModalRoot);
        fixture.command.command = EditorWorkspaceViewCommand::ChangeActivePanel;
        fixture.agent.panel->OnPresentationHidden(fixture.command);
        CHECK(fixture.command.command == EditorWorkspaceViewCommand::ChangeActivePanel);
        CHECK(fixture.gui.input.IsContextActive(modal));
        modal.Reset();
        fixture.InputFrame(2);
        fixture.Draw(420, false);
        fixture.InputFrame(3);
        fixture.Draw(420, false);
        CHECK(fixture.gui.input.IsContextActive(fixture.workspace));
        CHECK_FALSE(fixture.Composer());
        fixture.Draw(420);
        CHECK(fixture.Composer() == chat);
    }

    TEST_CASE("Local chat can move, close and restore as a workspace dock tab", "[editor][agent][gui]") {
        LocalAgentFixture fixture{"en-US"};
        auto &host = fixture.tabHost;
        const auto id = fixture.agent.panel->GetId();
        REQUIRE(host.OpenPanel(id, "workspace.right").Succeeded());
        REQUIRE(host.MovePanel(id, {"workspace.left", 0}).Succeeded());
        CHECK(host.Layout().FindTabStack("workspace.left")->activeTab == id);
        REQUIRE(host.ClosePanel(id).Succeeded());
        REQUIRE(host.OpenPanel(id, "workspace.right").Succeeded());

        const Horo::Tests::OwnedTestDirectory directory{"local-chat-layout"};
        const auto path = directory.Path() / "layout.json";
        AtomicFileReplacementReceipt receipt;
        REQUIRE(host.SaveLayout(fixture.files, receipt, path));
        WorkspacePanelHost restored;
        REQUIRE(restored.RestoreLayout(path));
        CHECK(restored.Layout().FindTabStack("workspace.right")->activeTab == id);
        CHECK(restored.Layout().FindTabStack("workspace.document")->activeTab == "horo.viewport");
        CHECK(restored.DocumentTabs().empty());
    }

    TEST_CASE("Chat keeps the composer pinned while settings and attachments scroll", "[editor][agent][gui]") {
        LocalAgentFixture fixture{"en-US"};
        const auto initial = fixture.DrawnText();
        CHECK(initial.find("Loopback service address") == std::string::npos);
        CHECK(initial.find("Add context") == std::string::npos);
        CHECK(initial.find("Tip: Use + to add project context.") != std::string::npos);
        REQUIRE(fixture.Composer());
        const auto bottom = fixture.Composer()->Pos.y + fixture.Composer()->Size.y;
        fixture.OpenModel();
        CHECK(fixture.DrawnText().find("Loopback service address") != std::string::npos);
        fixture.ToggleTools();
        fixture.Activate("###section_sources");
        fixture.Activate("###section_build");
        const auto opened = fixture.DrawnText();
        CHECK(opened.find("Add context") != std::string::npos);
        REQUIRE(fixture.Composer());
        CHECK(fixture.Composer()->Pos.y + fixture.Composer()->Size.y == bottom);
        CHECK(fixture.ChatWindow()->Pos.y + fixture.ChatWindow()->Size.y <= fixture.Composer()->Pos.y);
        fixture.Enter("##Prompt", "Keep this draft");
        fixture.ToggleTools();
        fixture.Activate("##Prompt", true);
        const auto *input = ImGui::GetInputTextState(fixture.Composer()->GetID("##Prompt"));
        REQUIRE(input);
        CHECK(std::string_view{input->TextA.Data} == "Keep this draft");
    }

    TEST_CASE("Local chat stays in the right dock and keeps localized controls within its resized width", "[editor][agent][gui]") {
        const std::string locale = GENERATE("en-US", "tr-TR");
        const float displayScale = GENERATE(1.0F, 1.5F, 2.0F);
        LocalAgentFixture fixture{locale};
        Theme::ApplyUiScale(100, displayScale);
        ImGui::GetIO().DisplayFramebufferScale = {displayScale, displayScale};
        const auto &right = fixture.panels.GetPanelsForArea(WorkspaceDockArea::Right);
        REQUIRE(right.size() == 1);
        CHECK(right.front()->GetId() == "horo.local_agent");
        for (const auto width : {430.0F, 185.0F, 430.0F}) {
            CAPTURE(locale, displayScale, width);
            // ContentSizeIdeal is from the preceding frame. Allow the vertical scrollbar allocation to settle first.
            fixture.Draw(width);
            fixture.Draw(width);
            fixture.Draw(width);
            const auto *chat = fixture.ChatWindow();
            REQUIRE(chat);
            CHECK(chat->ContentSizeIdeal.x <= chat->InnerRect.GetWidth());
            CHECK(chat->Size.x < width);
            const auto *composer = fixture.Composer();
            REQUIRE(composer);
            CHECK(composer->ContentSizeIdeal.x <= composer->InnerRect.GetWidth());
            CHECK(composer->ScrollMax.y == 0.0F);
        }
    }

    /** @brief Finds the complete action text in ImGui's button log, allowing presentation line breaks. */
    std::string_view FindLoggedButton(const std::string_view log, const std::string_view label) {
        const auto withoutLayoutWhitespace = [](std::string value) {
            std::erase_if(value, [](const char character) {
                return character == ' ' || character == '\n' || character == '\r';
            });
            return value;
        };
        const auto letters = withoutLayoutWhitespace(std::string{label});
        for (auto begin = log.find('['); begin != std::string_view::npos; begin = log.find('[', begin + 1)) {
            const auto end = log.find(']', begin + 1);
            REQUIRE(end != std::string_view::npos);
            const auto button = log.substr(begin + 1, end - begin - 1);
            if (withoutLayoutWhitespace(std::string{button}) == letters)
                return button;
        }
        return {};
    }

    TEST_CASE("Chat attachment actions wrap across dock resizes and retain keyboard selection", "[editor][agent][gui][source]") {
        LocalAgentFixture fixture{"tr-TR", [](PanelContext &context) {
            context.openSourceSnapshots = [] {
                return std::span<const SourceDocumentSnapshot>{};
            };
        }};
        fixture.Draw(420);
        fixture.OpenModel();
        fixture.Enter("##Endpoint", "http://127.0.0.1:11434");
        fixture.Enter("##Model", "local-test");
        fixture.Enter("##Prompt", "Review an open file");
        const auto button = [&](const std::string &text, const char *key) {
            return FindLoggedButton(text, fixture.gui.localization.Get("editor", key));
        };
        CHECK(button(fixture.DrawnText(), "workspace.local_agent.context_file_offer").empty());
        fixture.ToggleTools();
        fixture.Activate("###section_sources");
        fixture.Activate("###section_clipboard");
        fixture.Activate("###section_build");
        constexpr auto offer = "workspace.local_agent.context_file_offer";
        const auto wide = fixture.DrawnText(720);
        REQUIRE_FALSE(button(wide, offer).empty());
        CHECK(button(wide, offer).find('\n') == std::string_view::npos);

        Theme::ApplyUiScale(100, 1.0F, 2.0F);
        constexpr float width = 185;
        fixture.Draw(width);
        const auto narrow = fixture.DrawnText(width);
        for (const auto *key :
             {offer, "workspace.local_agent.context_clipboard_report", "workspace.local_agent.context_active_build_diagnostics_offer"}) {
            CAPTURE(key);
            CHECK(button(narrow, key).find('\n') != std::string_view::npos);
        }
        auto *chat = fixture.ChatWindow();
        REQUIRE(chat);
        ImGui::FocusWindow(chat);
        ImGui::ActivateItemByID(chat->GetID("###context_file_offer"));
        fixture.Draw(width);
        const auto picker = fixture.DrawnText(width);
        CHECK(button(picker, offer).empty());
        CHECK(button(picker, "workspace.local_agent.context_cancel").find('\n') != std::string_view::npos);
        ImGui::ActivateItemByID(chat->GetID("###context_cancel"));
        fixture.Draw(width);
        const auto restored = fixture.DrawnText(720);
        CHECK_FALSE(button(restored, offer).empty());
        CHECK(button(restored, offer).find('\n') == std::string_view::npos);
    }

    TEST_CASE("Narrow Turkish Play pointing buttons wrap and retain their keyboard identity", "[editor][agent][gui][play]") {
        CancellationSource selectionLifetime;
        using Pointing = EditorLocalAgentXrPointingPort;
        std::size_t starts{}, cancellations{};
        const Pointing pointing{[] {
            return true;
        }, [&](CancellationToken lifetime) {
            CHECK(lifetime == selectionLifetime.Token());
            ++starts;
            return std::optional<std::uint64_t>{8};
        }, [](std::uint64_t) -> std::optional<Pointing::Capture> {
            return Pointing::Capture{};
        }, [&](std::uint64_t) {
            ++cancellations;
        }};
        LocalAgentFixture fixture{"tr-TR", [&](PanelContext &context) {
            context.captureSceneSelection = [&](AgentSceneSelectionPurpose) {
                return std::optional{AgentSceneSelectionSnapshot{.lifetime = selectionLifetime.Token()}};
            };
            context.reviewAgentSceneReferences = [](const AgentSceneReferenceRequest &) -> std::optional<AgentSceneReferenceReview> {
                return std::nullopt;
            };
            context.agentSceneReferencesCurrent = [](const AgentSceneReferenceReview &) {
                return true;
            };
        }, {}, {.policy = EditorModelProviderPolicy::LocalOnly}, true, pointing};
        Theme::ApplyUiScale(100, 1.0F, 2.0F);

        fixture.Draw(185);
        fixture.Activate("###xr_play_pointing_review");
        REQUIRE(starts == 1);
        fixture.Draw(185);
        fixture.Draw(185);
        const auto drawn = fixture.DrawnText(185);
        const auto &translated = fixture.gui.localization.Get("editor", "workspace.local_agent.xr_play_pointing_cancel");
        const auto wrapped = FindLoggedButton(drawn, translated);
        REQUIRE_FALSE(wrapped.empty());
        CHECK(wrapped.find('\n') != std::string_view::npos);

        constexpr std::size_t steadyFrames = 16;
        {
            const Horo::Tests::AllocationProbe::ScopedMeasurement measurement;
            for (std::size_t frame = 0; frame < steadyFrames; ++frame)
                fixture.Draw(185);
            CHECK(measurement.Snapshot().requests <= 4 * steadyFrames);
        }

        auto *chat = fixture.ChatWindow();
        REQUIRE(chat);
        ImGui::FocusWindow(chat);
        ImGui::SetFocusID(chat->GetID("###xr_play_pointing_cancel"), chat);
        CHECK(fixture.DrawnText(185).find(translated) != std::string::npos);

        fixture.Activate("###xr_play_pointing_cancel");
        CHECK(cancellations == 1);
    }

    TEST_CASE("Narrow Play review choices remain legible and usable without speech", "[editor][agent][gui][play]") {
        const bool contacts = GENERATE(false, true);
        std::size_t selectionReads{}, contactReads{};
        LocalAgentFixture fixture{"tr-TR", [&](PanelContext &context) {
            context.canReviewSelectedPlayReferences = [] {
                return true;
            };
            context.readSelectedPlayReferences = [&] {
                ++selectionReads;
                return std::optional{AgentSceneReferenceReview{.documentRevision = 9}};
            };
            context.agentSceneReferencesCurrent = [](const auto &) {
                return true;
            };
            context.canReviewAgentSceneContacts = [] {
                return true;
            };
            context.readAgentSceneContacts = [&] {
                ++contactReads;
                return std::optional{AgentSceneContactReview{.object = 301, .completedTick = 405}};
            };
            context.agentSceneContactsCurrent = [](const auto &) {
                return true;
            };
        }};
        Theme::ApplyUiScale(100, 1.0F, 2.0F);
        constexpr float width = 185.0F;
        fixture.Draw(width);
        fixture.Draw(width);
        const auto text = fixture.DrawnText(width);
        const auto key = contacts ? "workspace.local_agent.xr_contacts_review" : "workspace.local_agent.xr_play_selection_review";
        const auto &label = fixture.gui.localization.Get("editor", key);
        const auto wrapped = FindLoggedButton(text, label);
        CHECK_FALSE(wrapped.empty());
        CHECK(wrapped.find('\n') != std::string_view::npos);
        CHECK(selectionReads == 0);
        CHECK(contactReads == 0);

        auto *chat = fixture.ChatWindow();
        REQUIRE(chat);
        ImGui::FocusWindow(chat);
        ImGui::ActivateItemByID(chat->GetID(contacts ? "###xr_contacts_review" : "###xr_play_selection_review"));
        fixture.Draw(width);
        CHECK(selectionReads == (contacts ? 0U : 1U));
        CHECK(contactReads == (contacts ? 1U : 0U));
    }

    TEST_CASE("Play contact review works without a speech provider and clears when its scene retires", "[editor][agent][gui][play]") {
        unsigned reads = 0;
        bool current = true;
        bool playing = false;
        LocalAgentFixture fixture{"en-US", [&](PanelContext &context) {
            context.canReviewAgentSceneContacts = [&] {
                return playing;
            };
            context.readAgentSceneContacts = [&] {
                ++reads;
                AgentSceneContactReview review{.object = 301, .completedTick = 405};
                review.contacts[0] = {507, AgentSceneContactKind::TriggerEnter};
                review.contacts[1] = {507, AgentSceneContactKind::TriggerExit};
                review.contacts[2] = {601, AgentSceneContactKind::ContactEnd};
                review.count = 3;
                return std::optional{review};
            };
            context.agentSceneContactsCurrent = [&](const AgentSceneContactReview &review) {
                return current && review.object == 301;
            };
        }};
        constexpr std::string_view button = "Review selected object's physics events";
        constexpr std::string_view contact = "Trigger entry #507";
        CHECK(FindLoggedButton(fixture.DrawnText(), button).empty());
        playing = true;
        CHECK_FALSE(FindLoggedButton(fixture.DrawnText(), button).empty());
        CHECK(reads == 0);

        fixture.Activate("###xr_contacts_review");
        const auto reviewed = fixture.DrawnText();
        CHECK(reviewed.find("Completed physics tick 405") != std::string::npos);
        CHECK(reviewed.find(contact) != std::string::npos);
        CHECK(reviewed.find("Trigger exit #507") != std::string::npos);
        CHECK(reviewed.find("Contact ended #601") != std::string::npos);
        CHECK(reads == 1);

        current = false;
        const auto withdrawn = fixture.DrawnText();
        CHECK(withdrawn.find(contact) == std::string::npos);
        CHECK(withdrawn.find("Trigger exit #507") == std::string::npos);
        CHECK(withdrawn.find("Contact ended #601") == std::string::npos);
        CHECK(withdrawn.find("A complete physics event review is unavailable") != std::string::npos);
        current = true;
        playing = false;
        CHECK(FindLoggedButton(fixture.DrawnText(), button).empty());
        playing = true;
        CHECK(fixture.DrawnText().find(contact) == std::string::npos);
        CHECK(reads == 1);
    }

    TEST_CASE("Play selection review needs no speech or model provider", "[editor][agent][gui][play]") {
        std::size_t reads{};
        bool current = true;
        bool playing = false;
        LocalAgentFixture fixture{"en-US", [&](PanelContext &context) {
            context.readSelectedPlayReferences = [&] {
                ++reads;
                AgentSceneReferenceReview review{.documentRevision = 9};
                review.candidates[0] = {42, AgentSceneReferenceState::Available};
                review.count = 1;
                return std::optional{review};
            };
            context.agentSceneReferencesCurrent = [&](const auto &) {
                return current;
            };
            context.canReviewSelectedPlayReferences = [&] {
                return playing;
            };
        }};
        constexpr std::string_view button = "Review current Play selection";
        constexpr std::string_view candidate = "Available #42";
        CHECK(FindLoggedButton(fixture.DrawnText(), button).empty());
        playing = true;
        CHECK_FALSE(FindLoggedButton(fixture.DrawnText(), button).empty());
        CHECK(reads == 0);

        fixture.Activate("###xr_play_selection_review");
        CHECK(fixture.DrawnText().find(candidate) != std::string::npos);
        CHECK(reads == 1);
        current = false;
        CHECK(fixture.DrawnText().find(candidate) == std::string::npos);
        CHECK(fixture.DrawnText().find("The captured selection or Play scene is no longer current.") != std::string::npos);
        current = true;
        playing = false;
        CHECK(FindLoggedButton(fixture.DrawnText(), button).empty());
        playing = true;
        CHECK(fixture.DrawnText().find(candidate) == std::string::npos);
        CHECK(reads == 1);
    }

    TEST_CASE("Play selection review explains an oversized current selection", "[editor][agent][gui][play]") {
        const bool turkish = GENERATE(false, true);
        std::size_t reads{};
        bool current = true, playing = true;
        LocalAgentFixture fixture{turkish ? "tr-TR" : "en-US", [&](PanelContext &context) {
            context.readSelectedPlayReferences = [&]() -> std::optional<AgentSceneReferenceReview> {
                ++reads;
                return AgentSceneReferenceReview{.documentRevision = 9,
                                                 .outcome = AgentSceneReferenceReview::Outcome::SelectionLimitExceeded};
            };
            context.agentSceneReferencesCurrent = [&](const auto &review) {
                CHECK(review.documentRevision == 9);
                return current;
            };
            context.canReviewSelectedPlayReferences = [&] {
                return playing;
            };
        }};
        Theme::ApplyUiScale(100, 1.0F, 2.0F);
        const auto initial = fixture.DrawnText(185);
        const auto &label = fixture.gui.localization.Get("editor", "workspace.local_agent.xr_play_selection_review");
        REQUIRE_FALSE(FindLoggedButton(initial, label).empty());
        auto *chat = fixture.ChatWindow();
        REQUIRE(chat);
        ImGui::FocusWindow(chat);
        ImGui::ActivateItemByID(chat->GetID("###xr_play_selection_review"));
        const auto review = fixture.DrawnText(185);
        CHECK(reads == 1);
        const auto guidance = turkish ? "En fazla 16" : "Select up to 16";
        CHECK(review.find(guidance) != std::string::npos);
        const auto &stale = fixture.gui.localization.Get("editor", "workspace.local_agent.xr_reference_stale");
        CHECK(review.find(stale) == std::string::npos);
        CHECK(review.find(turkish ? "Kullanılabilir #" : "Available #") == std::string::npos);
        current = false;
        const auto withdrawn = fixture.DrawnText(185);
        CHECK(withdrawn.find(guidance) == std::string::npos);
        CHECK(withdrawn.find(stale) != std::string::npos);
        current = true;
        playing = false;
        CHECK(FindLoggedButton(fixture.DrawnText(185), label).empty());
        playing = true;
        CHECK(fixture.DrawnText(185).find(guidance) == std::string::npos);
        CHECK(reads == 1);
    }

    TEST_CASE("Play reference review identifies ambiguous candidates by authored name", "[editor][agent][gui][play]") {
        const bool turkish = GENERATE(false, true);
        const bool detachDuringValidation = GENERATE(false, true);
        bool current = true;
        bool detach{};
        LocalAgentFixture *attachment{};
        LocalAgentFixture fixture{turkish ? "tr-TR" : "en-US", [&](PanelContext &context) {
            context.readSelectedPlayReferences = [] {
                AgentSceneReferenceReview review{.documentRevision = 9};
                review.candidates[0] = {.object = 42,
                                        .state = AgentSceneReferenceState::Available,
                                        .displayName = "Near box ##literal {x} %s"};
                review.candidates[1] = {.object = 43, .state = AgentSceneReferenceState::Locked, .displayName = "Locked box"};
                review.candidates[2] = {.object = 44, .state = AgentSceneReferenceState::OutOfScope, .displayName = "Withheld label"};
                review.count = 3;
                return std::optional{review};
            };
            context.agentSceneReferencesCurrent = [&](const auto &review) {
                if (detach) {
                    attachment->panels.DetachAll();
                    CHECK(review.Candidates().front().displayName == "Near box ##literal {x} %s");
                    return true;
                }
                return current;
            };
            context.canReviewSelectedPlayReferences = [] {
                return true;
            };
        }};
        attachment = &fixture;
        Theme::ApplyUiScale(100, 1.0F, 2.0F);
        fixture.Draw(185);
        auto *chat = fixture.ChatWindow();
        REQUIRE(chat);
        ImGui::FocusWindow(chat);
        ImGui::ActivateItemByID(chat->GetID("###xr_play_selection_review"));
        const auto text = fixture.DrawnText(185);
        const auto &locale = fixture.gui.localization;
        const auto &ambiguity = locale.Get("editor", "workspace.local_agent.xr_reference_ambiguous");
        const auto &available = locale.Get("editor", "workspace.local_agent.xr_reference_available");
        const auto &locked = locale.Get("editor", "workspace.local_agent.xr_reference_locked");
        const auto &outOfScope = locale.Get("editor", "workspace.local_agent.xr_reference_out_of_scope");
        CHECK(text.find(ambiguity) != std::string::npos);
        CHECK(text.find(available + " #42") != std::string::npos);
        CHECK(text.find(locked + " #43") != std::string::npos);
        CHECK(text.find(outOfScope + " #44") != std::string::npos);
        CHECK(text.find("Near box ##literal {x} %s") != std::string::npos);
        CHECK(text.find("Locked box") != std::string::npos);
        CHECK(text.find("Withheld label") == std::string::npos);
        current = false;
        detach = detachDuringValidation;
        const auto stale = fixture.DrawnText(185);
        CHECK(stale.find("Near box ##literal {x} %s") == std::string::npos);
        CHECK(stale.find("Locked box") == std::string::npos);
    }

    TEST_CASE("Simulator Aim offers a distinct keyboard review with setup guidance", "[editor][agent][gui][play]") {
        using Pointing = EditorLocalAgentXrPointingPort;
        using enum XR::XRTrackedDeviceRole;
        const bool turkish = GENERATE(false, true);
        const auto *locale = turkish ? "tr-TR" : "en-US";
        CancellationSource selectionLifetime;
        bool leftAvailable{}, rightAvailable{};
        std::size_t inspections{}, reviews{}, cancellations{};
        std::optional<XR::XRTrackedDeviceRole> selected;
        const auto available = [&](const XR::XRTrackedDeviceRole controller) {
            return controller == LeftController ? leftAvailable : rightAvailable;
        };
        const Pointing pointing{.read = [&](const std::uint64_t id) -> std::optional<Pointing::Capture> {
            CHECK(id == inspections);
            if (!selected || !available(*selected))
                return std::nullopt;
            return EditorLocalAgentXrPointingEvidence{.worldGeneration = 3,
                                                      .structuralRevision = 5,
                                                      .objects = {*selected == LeftController ? 42U : 43U},
                                                      .count = 1};
        },
                                .cancel =
                                    [&](std::uint64_t id) {
            CHECK(id == inspections);
            selected.reset();
            ++cancellations;
        },
                                .simulatorAim = {.available = available,
                                                 .start = [&](const XR::XRTrackedDeviceRole controller, const CancellationToken lifetime) {
            CHECK(lifetime == selectionLifetime.Token());
            CHECK(available(controller));
            selected = controller;
            return std::optional<std::uint64_t>{++inspections};
        }}};
        LocalAgentFixture fixture{locale, [&](PanelContext &context) {
            context.captureSceneSelection = [&](const AgentSceneSelectionPurpose purpose) {
                CHECK(purpose == AgentSceneSelectionPurpose::ImmersivePlay);
                return std::optional{AgentSceneSelectionSnapshot{.lifetime = selectionLifetime.Token()}};
            };
            context.reviewAgentSceneReferences = [&](const AgentSceneReferenceRequest &request) {
                CHECK(request.source == AgentSceneReferenceSource::Pointing);
                CHECK(request.worldGeneration == 3);
                CHECK(request.structuralRevision == 5);
                REQUIRE(request.objects.size() == 1);
                ++reviews;
                AgentSceneReferenceReview review;
                review.candidates[0] = {request.objects[0], AgentSceneReferenceState::Available};
                review.count = 1;
                return std::optional{review};
            };
            context.agentSceneReferencesCurrent = [](const auto &) {
                return true;
            };
        }, {}, {.policy = EditorModelProviderPolicy::LocalOnly}, true, pointing};

        Theme::ApplyUiScale(100, 1.0F, 2.0F);
        fixture.Draw(185);
        fixture.ToggleTools();
        fixture.Activate("###section_xr");
        const auto initial = fixture.DrawnText(185);
        const auto left = FindLoggedButton(initial, turkish ? "Sol nişanı incele" : "Inspect left Aim");
        const auto right = FindLoggedButton(initial, turkish ? "Sağ nişanı incele" : "Inspect right Aim");
        CHECK_FALSE(left.empty());
        CHECK_FALSE(right.empty());
        CHECK(left.find('\n') != std::string_view::npos);
        CHECK(right.find('\n') != std::string_view::npos);
        CHECK(fixture.DrawnText().find(turkish ? "XR Simülatörü’nde sol" : "Enable left controller Aim") != std::string::npos);
        CHECK(fixture.DrawnText().find(turkish ? "XR Simülatörü’nde sağ" : "Enable right controller Aim") != std::string::npos);
        const auto activate = [&](const char *id) {
            auto *chat = fixture.ChatWindow();
            REQUIRE(chat);
            ImGui::FocusWindow(chat);
            ImGui::ActivateItemByID(chat->GetID(id));
            fixture.Draw(185);
        };
        constexpr auto leftAction = "###xr_play_simulator_left_aim_review";
        constexpr auto rightAction = "###xr_play_simulator_right_aim_review";
        activate(leftAction);
        activate(rightAction);
        CHECK(inspections == 0);

        const auto leftCandidate = turkish ? "Kullanılabilir #42" : "Available #42";
        const auto rightCandidate = turkish ? "Kullanılabilir #43" : "Available #43";
        rightAvailable = true;
        activate(leftAction);
        CHECK(inspections == 0);
        activate(rightAction);
        REQUIRE(inspections == 1);
        CHECK(selected == RightController);
        const auto rightReview = fixture.DrawnText();
        CHECK(rightReview.find(rightCandidate) != std::string::npos);
        CHECK(rightReview.find(leftCandidate) == std::string::npos);
        CHECK(rightReview.find(fixture.gui.localization.Get("editor", "workspace.xr_simulator.right_controller_aim")) != std::string::npos);
        CHECK(reviews == 1);

        leftAvailable = true;
        activate(leftAction);
        REQUIRE(inspections == 2);
        CHECK(selected == LeftController);
        CHECK(cancellations == 1);
        const auto leftReview = fixture.DrawnText();
        CHECK(leftReview.find(leftCandidate) != std::string::npos);
        CHECK(leftReview.find(rightCandidate) == std::string::npos);
        CHECK(leftReview.find(fixture.gui.localization.Get("editor", "workspace.xr_simulator.left_controller_aim")) != std::string::npos);
        CHECK(reviews == 2);

        leftAvailable = false;
        const auto retired = fixture.DrawnText();
        CHECK(retired.find(leftCandidate) == std::string::npos);
        CHECK(retired.find(rightCandidate) == std::string::npos);
        CHECK(inspections == 2);
        CHECK(reviews == 2);
    }

    TEST_CASE("Play pointing review waits for a current non-voice controller capture", "[editor][agent][gui][play]") {
        CancellationSource selectionLifetime;
        using Pointing = EditorLocalAgentXrPointingPort;
        bool available{};
        bool sourceCurrent{true};
        bool reviewCurrent{true};
        std::size_t starts{}, reviews{}, cancellations{};
        Pointing::Capture capture;
        const Pointing pointing{[&] {
            return available;
        }, [&](const CancellationToken lifetime) {
            CHECK_FALSE(lifetime.IsCancellationRequested());
            ++starts;
            return std::optional<std::uint64_t>{8};
        }, [&](const std::uint64_t id) -> std::optional<Pointing::Capture> {
            CHECK(id == 8);
            return sourceCurrent ? std::optional{capture} : std::nullopt;
        }, [&](const std::uint64_t id) {
            CHECK(id == 8);
            ++cancellations;
        }};
        LocalAgentFixture fixture{"en-US", [&](PanelContext &context) {
            context.captureSceneSelection = [&](const AgentSceneSelectionPurpose purpose) {
                CHECK(purpose == AgentSceneSelectionPurpose::ImmersivePlay);
                return std::optional{
                    AgentSceneSelectionSnapshot{.documentEpoch = 5, .documentRevision = 9, .lifetime = selectionLifetime.Token()}};
            };
            context.reviewAgentSceneReferences = [&](const AgentSceneReferenceRequest &request) {
                ++reviews;
                CHECK(request.documentEpoch == 5);
                CHECK(request.documentRevision == 9);
                CHECK(request.worldGeneration == 12);
                CHECK(request.structuralRevision == 7);
                CHECK(request.source == AgentSceneReferenceSource::Pointing);
                REQUIRE(request.objects.size() == 2);
                CHECK(request.objects[0] == 42);
                CHECK(request.objects[1] == 91);
                AgentSceneReferenceReview review{.documentRevision = request.documentRevision};
                review.candidates[0] = {request.objects[0], AgentSceneReferenceState::Available};
                review.candidates[1] = {request.objects[1], AgentSceneReferenceState::Locked};
                review.count = 2;
                return std::optional{review};
            };
            context.agentSceneReferencesCurrent = [&](const AgentSceneReferenceReview &review) {
                if (review.count == 0) {
                    CHECK(review.documentEpoch == 5);
                    CHECK(review.documentRevision == 9);
                    CHECK(review.worldGeneration == 12);
                    CHECK(review.structuralRevision == 7);
                    CHECK(review.lifetime == selectionLifetime.Token());
                }
                return reviewCurrent;
            };
        }, {}, {.policy = EditorModelProviderPolicy::LocalOnly}, true, pointing};

        constexpr std::string_view button = "Inspect XR pointing";
        CHECK(fixture.DrawnText().find(button) == std::string::npos);
        available = true;
        CHECK(fixture.DrawnText().find(button) != std::string::npos);
        CHECK(starts == 0);
        fixture.Activate("###xr_play_pointing_review");
        CHECK(fixture.DrawnText().find("press the controller's select control") != std::string::npos);
        CHECK(starts == 1);
        CHECK(reviews == 0);

        SECTION("a crowded ray asks for a new target without reviewing a partial result") {
            capture = EditorLocalAgentXrPointingEvidence{.worldGeneration = 12, .structuralRevision = 7};
            constexpr auto limit = AgentSceneSelectionSnapshot::MaximumObjects;
            for (std::uint64_t object = 1; object <= limit; ++object)
                REQUIRE(Pointing::AppendCandidate(capture, object));
            CHECK(Pointing::AppendCandidate(capture, 1));
            CHECK(std::get<EditorLocalAgentXrPointingEvidence>(capture).count == limit);
            CHECK_FALSE(Pointing::AppendCandidate(capture, limit + 1));
            REQUIRE(std::holds_alternative<Pointing::RequiresNarrowerTarget>(capture));
            const auto ambiguous = fixture.DrawnText(330);
            CHECK(ambiguous.find("The pointing ray hit too many objects.") != std::string::npos);
            CHECK(ambiguous.find("Available #") == std::string::npos);
            CHECK(ambiguous.find("press the controller's select control") == std::string::npos);
            CHECK(reviews == 0);
            SECTION("XR source retirement withdraws the clarification") {
                sourceCurrent = false;
            }
            SECTION("new topology withdraws the clarification") {
                reviewCurrent = false;
            }
            const auto expired = fixture.DrawnText(330);
            CHECK(expired.find("The pointing ray hit too many objects.") == std::string::npos);
            CHECK(expired.find("is unavailable or no longer current.") != std::string::npos);
            CHECK(reviews == 0);
            return;
        }

        capture = EditorLocalAgentXrPointingEvidence{.worldGeneration = 12, .structuralRevision = 7, .objects = {42, 91}, .count = 2};
        const auto reviewed = fixture.DrawnText();
        CHECK(reviewed.find("Available #42") != std::string::npos);
        CHECK(reviewed.find("Locked #91") != std::string::npos);
        CHECK(fixture.DrawnText().find("Available #42") != std::string::npos);
        CHECK(reviews == 1);

        SECTION("source retirement withdraws the result") {
            sourceCurrent = false;
        }
        SECTION("workspace retirement withdraws the result") {
            selectionLifetime.RequestCancellation();
        }
        CHECK(fixture.DrawnText().find("Available #42") == std::string::npos);
        fixture.agent.panel->OnPresentationHidden(fixture.command);
        CHECK(cancellations == 1);
        CHECK(fixture.DrawnText().find("Dismiss pointing review") == std::string::npos);
        CHECK(reviews == 1);
    }

    TEST_CASE("Cloud provider selection leaves local Play diagnostics available", "[editor][agent][gui][play]") {
        Horo::Tests::OwnedTestDirectory directory{"cloud-play-diagnostics"};
        const auto probe = std::make_shared<CloudCredentialProbe>();
        auto profiles = std::make_shared<
            EditorCloudModelProfileStore>(directory.Path() / "connection.profile",
                                          std::make_shared<
                                              Security::PersistentCredentialStore>(probe, Platform::CreateNativeSecureRandomSource()));
        unsigned reads{};
        bool current = true;
        LocalAgentFixture fixture{"tr-TR", [&](PanelContext &context) {
            context.canReviewSelectedPlayReferences = [] {
                return true;
            };
            context.readSelectedPlayReferences = [&] {
                ++reads;
                AgentSceneReferenceReview review{.documentRevision = 9};
                review.candidates[0] = {42, AgentSceneReferenceState::Available};
                review.count = 1;
                return std::optional{review};
            };
            context.agentSceneReferencesCurrent = [&](const auto &) {
                return current;
            };
        }, std::move(profiles)};
        Theme::ApplyUiScale(150, 1.0F);
        fixture.Draw(420);
        fixture.OpenModel();
        fixture.Activate("###cloud_use");
        const auto cloud = fixture.DrawnText(330);
        CHECK_FALSE(FindLoggedButton(cloud, "Yerel model kullan").empty());
        CHECK_FALSE(FindLoggedButton(cloud, "Play modundaki güncel seçimi incele").empty());
        CHECK(reads == 0);

        fixture.Activate("###xr_play_selection_review");
        const auto reviewed = fixture.DrawnText(330);
        CHECK(reviewed.find("Kullanılabilir #42") != std::string::npos);
        CHECK(reads == 1);
        current = false;
        const auto retired = fixture.DrawnText(330);
        CHECK(retired.find("Kullanılabilir #42") == std::string::npos);
        CHECK(retired.find("Kaydedilen seçim veya Play sahnesi artık güncel değil.") != std::string::npos);
        CHECK(probe->resolutions == 0);
    }

    TEST_CASE("Viewport numbers are captured only after a user opens their review", "[editor][agent][gui][viewport]") {
        CancellationSource owner;
        int captured{};
        LocalAgentFixture fixture{"en-US", [&](PanelContext &context) {
            context.captureAgentViewport = [&](AgentViewportComponents) {
                ++captured;
                return AgentSceneSelectionSnapshot{.documentEpoch = 1,
                                                   .lifetime = owner.Token(),
                                                   .viewport = AgentViewportOverview{.revision = 1,
                                                                                     .position = {4, 5, 6},
                                                                                     .target = {},
                                                                                     .up = {0, 1, 0},
                                                                                     .verticalExtent = 1,
                                                                                     .nearPlane = 0.1F,
                                                                                     .farPlane = 100}};
            };
        }};
        fixture.Draw(420);
        fixture.OpenModel();
        fixture.Enter("##Endpoint", "http://127.0.0.1:11434");
        fixture.Enter("##Model", "local-test");
        fixture.Enter("##Prompt", "Explain this view");
        CHECK(captured == 0);
        CHECK(fixture.DrawnText().find("camera.position") == std::string::npos);
        fixture.ToggleTools();
        fixture.Activate("###section_scene");
        fixture.Activate("###context_viewport_offer");
        CHECK(captured == 1);
        CHECK(fixture.DrawnText().find("camera.position = [4, 5, 6]") != std::string::npos);
        owner.RequestCancellation();
        fixture.Activate("###context_approve");
        CHECK(fixture.DrawnText().find("camera.position") == std::string::npos);
        CHECK(fixture.DrawnText().find("Stop") == std::string::npos);
        CHECK(captured == 1);
    }

    TEST_CASE("An exhausted provider budget preserves the viewport disclosure until discard", "[editor][agent][gui][provider-budget]") {
        const bool session = GENERATE(false, true);
        const EditorProviderOperationLimits limits =
            session ? EditorProviderOperationLimits{.session = 0} : EditorProviderOperationLimits{.project = 0};
        const CancellationSource owner;
        std::size_t captures{};
        LocalAgentFixture fixture{"en-US", [&](PanelContext &context) {
            context.captureAgentViewport = [&](AgentViewportComponents) {
                ++captures;
                return AgentSceneSelectionSnapshot{.documentEpoch = 1,
                                                   .lifetime = owner.Token(),
                                                   .viewport = AgentViewportOverview{.revision = 1,
                                                                                     .position = {4, 5, 6},
                                                                                     .target = {},
                                                                                     .up = {0, 1, 0},
                                                                                     .verticalExtent = 1,
                                                                                     .nearPlane = 0.1F,
                                                                                     .farPlane = 100}};
            };
        }, {}, {.limits = limits, .policy = EditorModelProviderPolicy::LocalOnly}};
        fixture.Draw(420);
        fixture.OpenModel();
        fixture.Enter("##Endpoint", "http://127.0.0.1:11434");
        fixture.Enter("##Model", "local-test");
        fixture.Enter("##Prompt", "Explain the reviewed viewport");
        fixture.ToggleTools();
        fixture.Activate("###section_scene");
        fixture.Activate("###context_viewport_offer");
        constexpr std::string_view evidence = "camera.position = [4, 5, 6]";
        const auto *reason =
            session ? "AI provider operation limit for this editor session" : "AI provider operation limit for this project";
        const auto *usage = session ? "Editor session AI operations 0/0" : "Project AI operations 0/0";
        const auto reviewed = fixture.DrawnText();
        REQUIRE(reviewed.find(evidence) != std::string::npos);
        CHECK(reviewed.find(reason) != std::string::npos);
        CHECK(reviewed.find(usage) != std::string::npos);

        fixture.Activate("###context_approve");
        const auto exhausted = fixture.DrawnText();
        CHECK(exhausted.find(evidence) != std::string::npos);
        CHECK(exhausted.find(reason) != std::string::npos);
        CHECK(exhausted.find(usage) != std::string::npos);
        CHECK(exhausted.find("Waiting for the local model service") == std::string::npos);
        CHECK(captures == 1);
        CHECK_FALSE(owner.Token().IsCancellationRequested());

        fixture.Activate("###context_cancel");
        CHECK(fixture.DrawnText().find(evidence) == std::string::npos);
    }

    TEST_CASE("A viewport action opens an editable chat preview with opt-in transforms", "[editor][agent][gui][viewport]") {
        CancellationSource owner;
        CancellationSource replacement;
        bool replaceSelection = false;
        bool moveCamera = false;
        bool unavailable = false;
        bool keepTransforms = false;
        AgentSceneSelectionSnapshot selection{.documentEpoch = 1,
                                              .objects = {42},
                                              .objectCount = 1,
                                              .lifetime = owner.Token(),
                                              .viewport = AgentViewportOverview{.revision = 1,
                                                                                .position = {4, 5, 6},
                                                                                .up = {0, 1, 0},
                                                                                .verticalExtent = 1,
                                                                                .nearPlane = 0.1F,
                                                                                .farPlane = 100}};
        auto offered = std::optional{selection};
        LocalAgentFixture fixture{"en-US", [&](PanelContext &context) {
            context.takeAgentViewportReview = [&] {
                return std::exchange(offered, std::nullopt);
            };
            context.captureAgentViewport = [&](const AgentViewportComponents scope) -> std::optional<AgentSceneSelectionSnapshot> {
                if (unavailable)
                    return std::nullopt;
                auto result = selection;
                if (replaceSelection) {
                    owner.RequestCancellation();
                    result.lifetime = replacement.Token();
                    result.selectionRevision = 2;
                    result.objects.front() = 77;
                }
                if (moveCamera) {
                    owner.RequestCancellation();
                    result.lifetime = replacement.Token();
                    ++result.viewport->revision;
                    result.viewport->position[0] = 20;
                }
                if (keepTransforms || scope == AgentViewportComponents::LocalTransforms) {
                    result.transforms[0] = {result.objects.front(), {7, 8, 9}, {0, 0, 0, 1}, {1, 1, 1}};
                    result.transformCount = 1;
                }
                return result;
            };
        }};
        CHECK(fixture.DrawnText().find("camera.position = [4, 5, 6]") != std::string::npos);
        CHECK_FALSE(offered);
        CHECK(fixture.DrawnText().find("local transform:") == std::string::npos);
        fixture.Enter("##Prompt", "Explain the selected transform");
        SECTION("the same capture can add and remove component values") {
            fixture.Activate("###context_viewport_add_transforms");
            CHECK(fixture.DrawnText().find("object 42 local transform: translation = [7, 8, 9]") != std::string::npos);
            fixture.Activate("###context_viewport_remove_transforms");
            CHECK(fixture.DrawnText().find("local transform:") == std::string::npos);
        }
        SECTION("removing transforms withdraws the old preview even when recapture fails") {
            fixture.Activate("###context_viewport_add_transforms");
            REQUIRE(fixture.DrawnText().find("object 42 local transform:") != std::string::npos);
            SECTION("the viewport is unavailable") {
                unavailable = true;
            }
            SECTION("the owner still includes transforms") {
                keepTransforms = true;
            }
            fixture.Activate("###context_viewport_remove_transforms");
            const auto drawn = fixture.DrawnText();
            CHECK(drawn.find("local transform:") == std::string::npos);
            CHECK(drawn.find(fixture.gui.localization.Get("editor", "workspace.local_agent.context_viewport_unavailable")) !=
                  std::string::npos);
        }
        SECTION("a replacement selected during the component read needs its own review") {
            replaceSelection = true;
            fixture.Activate("###context_viewport_add_transforms");
            const auto drawn = fixture.DrawnText();
            CHECK(drawn.find("camera.position") == std::string::npos);
            CHECK(drawn.find("object 77 local transform") == std::string::npos);
            CHECK(drawn.find(fixture.gui.localization.Get("editor", "workspace.local_agent.context_stale")) != std::string::npos);
        }
        SECTION("a camera moved during the component read needs its own review") {
            moveCamera = true;
            fixture.Activate("###context_viewport_add_transforms");
            const auto drawn = fixture.DrawnText();
            CHECK(drawn.find("camera.position") == std::string::npos);
            CHECK(drawn.find("object 42 local transform") == std::string::npos);
            CHECK(drawn.find(fixture.gui.localization.Get("editor", "workspace.local_agent.context_stale")) != std::string::npos);
        }
    }

    TEST_CASE("Viewport context review discloses its current local destination without credentials", "[editor][agent][gui][viewport]") {
        const auto *language = GENERATE("en-US", "tr-TR");
        const float width = std::string_view{language} == "en-US" ? 420.0F : 185.0F;
        CancellationSource owner;
        std::optional<AgentSceneSelectionSnapshot> offered;
        LocalAgentFixture fixture{language, [&](PanelContext &context) {
            context.takeAgentViewportReview = [&] {
                return std::exchange(offered, std::nullopt);
            };
        }, {}, {.limits = {.session = 2}}};
        const auto label = [&](const char *key) {
            return fixture.gui.localization.Get("editor", std::string{"workspace.local_agent."} + key);
        };
        const auto reviewText = [&] {
            const auto rendered = fixture.DrawnText(width);
            const auto first = rendered.find(label("context_review"));
            REQUIRE(first != std::string::npos);
            const auto cancel = FindLoggedButton(std::string_view{rendered}.substr(first), label("context_cancel"));
            REQUIRE_FALSE(cancel.empty());
            const auto last = rendered.find(cancel, first);
            REQUIRE(last != std::string::npos);
            CHECK(rendered.find(label("session_model_budget_usage") + " 0/2") != std::string::npos);
            return rendered.substr(first, last - first);
        };
        constexpr auto FirstAddress = "http://127.0.0.1:11434/local-models";
        constexpr auto FirstModel = "scene-review:current";
        constexpr auto NextAddress = "http://[::1]:11435/second-route";
        constexpr auto NextModel = "scene-review:updated";
        constexpr auto InvalidAddress = "http://example-name:example-secret@localhost:11434/data?example-query#example-fragment";
        fixture.Draw(width);
        fixture.OpenModel();
        fixture.Enter("##Endpoint", FirstAddress);
        fixture.Enter("##Model", FirstModel);
        fixture.Enter("##Prompt", "Explain the current camera");
        offered.emplace(AgentSceneSelectionSnapshot{.documentEpoch = 1,
                                                    .lifetime = owner.Token(),
                                                    .viewport = AgentViewportOverview{.revision = 1,
                                                                                      .position = {4, 5, 6},
                                                                                      .up = {0, 1, 0},
                                                                                      .verticalExtent = 1,
                                                                                      .nearPlane = 0.1F,
                                                                                      .farPlane = 100}});

        const auto initial = reviewText();
        CHECK_FALSE(offered);
        CHECK(initial.find("camera.position = [4, 5, 6]") != std::string::npos);
        CHECK(initial.find(label("endpoint")) != std::string::npos);
        CHECK(initial.find(FirstAddress) != std::string::npos);
        CHECK(initial.find(label("model")) != std::string::npos);
        CHECK(initial.find(FirstModel) != std::string::npos);

        fixture.Enter("##Endpoint", NextAddress);
        fixture.Enter("##Model", NextModel);
        const auto changed = reviewText();
        CHECK(changed.find("camera.position = [4, 5, 6]") != std::string::npos);
        CHECK(changed.find(NextAddress) != std::string::npos);
        CHECK(changed.find(NextModel) != std::string::npos);
        CHECK(changed.find(FirstAddress) == std::string::npos);
        CHECK(changed.find(FirstModel) == std::string::npos);

        fixture.Enter("##Endpoint", InvalidAddress);
        fixture.Activate("###context_approve");
        const auto invalid = reviewText();
        CHECK(invalid.find(label("invalid")) != std::string::npos);
        CHECK(invalid.find("camera.position = [4, 5, 6]") != std::string::npos);
        CHECK(invalid.find("example-name") == std::string::npos);
        CHECK(invalid.find("example-secret") == std::string::npos);
        CHECK(invalid.find("example-query") == std::string::npos);
        CHECK(invalid.find("example-fragment") == std::string::npos);
        CHECK(invalid.find(NextAddress) == std::string::npos);

        fixture.Enter("##Endpoint", NextAddress);
        const auto corrected = reviewText();
        CHECK(corrected.find(NextAddress) != std::string::npos);
        CHECK(corrected.find(label("invalid")) == std::string::npos);
        CHECK(corrected.find("camera.position = [4, 5, 6]") != std::string::npos);
        fixture.Activate("###context_cancel");
        CHECK(fixture.DrawnText(width).find(label("context_review")) == std::string::npos);
    }

    TEST_CASE("Non-voice scene review wraps localized actions and retains keyboard dismissal", "[editor][agent][gui][play]") {
        LocalAgentFixture fixture{GENERATE("en-US", "tr-TR"), [](PanelContext &context) {
            context.sceneObjectCount = [] {
                return AgentSceneCountSnapshot{1, 1, 3};
            };
            context.captureAgentViewport = [](AgentViewportComponents) -> std::optional<AgentSceneSelectionSnapshot> {
                return std::nullopt;
            };
        }};
        fixture.Draw(420);
        fixture.OpenModel();
        fixture.Enter("##Endpoint", "http://127.0.0.1:11434");
        fixture.Enter("##Model", "local-test");
        fixture.Enter("##Prompt", "Count the objects");
        fixture.ToggleTools();
        fixture.Activate("###section_scene");
        Theme::ApplyUiScale(100, 1.0F, 2.0F);
        constexpr float width = 185;
        const auto checkActions = [&](std::initializer_list<const char *> keys) {
            fixture.Draw(width);
            const auto text = fixture.DrawnText(width);
            for (const auto *key : keys) {
                CAPTURE(key);
                const auto &label = fixture.gui.localization.Get("editor", std::string{"workspace.local_agent."} + key);
                const auto wrapped = FindLoggedButton(text, label);
                REQUIRE_FALSE(wrapped.empty());
                CHECK(wrapped.find('\n') != std::string_view::npos);
            }
        };
        checkActions({"context_scene_selection_offer", "context_viewport_offer", "scene_query_review"});
        fixture.Activate("###scene_query_review");
        checkActions({"ask_with_scene_count", "scene_query_deny"});
        fixture.Activate("###scene_query_deny");
        CHECK(fixture.DrawnText(width).find("scene.inspect") == std::string::npos);
    }

    TEST_CASE("Scene query approval discloses the exact count and retires a denied or changed review", "[editor][agent][gui]") {
        AgentSceneCountSnapshot scene{1, 1, 3};
        LocalAgentFixture fixture{"en-US", [&](PanelContext &context) {
            context.sceneObjectCount = [&] {
                return scene;
            };
        }};
        fixture.Draw(420);
        fixture.OpenModel();
        fixture.Enter("##Endpoint", "http://127.0.0.1:11434");
        fixture.Enter("##Model", "local-test");
        fixture.Enter("##Prompt", "Count the objects");
        fixture.ToggleTools();
        fixture.Activate("###section_scene");
        SECTION("a destination that cannot be disclosed cannot receive approval") {
            fixture.Enter("##Endpoint", "http://localhost:11434/review?example-query");
            fixture.Activate("###scene_query_review");
            fixture.Activate("###ask_with_scene_count");
            const auto blocked = fixture.DrawnText();
            const auto tool = blocked.find("scene.inspect");
            REQUIRE(tool != std::string::npos);
            CHECK(blocked.find("Cannot show the local model address", tool) != std::string::npos);
            CHECK(blocked.find("example-query", tool) == std::string::npos);
            fixture.Activate("###scene_query_deny");
            CHECK(fixture.DrawnText().find("Scene object count query was denied.") != std::string::npos);
            return;
        }
        fixture.Activate("###ask_with_scene_count");
        CHECK(fixture.DrawnText().find("Stop") == std::string::npos);
        fixture.Activate("###scene_query_review");
        const auto review = fixture.DrawnText();
        const auto tool = review.find("scene.inspect");
        REQUIRE(tool != std::string::npos);
        CHECK(review.find("http://127.0.0.1:11434", tool) != std::string::npos);
        CHECK(review.find("local-test", tool) != std::string::npos);
        CHECK(review.find("Arguments: none") != std::string::npos);
        CHECK(review.find("layout-test") != std::string::npos);
        CHECK(review.find("Only the displayed count can be sent to the local model.") != std::string::npos);
        CHECK(review.find("Current scene objects 3") != std::string::npos);
        fixture.Activate("###scene_query_deny");
        CHECK(fixture.DrawnText().find("Scene object count query was denied.") != std::string::npos);
        CHECK(fixture.DrawnText().find("scene.inspect") == std::string::npos);

        fixture.Activate("###scene_query_review");
        fixture.Draw(420);
        SECTION("the observed count changes") {
            ++scene.count;
        }
        SECTION("an edit keeps the same count") {
            ++scene.documentRevision;
        }
        SECTION("a replacement reuses the previous revision and count") {
            ++scene.documentEpoch;
        }
        fixture.Activate("###ask_with_scene_count");
        CHECK(fixture.DrawnText().find("scene.inspect") == std::string::npos);
        CHECK(fixture.DrawnText().find("Stop") == std::string::npos);
        fixture.Activate("###scene_query_review");
        CHECK(fixture.DrawnText().find("Current scene objects " + std::to_string(scene.count)) != std::string::npos);
    }

    TEST_CASE("An exhausted provider budget preserves the scene count review until denial or retirement",
              "[editor][agent][gui][provider-budget]") {
        const bool session = GENERATE(false, true);
        const EditorProviderOperationLimits limits =
            session ? EditorProviderOperationLimits{.session = 0} : EditorProviderOperationLimits{.project = 0};
        AgentSceneCountSnapshot scene{1, 1, 3};
        LocalAgentFixture fixture{"en-US", [&](PanelContext &context) {
            context.sceneObjectCount = [&] {
                return scene;
            };
        }, {}, {.limits = limits, .policy = EditorModelProviderPolicy::LocalOnly}};
        const auto *reason =
            session ? "AI provider operation limit for this editor session" : "AI provider operation limit for this project";
        const auto *usage = session ? "Editor session AI operations 0/0" : "Project AI operations 0/0";
        constexpr std::string_view evidence = "Current scene objects 3";
        fixture.Draw(420);
        fixture.OpenModel();
        fixture.Enter("##Endpoint", "http://127.0.0.1:11434");
        fixture.Enter("##Model", "local-test");
        fixture.Enter("##Prompt", "Count the objects");
        fixture.ToggleTools();
        fixture.Activate("###section_scene");
        fixture.Activate("###scene_query_review");
        const auto reviewed = fixture.DrawnText();
        REQUIRE(reviewed.find(evidence) != std::string::npos);
        CHECK(reviewed.find(reason) != std::string::npos);
        CHECK(reviewed.find(usage) != std::string::npos);

        fixture.Activate("###ask_with_scene_count");
        const auto exhausted = fixture.DrawnText();
        CHECK(exhausted.find(evidence) != std::string::npos);
        CHECK(exhausted.find(reason) != std::string::npos);
        CHECK(exhausted.find(usage) != std::string::npos);
        CHECK(exhausted.find("Waiting for the local model service") == std::string::npos);

        fixture.Activate("###scene_query_deny");
        const auto denied = fixture.DrawnText();
        CHECK(denied.find("Scene object count query was denied.") != std::string::npos);
        CHECK(denied.find(evidence) == std::string::npos);

        fixture.Activate("###scene_query_review");
        REQUIRE(fixture.DrawnText().find(evidence) != std::string::npos);
        ++scene.documentRevision;
        const auto retired = fixture.DrawnText();
        CHECK(retired.find(evidence) == std::string::npos);
        CHECK(retired.find(usage) != std::string::npos);
    }

    TEST_CASE("Model discovery preserves the viewport review for the next inference", "[.][chat-http]") {
        const auto *modelEndpoint = std::getenv("HORO_MODEL_TEST_ENDPOINT");
        REQUIRE(modelEndpoint);
        const auto endpoint = std::string{modelEndpoint} + "/viewport-discovery";
        Horo::Tests::OwnedTestDirectory directory{"viewport-discovery-profile"};
        const auto probe = std::make_shared<CloudCredentialProbe>();
        const auto profiles = std::make_shared<
            EditorCloudModelProfileStore>(directory.Path() / "connection.profile",
                                          std::make_shared<
                                              Security::PersistentCredentialStore>(probe, Platform::CreateNativeSecureRandomSource()));
        REQUIRE(profiles
                    ->Enroll(std::nullopt, "https://provider.invalid", "fixture-model",
                             Security::SecureBytes{std::as_bytes(std::span{CloudCredentialProbe::Key})})
                    .HasValue());
        CancellationSource owner;
        auto offered = std::optional{AgentSceneSelectionSnapshot{.documentEpoch = 5,
                                                                 .documentRevision = 9,
                                                                 .selectionRevision = 7,
                                                                 .objects = {42},
                                                                 .objectCount = 1,
                                                                 .lifetime = owner.Token(),
                                                                 .viewport = AgentViewportOverview{.revision = 3,
                                                                                                   .position = {4, 5, 6},
                                                                                                   .up = {0, 1, 0},
                                                                                                   .verticalExtent = 1,
                                                                                                   .nearPlane = 0.1F,
                                                                                                   .farPlane = 100,
                                                                                                   .tool = AgentViewportTool::Rotate}}};
        LocalAgentFixture fixture{"en-US", [&](PanelContext &context) {
            context.takeAgentViewportReview = [&] {
                return std::exchange(offered, std::nullopt);
            };
        }, profiles, {.limits = {.session = 3}}};
        const auto shows = [&](const std::string_view text) {
            return fixture.DrawnText().find(text) != std::string::npos;
        };
        constexpr auto received = "Received exactly the reviewed viewport evidence.";

        fixture.Draw(420);
        CHECK_FALSE(offered);
        CHECK(shows("camera.position = [4, 5, 6]"));
        fixture.OpenModel();
        fixture.Enter("##Endpoint", endpoint.c_str());
        fixture.Activate("###discover");
        REQUIRE(Await([&] {
            return shows("Editor session AI operations 1/3") && !shows("Waiting for the local model service");
        }));
        CHECK_FALSE(shows(received));
        fixture.Activate("###cloud_use");
        REQUIRE(Await([&] {
            return shows("Use a local model") && !shows("Updating cloud connection");
        }));
        fixture.Activate("###discover");
        CHECK(shows("Review the destination for the authenticated model list request."));
        CHECK(probe->resolutions == 0);
        fixture.Activate("###cloud_approve");
        REQUIRE(Await([&] {
            return shows("Cloud authentication failed");
        }));
        CHECK(probe->resolutions == 1);
        CHECK(shows("Editor session AI operations 2/3"));
        fixture.Activate("###cloud_use_local");
        fixture.Enter("##Model", "editor-viewport-discovery");
        fixture.Enter("##Prompt", "Explain this viewport");
        CHECK(shows("camera.position = [4, 5, 6]"));
        CHECK(shows("Selected object ID 42"));
        CHECK(shows("Editor session AI operations 2/3"));
        CHECK_FALSE(shows(received));
        fixture.Activate("###context_approve");
        REQUIRE(Await([&] {
            return shows(received);
        }));
        CHECK(shows("Editor session AI operations 3/3"));
    }

    constexpr std::string_view XrEditConsentSceneAttachment = "Editor context evidence (selection)\n"
                                                              "Origin: scene selection\n"
                                                              "Revision: scene:5:0:0\n"
                                                              "Offset: 0\n"
                                                              "Partial: no\n\n"
                                                              "Edit Scene identity: {\"epoch\":5,\"revision\":0}\n";

    TEST_CASE("XR Edit planning requires separate local inference and viewport decisions", "[.][chat-http]") {
        const auto *modelEndpoint = std::getenv("HORO_MODEL_TEST_ENDPOINT");
        REQUIRE(modelEndpoint);
        enum class Scenario {
            Camera,
            StaleCamera,
            RateLimited
        };
        const auto scenario = GENERATE(Scenario::Camera, Scenario::StaleCamera, Scenario::RateLimited);
        const bool currentCameraEvidence = scenario == Scenario::Camera;
        const bool limited = scenario == Scenario::RateLimited;
        CancellationSource xrLifetime, documentLifetime, endpointLifetime;
        const XR::XRSessionId xrSession{{XR::XRRuntimeGeneration::Create(1).Value(), {0, 1}}, {0, 1}};
        const EditorImmersiveEditSource xr{xrSession, {xrSession, {0, 1}}, XR::XRCapabilityRevision::Create(1).Value(), xrLifetime.Token()};
        bool nativeEditAvailable{};
        bool targetRevisionCurrent = true;
        bool refuseStage{};
        AgentSceneCountSnapshot currentScene{5, 0, 3};
        std::size_t stageAttempts{};
        std::size_t stages{};
        std::size_t cameraImpactReads{};
        std::function<bool()> canApply;
        std::optional<std::uint64_t> pendingReview;
        const auto readCameraImpact = [&](const InspectionSceneRevision revision, const std::span<const AgentViewportTransform> transforms,
                                          const std::span<const AgentSceneObjectRemoval> removals) {
            ++cameraImpactReads;
            CHECK((revision == InspectionSceneRevision{5, 0}));
            REQUIRE(transforms.size() == 1);
            CHECK(transforms.front().object == 42);
            REQUIRE(removals.size() == 1);
            CHECK(removals.front().object == 43);
            return currentCameraEvidence ? Result<bool>::Success(true)
                                         : Result<bool>::Failure(MakeError(Mcp::McpErrors::OperationUnavailable));
        };
        const auto proposeEdits = [&](const InspectionSceneRevision scene, const std::span<const AgentViewportTransform> transforms,
                                      const std::span<const AgentSceneObjectRename> renames,
                                      const std::span<const AgentSceneLightUpdate> lights,
                                      const std::span<const AgentSceneObjectRemoval> removals,
                                      const std::span<const AgentSceneObjectCreation> creations, std::function<bool()> authorized) {
            CHECK((scene == InspectionSceneRevision{5, 0}));
            REQUIRE(transforms.size() == 1);
            CHECK(transforms.front().object == 42);
            CHECK((transforms.front().translation == std::array{1.25F, -2.5F, 3.75F}));
            CHECK((transforms.front().rotation == std::array{0.0F, 0.6F, 0.0F, 0.8F}));
            CHECK((transforms.front().scale == std::array{0.5F, 2.0F, 1.5F}));
            REQUIRE(renames.size() == 1);
            CHECK(renames.front().object == 42);
            CHECK(renames.front().name == "Reviewed");
            REQUIRE(lights.size() == 1);
            CHECK(lights.front().object == 44);
            CHECK_FALSE(lights.front().enabled);
            REQUIRE(removals.size() == 1);
            CHECK(removals.front().object == 43);
            REQUIRE(creations.size() == 1);
            CHECK(creations.front().name == "Marker");
            CHECK(creations.front().primitive == "primitive.mesh.sphere");
            CHECK(creations.front().transform.translation == Math::Vec3{4, -5, 6});
            CHECK(creations.front().transform.rotation == Math::Quaternion{0.8F, 0, 0, 0.6F});
            CHECK(creations.front().transform.scale == Math::Vec3{1.5F, 0.5F, 2.0F});
            CHECK(authorized());
            ++stageAttempts;
            if (refuseStage)
                return Result<std::uint64_t>::Failure(MakeError(SceneTransactionError(SceneTransactionFailure::Unauthorized)));
            canApply = std::move(authorized);
            ++stages;
            pendingReview = 55;
            return Result<std::uint64_t>::Success(*pendingReview);
        };
        const auto inspectTargets = [&](const InspectionSceneRevision scene, const std::span<const std::uint64_t> objects) {
            CHECK((scene == InspectionSceneRevision{5, 0}));
            CHECK(std::ranges::equal(objects, std::array<std::uint64_t, 3>{42, 44, 43}));
            return targetRevisionCurrent ? Result<void>::Success() : Result<void>::Failure(MakeError(Mcp::McpErrors::OperationUnavailable));
        };
        const auto isReviewPending = [&](const std::uint64_t id) {
            return Result<bool>::Success(pendingReview == id);
        };
        const auto endpoint =
            std::make_shared<const EditorInspectionCommandEndpoint>(EditorInspectionCommandEndpoint{.project = "layout-test",
                                                                                                    .authorizationRevision = 1,
                                                                                                    .owner = std::this_thread::get_id(),
                                                                                                    .proposeEdits = proposeEdits,
                                                                                                    .inspectEditTargets = inspectTargets,
                                                                                                    .inspectCameraImpact = readCameraImpact,
                                                                                                    .isSceneReviewPending = isReviewPending,
                                                                                                    .lifetime = endpointLifetime.Token()});
        auto policy = std::make_shared<Mcp::McpAuthorization>(std::make_shared<Mcp::Test::Entropy>());
        REQUIRE(policy->SetTrust("layout-test", 1, true).HasValue());
        auto session =
            EditorCommandMcpSession::Create({.inspection = endpoint},
                                            {"editor-command-panel", "layout-test", 1, {std::string{EditorSceneProposalGrant}}}, policy);
        REQUIRE(session.HasValue());
        LocalAgentFixture fixture{"en-US", [&](PanelContext &context) {
            context.sceneObjectCount = [&] {
                return currentScene;
            };
            context.captureSceneSelection = [&](const AgentSceneSelectionPurpose purpose) {
                CHECK(purpose == AgentSceneSelectionPurpose::ImmersiveEdit);
                return std::optional{AgentSceneSelectionSnapshot{.documentEpoch = currentScene.documentEpoch,
                                                                 .documentRevision = currentScene.documentRevision,
                                                                 .objects = {42},
                                                                 .objectCount = 1,
                                                                 .lifetime = documentLifetime.Token()}};
            };
        }, {}, {.limits = {.session = limited ? 2U : 1U}, .policy = EditorModelProviderPolicy::LocalOnly}, true, {}, {.readSource = [&] {
            return nativeEditAvailable ? std::optional{xr} : std::nullopt;
        }, .planningSession = [&] {
            return session.Value().get();
        }}};
        fixture.Draw(420);
        fixture.OpenModel();
        fixture.Enter("##Endpoint", modelEndpoint);
        if (limited) {
            nativeEditAvailable = true;
            fixture.Enter("##Model", "limited-with-delay");
            fixture.Enter("##Prompt", "Review the selected object");
            fixture.Activate("###xr_edit_plan_offer");
            fixture.Activate("###xr_edit_plan_send");
            constexpr auto warning = "The local provider limited requests.";
            REQUIRE(Await([&] {
                return fixture.DrawnText().find(warning) != std::string::npos;
            }));
            fixture.Activate("###xr_edit_plan_dismiss");
            const auto retryEndpoint = std::string{modelEndpoint} + "/";
            fixture.Enter("##Endpoint", retryEndpoint.c_str());
            fixture.Activate("###xr_edit_plan_offer");
            fixture.Activate("###xr_edit_plan_send");
            const auto delayed = fixture.DrawnText();
            CHECK(delayed.find(warning) != std::string::npos);
            CHECK(delayed.find("Exact Scene context sent") != std::string::npos);
            CHECK(delayed.find("Editor session AI operations 1/2") != std::string::npos);
            CHECK(delayed.find("Planning the Scene proposal") == std::string::npos);
            CHECK(delayed.find("Open viewport review") == std::string::npos);
            CHECK(stageAttempts == 0);
            CHECK_FALSE(pendingReview);
            fixture.Activate("###xr_edit_plan_deny");
            CHECK(fixture.DrawnText().find("Exact Scene context sent") == std::string::npos);
            return;
        }
        fixture.Enter("##Model", "editor-xr-edit-plan");
        fixture.Enter("##Prompt", "Rename the selected object for review");
        CHECK(fixture.DrawnText().find("Review XR Edit plan request") == std::string::npos);
        nativeEditAvailable = true;
        fixture.Draw(420);
        fixture.Activate("###xr_edit_plan_offer");
        const auto consent = fixture.DrawnText();
        CHECK(consent.find("Local model service address") != std::string::npos);
        CHECK(consent.find(modelEndpoint, consent.find("Local model service address")) != std::string::npos);
        CHECK(consent.find("Proposal tool sent") != std::string::npos);
        CHECK(consent.find("Tool description sent to the model") != std::string::npos);
        CHECK(consent.find("Preview authored object creation, removal, names, local transforms") != std::string::npos);
        CHECK(consent.find("Show tool input schema (JSON)") != std::string::npos);
        CHECK(consent.find(R"("additionalProperties":false)") == std::string::npos);
        fixture.Activate("###xr_edit_plan_show_schema");
        const auto expanded = fixture.DrawnText();
        CHECK(expanded.find(R"("additionalProperties":false)") != std::string::npos);
        CHECK(expanded.find(R"("rotationXYZW")") != std::string::npos);
        CHECK(expanded.find("Editor session AI operations 0/1") != std::string::npos);
        CHECK(stages == 0);
        fixture.Activate("###xr_edit_plan_hide_schema");
        CHECK(fixture.DrawnText().find(R"("additionalProperties":false)") == std::string::npos);
        CHECK(consent.find("Scene opening 5 · revision 0") != std::string::npos);
        CHECK(consent.find("Selected object IDs") != std::string::npos);
        CHECK(consent.find("Exact Scene context sent") != std::string::npos);
        CHECK(consent.find("scene.propose_edits") != std::string::npos);
        CHECK(consent.find(R"({"epoch":5,"revision":0})") != std::string::npos);
        CHECK(consent.find("Selected object ID 42") != std::string::npos);
        CHECK(consent.find("Rename the selected object for review") != std::string::npos);
        const auto attachmentBytes = XrEditConsentSceneAttachment.size() + std::string_view{"Selected object ID 42\n"}.size();
        CHECK(consent.find(std::format("Scene attachment size in UTF-8 bytes {}", attachmentBytes)) != std::string::npos);
        CHECK(consent.find("Maximum model rounds 1 · Maximum proposal inspections 1") != std::string::npos);
        CHECK(consent.find("Maximum output tokens 1024") != std::string::npos);
        CHECK(consent.find("Editor session AI operations 0/1") != std::string::npos);
        CHECK(consent.find("Planning the Scene proposal") == std::string::npos);
        CHECK(stages == 0);

        fixture.Activate("###xr_edit_plan_deny");
        const auto declined = fixture.DrawnText();
        CHECK(declined.find("Approve and request plan") == std::string::npos);
        CHECK(declined.find("Planning the Scene proposal") == std::string::npos);
        CHECK(stages == 0);

        constexpr std::array invalidDestinations{
            std::pair{"http://example-name:example-userinfo@localhost:11434/review", "example-userinfo"},
            std::pair{"http://localhost:11434/review?example-query", "example-query"},
            std::pair{"http://localhost:11434/review#example-fragment", "example-fragment"},
        };
        for (const auto &[address, undisclosed] : invalidDestinations) {
            fixture.Enter("##Endpoint", address);
            fixture.Activate("###xr_edit_plan_offer");
            const auto review = fixture.DrawnText();
            const auto cardStart = review.find("The editor sends the listed Scene context");
            REQUIRE(cardStart != std::string::npos);
            const auto cardEnd = review.find("Approve and request plan", cardStart);
            REQUIRE(cardEnd != std::string::npos);
            const auto card = std::string_view{review}.substr(cardStart, cardEnd - cardStart);
            CHECK(card.find(undisclosed) == std::string_view::npos);
            CHECK(card.find("Cannot show the local model address") != std::string_view::npos);
            CHECK(card.find("editor-xr-edit-plan") != std::string_view::npos);
            CHECK(card.find("Selected object ID 42") != std::string_view::npos);
            CHECK(review.find("Planning the Scene proposal") == std::string::npos);
            fixture.Activate("###xr_edit_plan_send");
            const auto blocked = fixture.DrawnText();
            CHECK(blocked.find("Cannot show the local model address") != std::string::npos);
            CHECK(blocked.find("Editor session AI operations 0/1") != std::string::npos);
            fixture.Activate("###xr_edit_plan_deny");
            CHECK(fixture.DrawnText().find("Editor session AI operations 0/1") != std::string::npos);
            CHECK(stageAttempts == 0);
            CHECK_FALSE(pendingReview);
        }
        fixture.Enter("##Endpoint", modelEndpoint);
        fixture.Activate("###xr_edit_plan_offer");
        fixture.Activate("###xr_edit_plan_send");
        const auto pending = fixture.DrawnText();
        CHECK(pending.find("Planning the Scene proposal") != std::string::npos);
        CHECK(pending.find("Elapsed since request") != std::string::npos);
        CHECK(pending.find("Cancel XR Edit plan and preview") != std::string::npos);
        CHECK(pending.find("Viewport preview preparation") == std::string::npos);
        const auto ready = Await([&] {
            return fixture.DrawnText().find("Open viewport review") != std::string::npos;
        });
        INFO(fixture.DrawnText());
        REQUIRE(ready);
        const auto impact = fixture.DrawnText();
        CHECK(impact.find("Model inference") != std::string::npos);
        CHECK(impact.find("Proposal tool inspection") != std::string::npos);
        CHECK(impact.find("Elapsed since request") == std::string::npos);
        CHECK(impact.find("Viewport preview preparation") == std::string::npos);
        CHECK(impact.find("Change transform of object #42") != std::string::npos);
        CHECK(impact.find("Rename object #42 to Reviewed") != std::string::npos);
        CHECK(impact.find("Disable light on object #44") != std::string::npos);
        CHECK(impact.find("Remove object #43") != std::string::npos);
        CHECK(impact.find("Create object Marker") != std::string::npos);
        constexpr std::array operands{"Proposed local position (m) (1.25, -2.5, 3.75)",
                                      "Proposed local rotation (quaternion XYZW) (0, 0.6, 0, 0.8)",
                                      "Proposed local scale (factors) (0.5, 2, 1.5)",
                                      "Proposed local position (m) (4, -5, 6)",
                                      "Proposed local rotation (quaternion XYZW) (0.8, 0, 0, 0.6)",
                                      "Proposed local scale (factors) (1.5, 0.5, 2)",
                                      "Proposed mesh Sphere"};
        for (const auto *row : operands) {
            CAPTURE(row);
            CHECK(impact.find(row) != std::string::npos);
        }
        CHECK(impact.find("can change world-space placement") != std::string::npos);
        CHECK((impact.find("can change a Scene camera's world transform") != std::string::npos) == currentCameraEvidence);
        CHECK(impact.find("Model summary") != std::string::npos);
        CHECK(impact.find("Rename the object in a Scene preview.") != std::string::npos);
        CHECK(cameraImpactReads == 1);
        CHECK(stages == 0);

        SECTION("staging tracks the exact owner review while retaining separate approval") {
            fixture.Activate("###xr_edit_plan_stage");
            REQUIRE(stages == 1);
            REQUIRE(canApply);
            CHECK(canApply());
            const auto open = fixture.DrawnText();
            CHECK(open.find("Open viewport review") == std::string::npos);
            CHECK(open.find("Viewport review opened") != std::string::npos);
            CHECK(open.find("Viewport preview preparation") != std::string::npos);
            for (const auto *row : operands)
                CHECK(open.find(row) == std::string::npos);
            SECTION("retiring the native source revokes approval") {
                xrLifetime.RequestCancellation();
                pendingReview.reset();
                CHECK_FALSE(canApply());
                CHECK(fixture.DrawnText().find("The selected context changed or expired.") != std::string::npos);
            }
            SECTION("viewport Discard clears the panel while the Scene and XR scope remain current") {
                pendingReview.reset();
                const auto closed = fixture.DrawnText();
                CHECK(closed.find("Viewport review opened") == std::string::npos);
                CHECK(closed.find("Viewport preview preparation") == std::string::npos);
                CHECK(closed.find("The selected context changed or expired.") == std::string::npos);
                CHECK(closed.find("Review XR Edit plan request") != std::string::npos);
                CHECK_FALSE(canApply());
                CHECK_FALSE(xrLifetime.Token().IsCancellationRequested());
                CHECK_FALSE(documentLifetime.Token().IsCancellationRequested());
                fixture.Enter("##Prompt", "New request after discarding");
                fixture.Activate("###xr_edit_plan_offer");
                const auto reviewed = fixture.DrawnText();
                CHECK(reviewed.find("AI provider operation limit for this editor session") != std::string::npos);
                CHECK(reviewed.find("Exact Scene context sent") != std::string::npos);
                fixture.Activate("###xr_edit_plan_send");
                const auto exhausted = fixture.DrawnText();
                CHECK(exhausted.find("AI provider operation limit for this editor session") != std::string::npos);
                CHECK(exhausted.find("Exact Scene context sent") != std::string::npos);
                CHECK(exhausted.find("Planning the Scene proposal") == std::string::npos);
                CHECK(exhausted.find("Editor session AI operations 1/1") != std::string::npos);
                CHECK(stages == 1);
                fixture.Activate("###xr_edit_plan_deny");
                CHECK(fixture.DrawnText().find("Exact Scene context sent") == std::string::npos);
            }
            SECTION("a staged review does not second-guess the transaction owner's revision advance") {
                currentScene.documentRevision = 1;
                documentLifetime.RequestCancellation();
                pendingReview.reset();
                CHECK_FALSE(canApply());
                const auto closed = fixture.DrawnText();
                CHECK(closed.find("Viewport review opened") == std::string::npos);
                CHECK(closed.find("The XR plan was based on Scene revision") == std::string::npos);
            }
        }
        SECTION("closing the MCP session withdraws the plan before any staging") {
            REQUIRE(session.Value()->Close().HasValue());
            ++currentScene.documentRevision;
            documentLifetime.RequestCancellation();
            const auto closed = fixture.DrawnText();
            CHECK(closed.find("Open viewport review") == std::string::npos);
            CHECK(closed.find("The selected context changed or expired.") != std::string::npos);
            CHECK(closed.find("The XR plan was based on Scene revision") == std::string::npos);
            CHECK(stages == 0);
        }
        SECTION("a newer revision in the same authored opening is a reviewable conflict") {
            currentScene.documentRevision = 3;
            documentLifetime.RequestCancellation();
            const auto conflict = fixture.DrawnText();
            CHECK(conflict.find("The XR plan was based on Scene revision 0. The current revision is 3.") != std::string::npos);
            CHECK(conflict.find("Open viewport review") == std::string::npos);
            CHECK(conflict.find("Remove object #43") == std::string::npos);
            CHECK(stages == 0);
            documentLifetime = CancellationSource{};
            fixture.Activate("###xr_edit_plan_offer");
            const auto retry = fixture.DrawnText();
            CHECK(retry.find("Scene opening 5 · revision 3") != std::string::npos);
            CHECK(retry.find("Approve and request plan") != std::string::npos);
            CHECK(retry.find("The XR plan was based on Scene revision") == std::string::npos);
            CHECK(stages == 0);
        }
        SECTION("replacing the document does not disclose its revision as a conflict") {
            currentScene = {6, 3, 3};
            documentLifetime.RequestCancellation();
            const auto replaced = fixture.DrawnText();
            CHECK(replaced.find("The selected context changed or expired.") != std::string::npos);
            CHECK(replaced.find("The XR plan was based on Scene revision") == std::string::npos);
            CHECK(replaced.find("Open viewport review") == std::string::npos);
            CHECK(stages == 0);
        }
        SECTION("losing the target revision withdraws the cached impact and staging action") {
            refuseStage = true;
            fixture.Activate("###xr_edit_plan_stage");
            REQUIRE(stageAttempts == 1);
            CHECK_FALSE(canApply);
            CHECK_FALSE(pendingReview);
            const auto failedAttempt = fixture.DrawnText();
            CHECK(failedAttempt.find("Viewport preview preparation") != std::string::npos);
            CHECK(failedAttempt.find("Open viewport review") != std::string::npos);
            CHECK(failedAttempt.find("Viewport review opened") == std::string::npos);
            CHECK(failedAttempt.find("Remove object #43") != std::string::npos);
            CHECK(stageAttempts == 1);

            targetRevisionCurrent = false;
            const auto withdrawn = fixture.DrawnText();
            CHECK(withdrawn.find("Open viewport review") == std::string::npos);
            CHECK(withdrawn.find("Remove object #43") == std::string::npos);
            CHECK(withdrawn.find("can change a Scene camera's world transform") == std::string::npos);
            CHECK(withdrawn.find("Model inference") == std::string::npos);
            CHECK(withdrawn.find("Viewport preview preparation") == std::string::npos);
            for (const auto *row : operands)
                CHECK(withdrawn.find(row) == std::string::npos);
            CHECK(stageAttempts == 1);
            CHECK(stages == 0);
        }
    }

    TEST_CASE("XR Edit discloses an empty-selection creation request in a narrow Turkish Agent panel", "[.][chat-http]") {
        const auto *modelEndpoint = std::getenv("HORO_MODEL_TEST_ENDPOINT");
        REQUIRE(modelEndpoint);
        CancellationSource xrLifetime, documentLifetime, endpointLifetime;
        const XR::XRSessionId xrSession{{XR::XRRuntimeGeneration::Create(1).Value(), {0, 1}}, {0, 1}};
        const EditorImmersiveEditSource xr{xrSession, {xrSession, {0, 1}}, XR::XRCapabilityRevision::Create(1).Value(), xrLifetime.Token()};
        std::size_t stages{};
        bool pending{};
        const auto proposeEdits = [&](const InspectionSceneRevision scene, const auto transforms, const auto renames, const auto lights,
                                      const auto removals, const std::span<const AgentSceneObjectCreation> creations,
                                      const std::function<bool()> &authorized) {
            CHECK((scene == InspectionSceneRevision{5, 0}));
            CHECK(transforms.empty());
            CHECK(renames.empty());
            CHECK(lights.empty());
            CHECK(removals.empty());
            REQUIRE(creations.size() == 1);
            CHECK(creations.front().name == "Marker");
            CHECK(authorized());
            ++stages;
            pending = true;
            return Result<std::uint64_t>::Success(55);
        };
        const auto endpoint = std::make_shared<const EditorInspectionCommandEndpoint>(
            EditorInspectionCommandEndpoint{.project = "layout-test",
                                            .authorizationRevision = 1,
                                            .owner = std::this_thread::get_id(),
                                            .proposeEdits = proposeEdits,
                                            .inspectEditTargets =
                                                [](const InspectionSceneRevision scene, const std::span<const std::uint64_t> objects) {
            CHECK((scene == InspectionSceneRevision{5, 0}));
            CHECK(objects.empty());
            return Result<void>::Success();
        },
                                            .isSceneReviewPending =
                                                [&](const std::uint64_t review) {
            return Result<bool>::Success(pending && review == 55);
        },
                                            .lifetime = endpointLifetime.Token()});
        auto policy = std::make_shared<Mcp::McpAuthorization>(std::make_shared<Mcp::Test::Entropy>());
        REQUIRE(policy->SetTrust("layout-test", 1, true).HasValue());
        auto session =
            EditorCommandMcpSession::Create({.inspection = endpoint},
                                            {"editor-command-panel", "layout-test", 1, {std::string{EditorSceneProposalGrant}}}, policy);
        REQUIRE(session.HasValue());
        LocalAgentFixture fixture{"tr-TR", [&](PanelContext &context) {
            context.captureSceneSelection = [&](const AgentSceneSelectionPurpose purpose) {
                CHECK(purpose == AgentSceneSelectionPurpose::ImmersiveEdit);
                return std::optional{AgentSceneSelectionSnapshot{.documentEpoch = 5, .lifetime = documentLifetime.Token()}};
            };
        }, {}, {.policy = EditorModelProviderPolicy::LocalOnly}, true, {}, {.readSource = [&] {
            return std::optional{xr};
        }, .planningSession = [&] {
            return session.Value().get();
        }}};
        constexpr float width = 185.0F;
        fixture.Draw(420);
        fixture.OpenModel();
        fixture.Enter("##Endpoint", modelEndpoint);
        fixture.Enter("##Model", "editor-xr-edit-plan-create-only");
        fixture.Enter("##Prompt", "Create a Marker at the origin");
        Theme::ApplyUiScale(100, 1.0F, 2.0F);
        const auto checkWrapped = [&](const std::string &text, const char *key) {
            INFO(key);
            const auto &label = fixture.gui.localization.Get("editor", key);
            const auto button = FindLoggedButton(text, label);
            CHECK_FALSE(button.empty());
            CHECK(button.find('\n') != std::string_view::npos);
        };
        const auto prepareNarrowLayout = [&] {
            fixture.Draw(width);
            fixture.Draw(width);
            return fixture.DrawnText(width);
        };
        const auto activateFollowingAction = [&](const char *previous, const char *action) {
            CAPTURE(previous, action);
            auto *chat = fixture.ChatWindow();
            REQUIRE(chat);
            REQUIRE(chat->ScrollbarY);
            ImGui::ClearActiveID();
            ImGui::FocusWindow(chat);
            ImGui::SetFocusID(chat->GetID(previous), chat);
            ImGui::SetNavCursorVisible(true);
            fixture.Draw(width);
            const auto press = [&](const ImGuiKey key) {
                ImGui::GetIO().AddKeyEvent(key, true);
                fixture.Draw(width);
                ImGui::GetIO().AddKeyEvent(key, false);
                fixture.Draw(width);
                fixture.Draw(width);
            };
            press(ImGuiKey_Tab);
            const auto *context = ImGui::GetCurrentContext();
            REQUIRE(context->NavWindow == chat);
            REQUIRE(context->NavId == chat->GetID(action));
            const auto focused = ImGui::WindowRectRelToAbs(chat, chat->NavRectRel[ImGuiNavLayer_Main]);
            CHECK(focused.GetHeight() > 0.0F);
            CHECK(focused.Min.y >= chat->InnerClipRect.Min.y - 1.0F);
            CHECK(focused.Max.y <= chat->InnerClipRect.Max.y + 1.0F);
            press(ImGuiKey_Enter);
        };
        checkWrapped(prepareNarrowLayout(), "workspace.local_agent.xr_edit_plan_offer");
        fixture.Activate("###xr_edit_plan_offer");
        const auto consent = prepareNarrowLayout();
        checkWrapped(consent, "workspace.local_agent.xr_edit_plan_send");
        constexpr std::array<std::string_view, 7> disclosure{"Yerel model hizmeti adresi",
                                                             "editor-xr-edit-plan-create-only",
                                                             "Gönderilecek öneri aracı",
                                                             "Sahne açılışı 5 · revizyon 0",
                                                             "Seçim boş.",
                                                             "Gönderilecek Sahne bağlamının",
                                                             R"({"epoch":5,"revision":0})"};
        std::size_t cursor{};
        for (const auto label : disclosure) {
            INFO(label);
            cursor = consent.find(label, cursor);
            REQUIRE(cursor != std::string::npos);
            cursor += label.size();
        }
        CHECK(consent.find("Selected object ID") == std::string::npos);
        auto compactConsent = consent;
        std::erase_if(compactConsent, [](const char byte) {
            return byte == ' ' || byte == '\n' || byte == '\r';
        });
        CHECK(compactConsent.find(std::format("Sahneekiboyutu(UTF-8bayt){}", XrEditConsentSceneAttachment.size())) != std::string::npos);
        CHECK(compactConsent.find("Modelturuüstsınırı1·Öneriincelemesiüstsınırı1") != std::string::npos);
        CHECK(stages == 0);
        activateFollowingAction("###xr_edit_plan_deny", "###xr_edit_plan_show_schema");
        CHECK_FALSE(FindLoggedButton(prepareNarrowLayout(), "Araç girdi şemasını gizle").empty());
        CHECK(stages == 0);
        activateFollowingAction("###xr_edit_plan_hide_schema", "###xr_edit_plan_send");
        REQUIRE(Await([&] {
            return fixture.DrawnText(width).find("Marker adlı nesneyi oluştur") != std::string::npos;
        }));
        const auto impact = prepareNarrowLayout();
        checkWrapped(impact, "workspace.local_agent.xr_edit_plan_dismiss");
        checkWrapped(impact, "workspace.local_agent.xr_edit_plan_stage");
        CHECK(impact.find("Önerilen yerel konum (m) (0, 0, 0)") != std::string::npos);
        CHECK(impact.find("Önerilen yerel dönüş (kuaterniyon XYZW) (0, 0, 0, 1)") != std::string::npos);
        CHECK(impact.find("Önerilen yerel ölçek (çarpanlar) (1, 1, 1)") != std::string::npos);
        CHECK(impact.find("Önerilen boş nesne") != std::string::npos);
        CHECK(stages == 0);
        activateFollowingAction("###xr_edit_plan_dismiss", "###xr_edit_plan_stage");
        CHECK(stages == 1);
    }

    TEST_CASE("An explicitly allowed scene query runs once against the disclosed count", "[.][chat-http]") {
        const auto *endpoint = std::getenv("HORO_MODEL_TEST_ENDPOINT");
        REQUIRE(endpoint);
        std::optional<WorkspaceMcpAuditReference> receipt;
#if HORO_ENABLE_TELEMETRY
        SceneChatAuditLog audit{};
#endif
        LocalAgentFixture fixture{"en-US", [&](PanelContext &context) {
            context.sceneObjectCount = [] {
                return AgentSceneCountSnapshot{1, 1, 3};
            };
            context.requestMcpAudit = [&](const WorkspaceMcpAuditReference &reference, EditorWorkspaceViewCommandData &) {
                receipt = reference;
            };
        }, {}, {.limits = {.session = 2}}};
        fixture.Draw(420);
        fixture.OpenModel();
        fixture.Enter("##Endpoint", endpoint);
        fixture.Enter("##Model", "editor-approved-tool");
        fixture.Enter("##Prompt", "Count the objects");
        fixture.ToggleTools();
        fixture.Activate("###section_scene");
        fixture.Activate("###scene_query_review");
        CHECK(fixture.DrawnText().find("Stop") == std::string::npos);
        fixture.Activate("###ask_with_scene_count");
        REQUIRE(Await([&] {
            const auto text = fixture.DrawnText();
            return text.find("Three objects") != std::string::npos && text.find("Scene object count query completed.") != std::string::npos;
        }));
        fixture.Activate("###scene_query_audit");
        REQUIRE(receipt);
        CHECK(receipt->session.principal > 0);
        CHECK(receipt->operation > 0);
#if HORO_ENABLE_TELEMETRY
        REQUIRE(Log::Logger::Flush());
        CHECK(audit.ContainsCompletion(*receipt));
#endif

        const auto original = *receipt;
        receipt.reset();
        fixture.Activate("###discover");
        REQUIRE(Await([&] {
            const auto text = fixture.DrawnText();
            return text.find("Editor session AI operations 2/2") != std::string::npos &&
                   text.find("Waiting for the local model service") == std::string::npos;
        }));
        const auto refreshed = fixture.DrawnText();
        CHECK(refreshed.find("Three objects") != std::string::npos);
        CHECK(refreshed.find("Scene object count query completed.") != std::string::npos);
        fixture.Activate("###scene_query_audit");
        REQUIRE(receipt);
        CHECK(*receipt == original);

        receipt.reset();
        fixture.Enter("##Endpoint", "/other");
        const auto changed = fixture.DrawnText();
        CHECK(changed.find("Three objects") == std::string::npos);
        CHECK(changed.find("Scene object count query completed.") == std::string::npos);
        CHECK(changed.find("View MCP audit record") == std::string::npos);
        fixture.Activate("###scene_query_audit");
        CHECK_FALSE(receipt);
    }

    TEST_CASE("A throttled scene tool probe blocks provider retries without charging quota", "[.][chat-http]") {
        const auto *endpoint = std::getenv("HORO_MODEL_TEST_ENDPOINT");
        REQUIRE(endpoint);
        LocalAgentFixture fixture{"en-US", [](PanelContext &context) {
            context.sceneObjectCount = [] {
                return AgentSceneCountSnapshot{1, 1, 3};
            };
        }, {}, {.limits = {.session = 2}}};
        const auto shows = [&](std::string_view message) {
            return fixture.DrawnText().find(message) != std::string::npos;
        };
        fixture.Draw(420);
        fixture.OpenModel();
        fixture.Enter("##Endpoint", endpoint);
        fixture.Enter("##Model", "editor-throttled-tool-probe");
        fixture.Enter("##Prompt", "Count the objects");
        fixture.ToggleTools();
        fixture.Activate("###section_scene");
        fixture.Activate("###scene_query_review");
        fixture.Activate("###ask_with_scene_count");
        REQUIRE(Await([&] {
            return shows("The local provider limited requests.");
        }));
        CHECK(shows("Editor session AI operations 1/2"));
        fixture.Activate("###discover");
        CHECK(shows("The local provider limited requests."));
        CHECK(shows("Editor session AI operations 1/2"));

        const auto sameEndpoint = std::string{endpoint} + "/";
        fixture.Enter("##Endpoint", sameEndpoint.c_str());
        fixture.Activate("###scene_query_review");
        REQUIRE(shows("Current scene objects 3"));
        CHECK(shows("The local provider limited requests."));
        fixture.Activate("###ask_with_scene_count");
        CHECK(shows("Current scene objects 3"));
        CHECK(shows("Editor session AI operations 1/2"));
        CHECK_FALSE(shows("Counting scene objects"));
        fixture.Activate("###scene_query_deny");
        CHECK(shows("Scene object count query was denied."));
        CHECK_FALSE(shows("Current scene objects 3"));
    }

    TEST_CASE("Revoking the scene query stops the admitted turn before the model can run the tool", "[.][chat-http]") {
        const auto *endpoint = std::getenv("HORO_MODEL_TEST_ENDPOINT");
        const auto *gateName = std::getenv("HORO_MODEL_TEST_CHAT_GATE");
        REQUIRE(endpoint);
        REQUIRE(gateName);
        const auto gate = std::filesystem::path{gateName} / "scene-query";
        LocalAgentFixture fixture{"en-US", [](PanelContext &context) {
            context.sceneObjectCount = [] {
                return AgentSceneCountSnapshot{1, 1, 3};
            };
            context.requestMcpAudit = [](const WorkspaceMcpAuditReference &, EditorWorkspaceViewCommandData &) {
                FAIL("Revoked tool was offered as an accepted audit record");
            };
        }};
        fixture.Draw(420);
        fixture.OpenModel();
        fixture.Enter("##Endpoint", endpoint);
        fixture.Enter("##Model", "editor-approved-tool");
        fixture.Enter("##Prompt", "Hold the approved scene query");
        fixture.ToggleTools();
        fixture.Activate("###section_scene");
        fixture.Activate("###scene_query_review");
        fixture.Activate("###ask_with_scene_count");
        REQUIRE(Await([&] {
            return std::filesystem::is_regular_file(gate / "started") &&
                   fixture.DrawnText().find("Revoke scene query permission") != std::string::npos;
        }));
        fixture.Activate("###scene_query_revoke");
        std::ofstream{gate / "release"} << "release";
        REQUIRE(Await([&] {
            return fixture.DrawnText().find("Request stopped.") != std::string::npos;
        }));
        const auto text = fixture.DrawnText();
        CHECK(text.find("Three objects") == std::string::npos);
        CHECK(text.find("View MCP audit record") == std::string::npos);
    }

    TEST_CASE("Stopping a quiet local model stream withdraws its visible draft", "[.][chat-http]") {
        const auto *endpoint = std::getenv("HORO_MODEL_TEST_ENDPOINT");
        REQUIRE(endpoint);
        LocalAgentFixture fixture{"en-US"};
        fixture.Draw(420);
        fixture.OpenModel();
        fixture.Enter("##Endpoint", endpoint);
        fixture.Enter("##Model", "editor-local-idle");
        fixture.Enter("##Prompt", "Wait for the complete reply");
        fixture.Activate("###ask");
        constexpr std::string_view draft = "Pending local draft";
        REQUIRE(Await([&] {
            return fixture.DrawnText().find(draft) != std::string::npos;
        }));

        fixture.Activate("###stop");
        CHECK(fixture.DrawnText().find(draft) == std::string::npos);
        const auto &cancelled = fixture.gui.localization.Get("editor", "workspace.local_agent.cancelled");
        REQUIRE(Await([&] {
            return fixture.DrawnText().find(cancelled) != std::string::npos;
        }));
        CHECK(fixture.DrawnText().find(draft) == std::string::npos);
    }

    TEST_CASE("A real local model reply survives dock hiding and completes while hidden", "[.][chat-http]") {
        const auto *endpoint = std::getenv("HORO_MODEL_TEST_ENDPOINT");
        const auto *gateName = std::getenv("HORO_MODEL_TEST_CHAT_GATE");
        REQUIRE(endpoint);
        REQUIRE(gateName);
        const std::filesystem::path gate{gateName};
        REQUIRE(gate.is_absolute());
        REQUIRE(std::filesystem::is_directory(gate));

        LocalAgentFixture fixture{"en-US"};
        auto &host = fixture.tabHost;
        const auto id = fixture.agent.panel->GetId();
        REQUIRE(host.OpenPanel(id, "workspace.right").Succeeded());
        fixture.Draw(420);
        fixture.OpenModel();
        fixture.Enter("##Endpoint", endpoint);
        fixture.Enter("##Model", "editor-dock-lifecycle");
        fixture.Enter("##Prompt", "Keep this request running");
        fixture.Activate("###ask");
        REQUIRE(Await([&] {
            const auto text = fixture.DrawnText();
            return std::filesystem::is_regular_file(gate / "started") && text.find("First visible line") != std::string::npos;
        }));
        CHECK_FALSE(std::filesystem::exists(gate / "finished"));

        REQUIRE(host.ClosePanel(id).Succeeded());
        fixture.agent.panel->OnPresentationHidden(fixture.command);
        fixture.Draw(420, false);
        CHECK_FALSE(fixture.ChatWindow());
        REQUIRE(host.OpenPanel(id, "workspace.left").Succeeded());
        CHECK(fixture.DrawnText().find("First visible line") != std::string::npos);
        CHECK_FALSE(std::filesystem::exists(gate / "finished"));

        REQUIRE(host.ClosePanel(id).Succeeded());
        fixture.agent.panel->OnPresentationHidden(fixture.command);
        fixture.Draw(420, false);
        {
            std::ofstream release{gate / "release"};
            REQUIRE(release.good());
        }
        REQUIRE(Await([&] {
            fixture.Draw(420, false);
            return std::filesystem::is_regular_file(gate / "finished");
        }));
        CHECK_FALSE(fixture.ChatWindow());
        REQUIRE(host.OpenPanel(id, "workspace.right").Succeeded());
        REQUIRE(Await([&] {
            return fixture.DrawnText().find("Final answer after hiding the dock") != std::string::npos;
        }));
    }

    TEST_CASE("Project reattachment abandons the old HTTP turn and accepts a fresh turn", "[.][chat-http]") {
        const auto *endpoint = std::getenv("HORO_MODEL_TEST_ENDPOINT");
        const auto *gateName = std::getenv("HORO_MODEL_TEST_CHAT_GATE");
        REQUIRE(endpoint);
        REQUIRE(gateName);
        const auto gate = std::filesystem::path{gateName} / "project";
        LocalAgentFixture fixture{"en-US"};
        fixture.Draw(420);
        fixture.OpenModel();
        fixture.Enter("##Endpoint", endpoint);
        fixture.Enter("##Model", "editor-project-lifecycle");
        fixture.Enter("##Prompt", "Reply for retiring workspace");
        fixture.Activate("###ask");
        REQUIRE(Await([&] {
            const auto text = fixture.DrawnText();
            return std::filesystem::is_regular_file(gate / "started") && text.find("Retiring workspace started") != std::string::npos;
        }));
        fixture.panels.DetachAll();
        PanelContext replacement{.dataBus = fixture.gui.editorEvents,
                                 .inputRouter = &fixture.gui.input,
                                 .workspaceInputContext = &fixture.workspace,
                                 .projectIdentity = "replacement"};
        fixture.panels.AttachAll(replacement);
        {
            std::ofstream release{gate / "release"};
            REQUIRE(release.good());
        }
        bool leaked = false;
        REQUIRE(Await([&] {
            const auto text = fixture.DrawnText();
            leaked |= text.find("Retired workspace answer") != std::string::npos;
            return text.find("Stop") == std::string::npos;
        }));
        fixture.Enter("##Prompt", "Reply for replacement workspace");
        fixture.Activate("###ask");
        REQUIRE(Await([&] {
            const auto text = fixture.DrawnText();
            leaked |= text.find("Retired workspace answer") != std::string::npos;
            return text.find("Replacement workspace answer") != std::string::npos;
        }));
        CHECK_FALSE(leaked);
    }

    TEST_CASE("Chat shows reported token usage for the completed reply and clears it for a later failure", "[.][chat-http]") {
        const auto *endpoint = std::getenv("HORO_MODEL_TEST_ENDPOINT");
        REQUIRE(endpoint);
        LocalAgentFixture fixture{"en-US", {}, {}, {.limits = {.session = 2}}};
        fixture.Draw(420);
        fixture.OpenModel();
        fixture.Enter("##Endpoint", endpoint);
        fixture.Enter("##Model", "normal");
        fixture.Enter("##Prompt", "Show usage for this inference");
        fixture.Activate("###ask");
        REQUIRE(Await([&] {
            return fixture.DrawnText().find("Output tokens reported for the final inference 2") != std::string::npos;
        }));
        CHECK(fixture.DrawnText().find("Input tokens reported for the final inference 7") != std::string::npos);

        fixture.OpenModel();
        SECTION("a model list refresh retains the completed reply and its usage") {
            REQUIRE(fixture.DrawnText().find("hello world") != std::string::npos);
            CHECK(fixture.DrawnText().find("Editor session AI operations 1/2") != std::string::npos);
            fixture.Activate("###discover");
            std::string updated;
            REQUIRE(Await([&] {
                updated = fixture.DrawnText();
                return updated.find("Editor session AI operations 2/2") != std::string::npos &&
                       updated.find("Waiting for the local model service") == std::string::npos;
            }));
            CHECK(updated.find("hello world") != std::string::npos);
            CHECK(updated.find("Input tokens reported for the final inference 7") != std::string::npos);
            CHECK(updated.find("Output tokens reported for the final inference 2") != std::string::npos);
        }
        SECTION("a subsequent failed inference clears the old usage") {
            fixture.Enter("##Model", "limited");
            fixture.Enter("##Prompt", "Ask the throttled model");
            fixture.Activate("###ask");
            REQUIRE(Await([&] {
                return fixture.DrawnText().find("The local provider limited requests.") != std::string::npos;
            }));
            CHECK(fixture.DrawnText().find("tokens reported for the final inference") == std::string::npos);
        }
    }

    TEST_CASE("Model and speech dispatch share the provider operation budget", "[editor][agent]") {
        using enum EditorProviderAdmission;
        EditorProviderOperationBudget budget{{.session = 2, .project = 1}};
        unsigned modelStarts{};
        unsigned microphoneStarts{};
        const auto startModel = [&] {
            ++modelStarts;
            return true;
        };
        const auto startSpeech = [&] {
            ++microphoneStarts;
            return true;
        };
        CHECK(budget.TryStart("project-a", [] {
            return false;
        }) == NotStarted);
        CHECK(budget.ProjectOperations("project-a") == 0);
        CHECK(budget.SessionOperations() == 0);
        CHECK(budget.TryStart("project-a", startModel) == Started);
        CHECK(budget.TryStart("project-a", startSpeech) == ProjectExhausted);
        CHECK(microphoneStarts == 0);
        CHECK(budget.TryStart("project-b", startSpeech) == Started);
        CHECK(budget.TryStart("project-c", startModel) == SessionExhausted);
        CHECK(budget.TryStart("project-c", startSpeech) == SessionExhausted);
        CHECK(budget.ProjectOperations("project-b") == 1);
        CHECK(budget.ProjectOperations("project-c") == 0);
        CHECK(budget.SessionOperations() == 2);
        CHECK(modelStarts == 1);
        CHECK(microphoneStarts == 1);
    }

    TEST_CASE("A provider start cannot spend the same quota through a nested dispatch", "[editor][agent][provider-budget]") {
        using enum EditorProviderAdmission;
        EditorProviderOperationBudget budget{{.session = 1, .project = 1}};
        const auto nestedStart = [] {
            FAIL_CHECK("A second provider must not start while the first is being admitted");
            return true;
        };
        CHECK(budget.TryStart("project-a", [&] {
            CHECK(budget.TryStart("project-a", nestedStart) == NotStarted);
            CHECK(budget.TryStart("project-b", nestedStart) == NotStarted);
            return true;
        }) == Started);
        CHECK(budget.SessionOperations() == 1);
        CHECK(budget.ProjectOperations("project-a") == 1);
        CHECK(budget.ProjectOperations("project-b") == 0);
        CHECK(budget.TryStart("project-b", nestedStart) == SessionExhausted);
    }

    TEST_CASE("A failed provider start releases the admission slot without consuming quota", "[editor][agent][provider-budget]") {
        using enum EditorProviderAdmission;
        EditorProviderOperationBudget budget{{.session = 1, .project = 1}};
        CHECK_THROWS_AS(budget.TryStart("project-a",
                                        []() -> bool {
            throw std::runtime_error("fixture start failed");
        }),
                        std::runtime_error);
        CHECK(budget.TryStart("project-a", [] {
            return false;
        }) == NotStarted);
        CHECK(budget.SessionOperations() == 0);
        CHECK(budget.ProjectOperations("project-a") == 0);
        CHECK(budget.TryStart("project-a", [] {
            return true;
        }) == Started);
        CHECK(budget.SessionOperations() == 1);
        CHECK(budget.ProjectOperations("project-a") == 1);
    }

    TEST_CASE("AI provider operation quotas survive project reattachment and include failed requests", "[.][chat-http]") {
        const auto *endpoint = std::getenv("HORO_MODEL_TEST_ENDPOINT");
        REQUIRE(endpoint);
        LocalAgentFixture fixture{"en-US",
                                  {},
                                  {},
                                  {.limits = {.session = 2, .project = 1}, .policy = EditorModelProviderPolicy::LocalOnly}};
        const auto attach = [&](const std::string_view project) {
            fixture.panels.DetachAll();
            PanelContext context{.dataBus = fixture.gui.editorEvents,
                                 .inputRouter = &fixture.gui.input,
                                 .workspaceInputContext = &fixture.workspace,
                                 .projectIdentity = project};
            fixture.panels.AttachAll(context);
            fixture.OpenModel();
        };
        const auto shows = [&](std::string_view message) {
            return fixture.DrawnText().find(message) != std::string::npos;
        };
        fixture.Draw(420);
        fixture.OpenModel();
        fixture.Enter("##Endpoint", endpoint);
        fixture.Enter("##Model", "limited");
        fixture.Enter("##Prompt", "Submit a request that the provider will throttle");
        fixture.Activate("###ask");
        REQUIRE(Await([&] {
            return shows("The local provider limited requests.");
        }));
        fixture.OpenModel();
        CHECK(shows("Project AI operations 1/1"));
        CHECK(shows("Editor session AI operations 1/2"));

        attach("layout-test");
        fixture.Activate("###discover");
        CHECK(shows("The AI provider operation limit for this project has been reached."));
        CHECK(shows("Editor session AI operations 1/2"));

        attach("other-project");
        CHECK(shows("Project AI operations 0/1"));
        fixture.Activate("###discover");
        REQUIRE(Await([&] {
            return shows("Editor session AI operations 2/2") && !shows("Waiting for the local model service");
        }));
        CHECK(shows("Project AI operations 1/1"));

        attach("third-project");
        fixture.Activate("###discover");
        CHECK(shows("The AI provider operation limit for this editor session has been reached."));
        CHECK(shows("Project AI operations 0/1"));
    }

    TEST_CASE("A model retry delay blocks discovery without spending another operation", "[.][chat-http]") {
        const auto *endpoint = std::getenv("HORO_MODEL_TEST_ENDPOINT");
        REQUIRE(endpoint);
        LocalAgentFixture fixture{"en-US", {}, {}, {.limits = {.session = 2}}};
        const auto shows = [&](std::string_view message) {
            return fixture.DrawnText().find(message) != std::string::npos;
        };
        fixture.Draw(420);
        fixture.OpenModel();
        fixture.Enter("##Endpoint", endpoint);
        fixture.Enter("##Model", "limited-with-delay");
        fixture.Enter("##Prompt", "Ask the throttled model");
        fixture.Activate("###ask");
        REQUIRE(Await([&] {
            return shows("The local provider limited requests.");
        }));
        fixture.OpenModel();
        REQUIRE(shows("Editor session AI operations 1/2"));

        const auto sameEndpoint = std::string{endpoint} + "/";
        fixture.Enter("##Endpoint", sameEndpoint.c_str());
        fixture.Activate("###discover");
        CHECK(shows("The local provider limited requests."));
        CHECK(shows("Editor session AI operations 1/2"));

        const auto otherEndpoint = std::string{endpoint} + "/other";
        fixture.Enter("##Endpoint", otherEndpoint.c_str());
        fixture.Activate("###discover");
        REQUIRE(Await([&] {
            return shows("Editor session AI operations 2/2") && !shows("Waiting for the local model service");
        }));
        CHECK_FALSE(shows("The local provider limited requests."));
    }

    TEST_CASE("A completed source reply opens only its exact publication for review", "[.][chat-http]") {
        const auto *endpoint = std::getenv("HORO_MODEL_TEST_ENDPOINT");
        REQUIRE(endpoint);
        TestSupport::SourceProject project;
        project.Put("int value = 1;\n");
        SourceDocumentService owner{project.directory};
        const auto source = owner.Open(project.Identity(), project.directory / "code.cpp").Value();
        SourceEditorSession session;
        std::shared_ptr<const SourceReviewOverlay> queued;
        const bool external = GENERATE(false, true);
        LocalAgentFixture fixture{"en-US", [&](PanelContext &context) {
            context.projectFileRoot = &project.directory;
            context.activeSourceSnapshot = [&](SourceDocumentSnapshot &output) {
                output = source;
                return true;
            };
            context.requestSourceReview = [&](const Proposals::ChangeSet &proposal, const Proposals::WorkspaceEditPlan &plan,
                                              const std::size_t index, EditorWorkspaceViewCommandData &) {
                auto overlay = SourceReviewOverlay::Capture(proposal, plan, index);
                REQUIRE(overlay.HasValue());
                queued = std::make_shared<const SourceReviewOverlay>(std::move(overlay).Value());
                return true;
            };
        }, {}, {.limits = {.session = 2}}};
        fixture.Draw(420);
        fixture.OpenModel();
        fixture.Enter("##Endpoint", endpoint);
        fixture.Enter("##Model", "editor-inline-patch");
        fixture.Enter("##Prompt", "Propose one source edit");
        fixture.ToggleTools();
        fixture.Activate("###section_sources");
        fixture.Activate("###context_offer");
        REQUIRE(fixture.DrawnText().find("int value = 1;") != std::string::npos);
        fixture.Activate("###context_approve");
        if (external)
            project.Put("int value = 9;\n");
        REQUIRE(Await([&] {
            return fixture.DrawnText().find("Review changes in source editor") != std::string::npos;
        }));
        fixture.Draw(350);
        const auto narrow = fixture.DrawnText(350);
        const auto *chat = fixture.ChatWindow();
        REQUIRE(chat);
        CHECK(chat->ContentSizeIdeal.x <= chat->InnerRect.GetWidth());
        const auto reference = narrow.rfind("code.cpp");
        REQUIRE(reference != std::string::npos);
        CHECK(reference > narrow.find("int value = 2;"));
        CHECK(narrow.find("Edit file") != std::string::npos);
        CHECK(narrow.find("bytes") != std::string::npos);
        CHECK(narrow.find("Awaiting review") != std::string::npos);
        CHECK_FALSE(queued);
        CHECK((narrow.find("The original source changed on disk.") != std::string::npos) == external);
        if (external) {
            fixture.Activate("###source_patch_review");
            CHECK_FALSE(queued);
            CHECK(source.IsCurrent());
            std::ifstream disk{project.directory / "code.cpp", std::ios::binary};
            CHECK(std::string(std::istreambuf_iterator<char>{disk}, {}) == "int value = 9;\n");
            return;
        }
        SECTION("an explicit click queues the correct tab and exact hunk") {
            fixture.Activate("###source_patch_review");
            REQUIRE(queued);
            REQUIRE(session.StageReview(queued));
            auto *view = session.Acquire(source.Identity().instance);
            REQUIRE(view);
            view->Publish(source);
            CHECK(view->widget.ReviewStatus() == SourceReviewStatus::Ready);
            CHECK(view->widget.Selection() == SourceWidgetSelection{12, 12});
            fixture.Activate("###source_patch_review");
            REQUIRE(session.StageReview(queued));
            CHECK(session.Acquire(source.Identity().instance) == view);
            CHECK(owner.Snapshot(source.Identity().instance).Value().SharesStateWith(source));
        }
        SECTION("a revised buffer prevents the review from opening") {
            REQUIRE(owner.Edit(source.Identity().instance, {source.Revision(), 12, 1, "9"}).HasValue());
            fixture.Activate("###source_patch_review");
            CHECK_FALSE(queued);
            CHECK(fixture.DrawnText().find("The source changed after this request.") != std::string::npos);
        }
        SECTION("a model list refresh retains Source decisions and their exact review lease") {
            fixture.Activate("###source_patch_accept_file");
            REQUIRE(fixture.DrawnText().find("Accepted") != std::string::npos);
            CHECK(fixture.DrawnText().find("Editor session AI operations 1/2") != std::string::npos);
            fixture.Activate("###discover");
            std::string updated;
            REQUIRE(Await([&] {
                updated = fixture.DrawnText();
                return updated.find("Editor session AI operations 2/2") != std::string::npos &&
                       updated.find("Waiting for the local model service") == std::string::npos;
            }));
            CHECK(updated.find("Accepted") != std::string::npos);
            fixture.Activate("###source_patch_review");
            REQUIRE(queued);
            CHECK(queued->Source().SharesStateWith(source));
            fixture.Activate("###source_patch_undo");
            CHECK(fixture.DrawnText().find("Awaiting review") != std::string::npos);
            CHECK(owner.Snapshot(source.Identity().instance).Value().SharesStateWith(source));
            CHECK(owner.History(source.Identity().instance).Value().undoEntries == 0);
            std::ifstream disk{project.directory / "code.cpp", std::ios::binary};
            REQUIRE(disk.good());
            CHECK(std::string(std::istreambuf_iterator<char>{disk}, {}) == "int value = 1;\n");
        }
    }

    TEST_CASE("Local source review rejects prose and edits outside the offered file", "[editor][agent][source]") {
        TestSupport::SourceProject project;
        project.Put("one\n");
        SourceDocumentService owner{project.directory};
        const auto source = owner.Open(project.Identity(), project.directory / "code.cpp").Value();
        const EditorLocalAgentPatchSource offered{{source}, "example/model:latest", 1};
        const auto patch =
            R"({"version":1,"files":[{"kind":"edit","path":"code.cpp","hunks":[{"offset":0,"before":"one","after":"two"}]}]})";
        REQUIRE(PrepareEditorLocalPatchReview(patch, offered, "workspace", 1).HasValue());
        CHECK_FALSE(IsEditorLocalPatchReply("An example:\n```json\n{}\n```"));
        const auto foreign =
            R"({"version":1,"files":[{"kind":"edit","path":"other.cpp","hunks":[{"offset":0,"before":"one","after":"two"}]}]})";
        CHECK(PrepareEditorLocalPatchReview(foreign, offered, "workspace", 1).HasError());
        const auto remove = R"({"version":1,"files":[{"kind":"delete","path":"code.cpp"}]})";
        const auto removal = PrepareEditorLocalPatchReview(remove, offered, "workspace", 1);
        REQUIRE(removal.HasValue());
        CHECK(removal.Value().files.front().kind == EditorPatchFileKind::Delete);
        CHECK(SourceReviewOverlay::Capture(removal.Value().proposal, *removal.Value().plan, 0).HasValue());
        CHECK(owner.Snapshot(source.Identity().instance).Value().SharesStateWith(source));
        const auto edited = owner.Edit(source.Identity().instance, {source.Revision(), 0, 3, "authored"});
        REQUIRE(edited.HasValue());
        const EditorLocalAgentPatchSource dirty{{edited.Value()}, "example/model:latest", 2};
        const auto dirtyRemoval = PrepareEditorLocalPatchReview(remove, dirty, "workspace", 1);
        REQUIRE(dirtyRemoval.HasValue());
        CHECK(std::get<Proposals::PlanConflict>(dirtyRemoval.Value().plan->entries.front()).reason ==
              Proposals::PlanConflictReason::DirtyDelete);
        CHECK(edited.Value().IsCurrent());
    }

    TEST_CASE("A selected destination does not make an incomplete unified reply reviewable", "[editor][agent][source]") {
        TestSupport::SourceProject project;
        project.Put("base");
        SourceDocumentService owner{project.directory};
        const auto source = owner.Open(project.Identity(), project.directory / "code.cpp").Value();
        const EditorLocalAgentPatchSource offered{{source}, "test", 1};
        const std::array paths{SourceDocumentId::Parse("generated.cpp").Value()};
        NativeDurableFileSystem files;
        const EditorPatchReviewFiles destinations{paths, project.directory, files, {}};
        constexpr auto partial = "```diff\n--- /dev/null\n+++ b/generated.cpp\n```";
        constexpr auto complete = "```diff\n--- /dev/null\n+++ b/generated.cpp\n@@ -0,0 +1 @@\n+new text\n```";
        const auto rejected = PrepareEditorLocalPatchReview(partial, offered, "workspace", 1, &destinations);
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == Proposals::Errors::Malformed.code.Value());
        const auto admitted = PrepareEditorLocalPatchReview(complete, offered, "workspace", 1, &destinations);
        REQUIRE(admitted.HasValue());
        REQUIRE(admitted.Value().plan->entries.size() == 1);
        CHECK(std::get<Proposals::FilePreview>(admitted.Value().plan->entries.front()).after == "new text\n");
        CHECK(source.IsCurrent());
        CHECK_FALSE(std::filesystem::exists(project.directory / "generated.cpp"));
    }

    TEST_CASE("An explicitly selected structural destination is inspected without publishing files", "[editor][agent][source]") {
        using namespace Proposals;
        TestSupport::SourceProject project;
        project.Put("base");
        SourceDocumentService owner{project.directory};
        const auto source = owner.Open(project.Identity(), project.directory / "code.cpp").Value();
        const EditorLocalAgentPatchSource offered{{source}, "example/model:latest", 1};
        NativeDurableFileSystem files;
        const auto path = SourceDocumentId::Parse("src/new.cpp").Value();
        const std::array paths{path};
        const EditorPatchReviewFiles destination{paths, project.directory, files, {}};
        constexpr auto create = R"({"version":1,"files":[{"kind":"create","path":"src/new.cpp","text":"new text"}]})";
        constexpr auto rename = R"({"version":1,"files":[{"kind":"rename","path":"code.cpp","destination":"src/new.cpp","hunks":[]}]})";
        CHECK(PrepareEditorLocalPatchReview(create, offered, "workspace", 1).HasError());
        CHECK(PrepareEditorLocalPatchReview(rename, offered, "workspace", 1).HasError());
        auto expected = std::optional<PlanConflictReason>{};
        SECTION("Missing parent") {
            expected = PlanConflictReason::DestinationParentMissing;
        }
        SECTION("Occupied destination") {
            REQUIRE(std::filesystem::create_directory(project.directory / "src"));
            project.Put("existing", "src/new.cpp");
            expected = PlanConflictReason::DestinationOccupied;
        }
        SECTION("Portable alias collision") {
            REQUIRE(std::filesystem::create_directory(project.directory / "src"));
            project.Put("existing", "src/New.cpp");
            expected = PlanConflictReason::DestinationAlias;
        }
        SECTION("A symbolic link does not contribute a valid parent") {
            REQUIRE(std::filesystem::create_directory(project.directory / "other"));
            std::error_code error;
            std::filesystem::create_directory_symlink(project.directory / "other", project.directory / "src", error);
            if (error)
                SKIP("Directory symlink creation is unavailable to the test process");
            expected = PlanConflictReason::DestinationRedirect;
        }
        SECTION("The exact absent destination has a review and recoverable decisions") {
            REQUIRE(std::filesystem::create_directory(project.directory / "src"));
            auto prepared = PrepareEditorLocalPatchReview(create, offered, "workspace", 1, &destination);
            REQUIRE(prepared.HasValue());
            auto review = std::move(prepared).Value();
            REQUIRE(review.decisions.Decide(*review.plan, {0}, ReviewChoice::Accept).HasValue());
            REQUIRE(SaveEditorPatchCheckpoint(files, project.directory, {review.proposal, review.decisions, review.offeredPaths}, {})
                        .HasValue());
            const std::array sources{source};
            const auto restored = LoadEditorPatchCheckpoint(project.directory, "workspace", sources, {}, &files);
            REQUIRE(restored.HasValue());
            REQUIRE(restored.Value());
            CHECK(restored.Value()->decisions.State().Value() == ReviewState::Accepted);
            CHECK_FALSE(std::filesystem::exists(project.directory / "src/new.cpp"));
            project.Put("appeared", "src/new.cpp");
            CHECK(LoadEditorPatchCheckpoint(project.directory, "workspace", sources, {}, &files).HasError());
            REQUIRE(std::filesystem::remove(project.directory / "src/new.cpp"));
        }
        for (const auto reply : {create, rename}) {
            const auto review = PrepareEditorLocalPatchReview(reply, offered, "workspace", 1, &destination);
            REQUIRE(review.HasValue());
            const auto &entry = review.Value().plan->entries.front();
            if (expected)
                CHECK(std::get<PlanConflict>(entry).reason == *expected);
            else
                CHECK(std::get<FilePreview>(entry).after == (reply == create ? "new text" : "base"));
        }
        CHECK(source.IsCurrent());
        CHECK(source.Text() == "base");
    }

    TEST_CASE("Chat summarizes every admitted operation without retaining patch text", "[editor][agent][source]") {
        using namespace Proposals;
        const auto path = [](std::string_view name) {
            return SourceDocumentId::Parse(name).Value();
        };
        const auto policy = ProjectPolicy::Capture("workspace", 1, {{path("src"), true}}).Value();
        const auto hash = ComputeSha256(std::as_bytes(std::span{"abc", 3}));
        const FileBase edit{path("src/edit.cpp"), 1, 1, 3, false, hash, hash};
        const FileBase remove{path("src/remove.cpp"), 1, 1, 3, false, hash, hash};
        const FileBase rename{path("src/rename.cpp"), 1, 1, 3, false, hash, hash};
        const auto proposal = ChangeSet::Capture(policy, {"review",
                                                          1,
                                                          {"provider", "model", "request"},
                                                          {RenameFile{rename, path("src/target.cpp"), {}}, EditFile{edit, {{1, "b", "BB"}}},
                                                           CreateFile{path("src/create.cpp"), "new\n"}, DeleteFile{remove}}});
        REQUIRE(proposal.HasValue());
        const auto cards = DescribeEditorPatchFiles(proposal.Value());
        REQUIRE(cards.size() == 4);
        CHECK(cards[0].kind == EditorPatchFileKind::Create);
        CHECK(cards[0].addedBytes == 4);
        CHECK(cards[1].kind == EditorPatchFileKind::Edit);
        CHECK(cards[1].hunks == 1);
        CHECK(cards[1].removedBytes == 1);
        CHECK(cards[1].addedBytes == 2);
        CHECK(cards[2].kind == EditorPatchFileKind::Delete);
        CHECK(cards[2].removedBytes == 3);
        CHECK(cards[3].kind == EditorPatchFileKind::Rename);
        CHECK(cards[3].destination == path("src/target.cpp"));
    }

    TEST_CASE("An explicit file selection can plan and route two independent source edits", "[editor][agent][source]") {
        TestSupport::SourceProject project;
        project.Put("one\n", "one.cpp");
        project.Put("two\n", "two.cpp");
        SourceDocumentService owner{project.directory};
        const auto one = owner.Open(project.Identity("one.cpp", 1), project.directory / "one.cpp").Value();
        const auto two = owner.Open(project.Identity("two.cpp", 2), project.directory / "two.cpp").Value();
        CancellationSource lifetime;
        auto prepared = EditorLocalAgentContext::PrepareOpenFiles({two, one}, "workspace", 1, lifetime.Token(), 1);
        REQUIRE(prepared.HasValue());
        auto context = std::move(prepared).Value();
        CHECK(context.Items()[0].provenance.origin == "two.cpp");
        const std::array both{one, two};
        CHECK(context.MatchesOpenSource(both));
        CHECK_FALSE(context.MatchesOpenSource(std::span{&one, 1}));
        REQUIRE(context.Approve());
        const EditorLocalAgentPatchSource offered{context.PatchSources(), "model", 1};
        REQUIRE(offered.sources.size() == 2);
        const auto patch = R"({"version":1,"files":[
            {"kind":"edit","path":"two.cpp","hunks":[{"offset":0,"before":"two","after":"new"}]},
            {"kind":"edit","path":"one.cpp","hunks":[{"offset":0,"before":"one","after":"first"}]}]})";
        const auto review = PrepareEditorLocalPatchReview(patch, offered, "workspace", 1);
        REQUIRE(review.HasValue());
        REQUIRE(review.Value().files.size() == 2);
        CHECK(review.Value().files[0].path == one.Identity().key.source);
        CHECK(review.Value().files[1].path == two.Identity().key.source);
        const auto selected = SourceReviewOverlay::Capture(review.Value().proposal, *review.Value().plan, 1);
        REQUIRE(selected.HasValue());
        CHECK(selected.Value().Source().SharesStateWith(two));
        REQUIRE(owner.Edit(two.Identity().instance, {two.Revision(), 0, 3, "new"}).HasValue());
        CHECK_FALSE(context.IsCurrent());
        CHECK_FALSE(context.MatchesOpenSource(both));
        CHECK(SourceReviewOverlay::Capture(review.Value().proposal, *review.Value().plan, 1).HasError());
        CHECK(SourceReviewOverlay::Capture(review.Value().proposal, *review.Value().plan, 0).HasValue());
    }

    TEST_CASE("A mismatched review cannot replace the last recoverable checkpoint", "[editor][agent][checkpoint]") {
        using namespace Proposals;
        TestSupport::SourceProject project;
        project.Put("one", "file.cpp");
        SourceDocumentService documents{project.directory};
        const auto source = documents.Open(project.Identity("file.cpp", 1), project.directory / "file.cpp").Value();
        const auto prepare = [&](const std::uint64_t turn) {
            return PrepareEditorLocalPatchReview(
                       R"({"version":1,"files":[{"kind":"edit","path":"file.cpp","hunks":[{"offset":0,"before":"one","after":"two"}]}]})",
                       {{source}, "test", turn}, "workspace", 1)
                .Value();
        };
        auto review = prepare(1);
        REQUIRE(review.decisions.Decide(*review.plan, {}, ReviewChoice::Accept).HasValue());
        NativeDurableFileSystem files;
        EditorPatchCheckpoint checkpoint{review.proposal, review.decisions, review.offeredPaths};
        REQUIRE(SaveEditorPatchCheckpoint(files, project.directory, checkpoint, {}).HasValue());
        SECTION("decisions reference another turn with identical edits") {
            checkpoint.decisions = prepare(2).decisions;
        }
        SECTION("the offered paths differ from the captured policy") {
            checkpoint.offeredPaths.push_back(SourceDocumentId::Parse("extra.cpp").Value());
        }
        REQUIRE(SaveEditorPatchCheckpoint(files, project.directory, checkpoint, {}).HasError());
        const auto recovered = LoadEditorPatchCheckpoint(project.directory, "workspace", std::span{&source, 1}, {});
        REQUIRE(recovered.HasValue());
        REQUIRE(recovered.Value());
        CHECK(recovered.Value()->proposal.Digest() == review.proposal.Digest());
        CHECK(recovered.Value()->decisions.State().Value() == ReviewState::Accepted);
        CHECK(source.IsCurrent());
    }

    TEST_CASE("A source review checkpoint restores after reopening exact content and rejects different evidence", "[editor][agent][gui]") {
        using namespace Proposals;
        TestSupport::SourceProject project;
        project.Put("one two\n", "file.cpp");
        const auto path = project.directory / "file.cpp";
        SourceDocumentService first{project.directory};
        const auto identity = project.Identity("file.cpp", 1);
        REQUIRE(first.Open(identity, path).HasValue());
        REQUIRE(first.Edit(identity.instance, {1, 0, 3, "new"}).HasValue());
        auto original = first.Undo(identity.instance, 2).Value().snapshot;
        REQUIRE(original.Revision() == 3);
        auto review = PrepareEditorLocalPatchReview(
                          R"({"version":1,"files":[{"kind":"edit","path":"file.cpp","hunks":[
                            {"offset":0,"before":"one","after":"three"},{"offset":4,"before":"two","after":"four"}
                          ]}]})",
                          {{original}, "test", 1}, "layout-test", 3)
                          .Value();
        NativeDurableFileSystem files;
        const auto stored = project.directory / ".horo/local/agent/source-review";
        REQUIRE_FALSE(LoadEditorPatchCheckpoint(project.directory, "layout-test", {}, {}).Value());
        REQUIRE(review.decisions.Decide(*review.plan, {0, 0}, ReviewChoice::Accept).HasValue());
        REQUIRE(review.decisions.Decide(*review.plan, {0, 1}, ReviewChoice::Reject).HasValue());
        CHECK_FALSE(std::filesystem::exists(stored));
        REQUIRE(
            SaveEditorPatchCheckpoint(files, project.directory, {review.proposal, review.decisions, review.offeredPaths}, {}).HasValue());

        SourceDocumentService reopened{project.directory};
        const auto latest = reopened.Open(identity, path).Value();
        CHECK(latest.Revision() == 1);
        auto loaded = LoadEditorPatchCheckpoint(project.directory, "layout-test", std::span{&latest, 1}, {});
        REQUIRE(loaded.HasValue());
        REQUIRE(loaded.Value());
        auto restored = std::move(loaded).Value().value();
        CHECK(restored.proposal.Digest() == review.proposal.Digest());
        CHECK(restored.decisions.State().Value() == ReviewState::Mixed);
        CHECK(restored.decisions.State({0, 0}).Value() == ReviewState::Accepted);
        CHECK(restored.decisions.State({0, 1}).Value() == ReviewState::Rejected);
        REQUIRE(SourceReviewOverlay::Capture(restored.proposal, *restored.plan, 0).HasValue());
        REQUIRE(restored.decisions.Decide(*restored.plan, {0, 1}, ReviewChoice::Accept).HasValue());
        REQUIRE(restored.decisions.Undo(*restored.plan).Value());
        CHECK(restored.decisions.State().Value() == ReviewState::Mixed);
        CHECK(latest.IsCurrent());
        CHECK(latest.Text() == "one two\n");
        CHECK(LoadEditorPatchCheckpoint(project.directory, "other-project", std::span{&latest, 1}, {}).HasError());
        CHECK(LoadEditorPatchCheckpoint(project.directory, "layout-test", {}, {}).HasError());

        const auto changed = reopened.Edit(identity.instance, {1, 0, 3, "new"}).Value();
        CHECK(LoadEditorPatchCheckpoint(project.directory, "layout-test", std::span{&changed, 1}, {}).HasError());
        {
            std::ofstream corrupt{stored, std::ios::binary | std::ios::app};
            corrupt << "trailing bytes";
            REQUIRE(corrupt.good());
        }
        CHECK(LoadEditorPatchCheckpoint(project.directory, "layout-test", std::span{&latest, 1}, {}).HasError());
    }

    TEST_CASE("Restoring a text review checks native source evidence before reopening its Source view",
              "[editor][agent][source][history]") {
        using namespace Proposals;
        const bool changedOnDisk = GENERATE(false, true);
        CAPTURE(changedOnDisk);
        constexpr std::string_view original = "one two\n";
        constexpr std::string_view external = "one NEW\n";
        static_assert(original.size() == external.size());
        TestSupport::SourceProject project;
        project.Put(original, "file.cpp");
        SourceFileOpenService owner{project.directory};
        const auto opened = owner.Open({.path = "file.cpp"});
        REQUIRE(opened.HasValue());
        REQUIRE(opened.Value().sourceSnapshot);
        const auto offered = *opened.Value().sourceSnapshot;
        const std::array sources{offered};
        auto planned = PrepareEditorLocalPatchReview(
            R"({"version":1,"files":[{"kind":"edit","path":"file.cpp","hunks":[{"offset":0,"before":"one","after":"three"}]}]})",
            {{offered}, "test", 1}, "layout-test", 1);
        REQUIRE(planned.HasValue());
        auto review = std::move(planned).Value();
        REQUIRE(review.offeredPaths.size() == 1);
        CHECK(review.offeredPaths.front() == offered.Identity().key.source);
        REQUIRE(review.decisions.Decide(*review.plan, {}, ReviewChoice::Accept).HasValue());
        NativeDurableFileSystem files;
        REQUIRE(
            SaveEditorPatchCheckpoint(files, project.directory, {review.proposal, review.decisions, review.offeredPaths}, {}).HasValue());
        const auto readDisk = [](const std::filesystem::path &path) {
            std::ifstream disk{path, std::ios::binary};
            REQUIRE(disk.good());
            return std::string(std::istreambuf_iterator<char>{disk}, {});
        };
        const auto checkpoint = project.directory / ".horo/local/agent/source-review";
        const auto beforeRestore = readDisk(checkpoint);
        if (changedOnDisk)
            project.Put(external, "file.cpp");
        REQUIRE(offered.IsCurrent());
        REQUIRE(offered.Text() == original);
        const auto exactDisk = changedOnDisk ? external : original;
        REQUIRE(readDisk(project.directory / "file.cpp") == exactDisk);

        unsigned routes{};
        LocalAgentFixture fixture{"en-US", [&](PanelContext &panel) {
            panel.projectFileRoot = &project.directory;
            panel.openSourceSnapshots = [&] {
                return std::span<const SourceDocumentSnapshot>{sources};
            };
            panel.requestSourceReview = [&](const auto &proposal, const auto &plan, const std::size_t operation, auto &) {
                const auto overlay = SourceReviewOverlay::Capture(proposal, plan, operation);
                REQUIRE(overlay.HasValue());
                CHECK(overlay.Value().Source().SharesStateWith(offered));
                CHECK(proposal.Digest() == review.proposal.Digest());
                ++routes;
                return true;
            };
        }};
        fixture.Draw(420);
        fixture.ToggleTools();
        fixture.Activate("###source_patch_checkpoint_load");
        constexpr auto loaded = "Saved source review restored.";
        constexpr auto stale = "The saved decisions require the original source versions.";
        std::string result;
        REQUIRE(Await([&] {
            result = fixture.DrawnText();
            return result.find(loaded) != std::string::npos || result.find(stale) != std::string::npos;
        }));
        CHECK((result.find(stale) != std::string::npos) == changedOnDisk);
        CHECK((result.find(loaded) != std::string::npos) == !changedOnDisk);
        fixture.Activate("###source_patch_review");
        CHECK(routes == (changedOnDisk ? 0U : 1U));
        CHECK(fixture.command.command == EditorWorkspaceViewCommand::None);
        CHECK(owner.Documents().Snapshot(offered.Identity().instance).Value().SharesStateWith(offered));
        CHECK(owner.Documents().History(offered.Identity().instance).Value().undoEntries == 0);
        CHECK(readDisk(checkpoint) == beforeRestore);
        CHECK(readDisk(project.directory / "file.cpp") == exactDisk);
    }

    TEST_CASE("A loaded source checkpoint rechecks accepted leases before publication", "[editor][agent][source][history]") {
        using namespace Proposals;
        const auto decision = GENERATE(ReviewState::Pending, ReviewState::Accepted, ReviewState::Rejected);
        CAPTURE(decision);
        TestSupport::SourceProject project;
        constexpr auto original = "one two";
        project.Put(original, "file.cpp");
        const auto path = project.directory / "file.cpp";
        const auto identity = project.Identity("file.cpp", 1);
        SourceDocumentService owner{project.directory};
        const auto opened = owner.Open(identity, path);
        REQUIRE(opened.HasValue());
        const auto &source = opened.Value();
        auto planned = PrepareEditorLocalPatchReview(
            R"({"version":1,"files":[{"kind":"edit","path":"file.cpp","hunks":[{"offset":0,"before":"one","after":"three"}]}]})",
            {{source}, "test", 1}, "layout-test", 1);
        REQUIRE(planned.HasValue());
        auto review = std::move(planned).Value();
        if (decision != ReviewState::Pending) {
            const auto choice = decision == ReviewState::Accepted ? ReviewChoice::Accept : ReviewChoice::Reject;
            REQUIRE(review.decisions.Decide(*review.plan, {0, 0}, choice).HasValue());
        }
        NativeDurableFileSystem files;
        REQUIRE(
            SaveEditorPatchCheckpoint(files, project.directory, {review.proposal, review.decisions, review.offeredPaths}, {}).HasValue());
        const auto checkpoint = project.directory / ".horo/local/agent/source-review";
        const auto stored = files.ReadFileBounded(checkpoint, 4096);
        REQUIRE(stored.HasValue());
        const auto loaded = LoadEditorPatchCheckpoint(project.directory, "layout-test", std::span{&source, 1}, {}, &files);
        REQUIRE(loaded.HasValue());
        REQUIRE(loaded.Value());
        const auto &restored = *loaded.Value();
        CHECK(restored.proposal.Digest() == review.proposal.Digest());
        REQUIRE(restored.decisions.State({0, 0}).Value() == decision);
        REQUIRE(ValidateRestoredEditorPatchCheckpoint(restored).HasValue());

        const auto changed = owner.Edit(identity.instance, {source.Revision(), 0, 3, "new"});
        REQUIRE(changed.HasValue());
        REQUIRE_FALSE(source.IsCurrent());
        const auto publication = ValidateRestoredEditorPatchCheckpoint(restored);
        if (decision == ReviewState::Accepted) {
            REQUIRE(publication.HasError());
            CHECK(publication.ErrorValue().code.Value() == Errors::StaleBase.code.Value());
        } else {
            CHECK(publication.HasValue());
        }
        CHECK(restored.decisions.State({0, 0}).Value() == decision);
        CHECK(changed.Value().Text() == "new two");
        CHECK(changed.Value().IsCurrent());
        const auto retained = files.ReadFileBounded(checkpoint, 4096);
        REQUIRE(retained.HasValue());
        CHECK(retained.Value() == stored.Value());
        std::ifstream disk{path, std::ios::binary};
        REQUIRE(disk.good());
        CHECK(std::string(std::istreambuf_iterator<char>{disk}, {}) == original);
    }

    TEST_CASE("A review checkpoint retains the full set of offered source paths", "[editor][agent][source]") {
        using namespace Proposals;
        TestSupport::SourceProject project;
        SourceDocumentService documents{project.directory};
        EditorLocalAgentPatchSource offered{{}, "test", 1};
        for (std::size_t index = 0; index < Limits{}.maximumFiles; ++index) {
            const auto name = "source-" + std::to_string(index) + ".cpp";
            project.Put("original", name.c_str());
            const auto opened = documents.Open(project.Identity(name.c_str(), index + 1), project.directory / name);
            REQUIRE(opened.HasValue());
            offered.sources.push_back(opened.Value());
        }
        auto prepared = PrepareEditorLocalPatchReview(
            R"({"version":1,"files":[{"kind":"edit","path":"source-0.cpp","hunks":[{"offset":0,"before":"original","after":"proposed"}]}]})",
            offered, "workspace", 1);
        REQUIRE(prepared.HasValue());
        auto review = std::move(prepared).Value();
        REQUIRE(review.decisions.Decide(*review.plan, {0}, ReviewChoice::Accept).HasValue());
        NativeDurableFileSystem files;
        REQUIRE(
            SaveEditorPatchCheckpoint(files, project.directory, {review.proposal, review.decisions, review.offeredPaths}, {}).HasValue());
        const auto loaded = LoadEditorPatchCheckpoint(project.directory, "workspace", offered.sources, {});
        REQUIRE(loaded.HasValue());
        REQUIRE(loaded.Value());
        CHECK(loaded.Value()->offeredPaths == review.offeredPaths);
        CHECK(loaded.Value()->proposal.Digest() == review.proposal.Digest());
        CHECK(loaded.Value()->decisions.State({0}).Value() == ReviewState::Accepted);
        CHECK(offered.sources.front().IsCurrent());
        CHECK(offered.sources.front().Text() == "original");
    }

    TEST_CASE("Restored source proposal cards keep localized review and decision actions usable at 200 percent",
              "[editor][agent][source][keyboard]") {
        const std::string locale = GENERATE("en-US", "tr-TR");
        CAPTURE(locale);
        constexpr auto path = "environment-setup-render-pipeline-configuration.cpp";
        constexpr auto original = "int shading = 1;\n";
        TestSupport::SourceProject project;
        project.Put(original, path);
        SourceFileOpenService owner{project.directory};
        const auto opened = owner.Open({.path = path});
        REQUIRE(opened.HasValue());
        REQUIRE(opened.Value().sourceSnapshot);
        const auto source = *opened.Value().sourceSnapshot;
        const std::array sources{source};
        const auto json = std::string{R"({"version":1,"files":[{"kind":"edit","path":")"} + path +
                          R"(","hunks":[{"offset":14,"before":"1","after":"2"}]}]})";
        const auto prepared = PrepareEditorLocalPatchReview(json, {{source}, "test", 1}, "layout-test", 1);
        REQUIRE(prepared.HasValue());
        const auto &review = prepared.Value();
        NativeDurableFileSystem files;
        REQUIRE(
            SaveEditorPatchCheckpoint(files, project.directory, {review.proposal, review.decisions, review.offeredPaths}, {}).HasValue());

        std::size_t openedReviews{};
        LocalAgentFixture fixture{locale, [&](PanelContext &context) {
            context.projectFileRoot = &project.directory;
            context.openSourceSnapshots = [&] {
                return std::span<const SourceDocumentSnapshot>{sources};
            };
            context.requestSourceReview = [&](const Proposals::ChangeSet &, const Proposals::WorkspaceEditPlan &plan,
                                              const std::size_t index, EditorWorkspaceViewCommandData &) {
                const auto *planned = std::get_if<Proposals::FilePreview>(&plan.entries[index]);
                REQUIRE(planned);
                REQUIRE(planned->after);
                CHECK(index == 0);
                CHECK(planned->before.SharesStateWith(source));
                CHECK(*planned->after == "int shading = 2;\n");
                ++openedReviews;
                return true;
            };
        }};
        Theme::ApplyUiScale(100, 1.0F, 2.0F);
        constexpr float width = 185.0F;
        const auto label = [&](const std::string_view key) -> const std::string & {
            return fixture.gui.localization.Get("editor", std::string{"workspace.local_agent."}.append(key));
        };
        const auto checkLabel = [&](const std::string &log, const std::string_view key, const bool mustWrap = false) {
            CAPTURE(key);
            const auto button = FindLoggedButton(log, label(key));
            CHECK_FALSE(button.empty());
            if (mustWrap)
                CHECK(button.find('\n') != std::string_view::npos);
        };
        const auto press = [&](const ImGuiKey key) {
            auto &io = ImGui::GetIO();
            io.AddKeyEvent(key, true);
            fixture.Draw(width);
            io.AddKeyEvent(key, false);
            fixture.Draw(width);
            fixture.Draw(width);
        };
        const auto activateByKeyboard = [&](const char *id) {
            CAPTURE(id);
            auto *chat = fixture.ChatWindow();
            REQUIRE(chat);
            const auto firstSection = chat->GetID("###section_sources");
            const auto target = chat->GetID(id);
            auto *gui = ImGui::GetCurrentContext();
            ImGui::ClearActiveID();
            ImGui::FocusWindow(chat);
            ImGui::SetFocusID(firstSection, chat);
            ImGui::SetNavCursorVisible(true);
            fixture.Draw(width);
            REQUIRE(gui->NavWindow == chat);
            REQUIRE(gui->NavId == firstSection);
            REQUIRE(gui->NavIdIsAlive);
            for (std::size_t step = 0; step < 32 && (gui->NavWindow != chat || gui->NavId != target); ++step)
                press(ImGuiKey_Tab);
            REQUIRE(gui->NavWindow == chat);
            REQUIRE(gui->NavId == target);
            REQUIRE(gui->NavIdIsAlive);
            const auto item = ImGui::WindowRectRelToAbs(chat, chat->NavRectRel[ImGuiNavLayer_Main]);
            CHECK(item.GetHeight() > 0.0F);
            CHECK(item.Min.x >= chat->InnerClipRect.Min.x - 1.0F);
            CHECK(item.Max.x <= chat->InnerClipRect.Max.x + 1.0F);
            CHECK(item.Min.y >= chat->InnerClipRect.Min.y - 1.0F);
            CHECK(item.Max.y <= chat->InnerClipRect.Max.y + 1.0F);
            press(ImGuiKey_Enter);
        };
        const auto compact = [](std::string value) {
            std::erase_if(value, [](const char byte) {
                return byte == ' ' || byte == '\n' || byte == '\r';
            });
            return value;
        };
        const auto decisionIs = [&](const std::string &log, const std::string_view key) {
            return compact(log).find(compact(label(key))) != std::string::npos;
        };

        REQUIRE((ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_NavEnableKeyboard) != 0);
        fixture.Draw(width);
        fixture.ToggleTools();
        fixture.Draw(width);
        checkLabel(fixture.DrawnText(width), "source_patch_checkpoint_load");
        activateByKeyboard("###source_patch_checkpoint_load");
        REQUIRE(Await([&] {
            return decisionIs(fixture.DrawnText(width), "source_patch_checkpoint_loaded");
        }));
        const auto pending = fixture.DrawnText(width);
        CHECK(compact(pending).find(path) != std::string::npos);
        CHECK(decisionIs(pending, "patch_file_pending"));
        checkLabel(pending, "source_patch_review", true);
        checkLabel(pending, "source_patch_reject_file");

        activateByKeyboard("###source_patch_review");
        CHECK(openedReviews == 1);
        activateByKeyboard("###source_patch_reject_file");
        const auto rejected = fixture.DrawnText(width);
        CHECK(decisionIs(rejected, "patch_file_rejected"));
        checkLabel(rejected, "source_patch_undo");
        ImGui::ActivateItemByID(fixture.ChatWindow()->GetID("###source_patch_review"));
        fixture.Draw(width);
        CHECK(openedReviews == 1);

        activateByKeyboard("###source_patch_undo");
        CHECK(decisionIs(fixture.DrawnText(width), "patch_file_pending"));
        activateByKeyboard("###source_patch_review");
        CHECK(openedReviews == 2);
        CHECK(fixture.command.command == EditorWorkspaceViewCommand::None);
        CHECK(owner.Documents().Snapshot(source.Identity().instance).Value().SharesStateWith(source));
        std::ifstream disk{project.directory / path, std::ios::binary};
        CHECK(std::string(std::istreambuf_iterator<char>{disk}, {}) == original);
    }

    TEST_CASE("A restored hunk review shows both texts and pages through the entire proposal", "[editor][agent][source]") {
        enum class FinalPage {
            ProposedTail,
            CrossingScalarOnly,
            OriginalTail
        };
        const auto finalPage = GENERATE(FinalPage::ProposedTail, FinalPage::CrossingScalarOnly, FinalPage::OriginalTail);
        CAPTURE(finalPage);
        std::string original = "old value";
        std::string replacement = "new value " + std::string(1013, 'a');
        const auto crossingScalar = finalPage == FinalPage::OriginalTail ? "€" : "ğ";
        REQUIRE(replacement.size() == 1023);
        replacement += crossingScalar;
        if (finalPage == FinalPage::ProposedTail)
            replacement += " final value";
        if (finalPage == FinalPage::OriginalTail) {
            original.resize(1024, 'b');
            original += 'Z';
            REQUIRE(original.size() < replacement.size());
        }
        TestSupport::SourceProject project;
        project.Put(original, "review.cpp");
        SourceFileOpenService owner{project.directory};
        const auto source = *owner.Open({.path = "review.cpp"}).Value().sourceSnapshot;
        const std::array sources{source};
        const auto proposal = R"({"version":1,"files":[{"kind":"edit","path":"review.cpp","hunks":[{"offset":0,"before":")" + original +
                              R"(","after":")" + replacement + R"("}]}]})";
        auto prepared = PrepareEditorLocalPatchReview(proposal, {{source}, "test", 1}, "layout-test", 1);
        REQUIRE(prepared.HasValue());
        const auto &review = prepared.Value();
        NativeDurableFileSystem files;
        REQUIRE(
            SaveEditorPatchCheckpoint(files, project.directory, {review.proposal, review.decisions, review.offeredPaths}, {}).HasValue());
        LocalAgentFixture fixture{"en-US", [&](PanelContext &panel) {
            panel.projectFileRoot = &project.directory;
            panel.openSourceSnapshots = [&] {
                return std::span<const SourceDocumentSnapshot>{sources};
            };
            panel.requestSourceReview = [](const auto &, const auto &, auto, auto &) {
                return false;
            };
        }};
        fixture.Draw(420);
        fixture.ToggleTools();
        fixture.Activate("###source_patch_checkpoint_load");
        REQUIRE(Await([&] {
            return fixture.DrawnText().find("Saved source review restored.") != std::string::npos;
        }));
        fixture.Activate("###source_patch_hunks");
        const auto first = fixture.DrawnText();
        REQUIRE(first.find("Change 1/1") != std::string::npos);
        CHECK(first.find("old value") != std::string::npos);
        CHECK(first.find("new value") != std::string::npos);
        CHECK(first.find(crossingScalar) != std::string::npos);
        CHECK(first.find("final value") == std::string::npos);
        if (finalPage == FinalPage::CrossingScalarOnly) {
            CHECK(first.find("Text page") == std::string::npos);
            CHECK(FindLoggedButton(first, "Next text page").empty());
        } else {
            CHECK(first.find("Text page 1/2") != std::string::npos);
            fixture.Activate("###source_patch_next_text_page");
            const auto last = fixture.DrawnText();
            CHECK(last.find("Text page 2/2") != std::string::npos);
            CHECK(last.find(crossingScalar) == std::string::npos);
            if (finalPage == FinalPage::OriginalTail) {
                CHECK(last.find("Original text") != std::string::npos);
                CHECK(last.find('Z') != std::string::npos);
                CHECK(last.find("Proposed text") == std::string::npos);
            } else {
                CHECK(last.find("Proposed text") != std::string::npos);
                CHECK(last.find("final value") != std::string::npos);
            }
        }
        CHECK(fixture.command.command == EditorWorkspaceViewCommand::None);
        CHECK(owner.Documents().Snapshot(source.Identity().instance).Value().SharesStateWith(source));
    }

    TEST_CASE("Restored source reviews distinguish empty operands from exhausted preview pages", "[editor][agent][source][history]") {
        using namespace Proposals;
        const bool narrow = GENERATE(false, true);
        const std::string locale = narrow ? "tr-TR" : "en-US";
        const float width = narrow ? 185.0F : 420.0F;
        CAPTURE(locale, width);
        constexpr std::string_view original = "lead\ndelete me\nsource text\n";
        TestSupport::SourceProject project;
        project.Put(original, "code.cpp");
        SourceFileOpenService owner{project.directory};
        const auto opened = owner.Open({.path = "code.cpp"});
        REQUIRE(opened.HasValue());
        REQUIRE(opened.Value().sourceSnapshot);
        const auto source = *opened.Value().sourceSnapshot;
        const std::array sources{source};
        const auto code = source.Identity().key.source;
        const auto destination = SourceDocumentId::Parse("new.cpp");
        REQUIRE(destination.HasValue());
        const std::array destinations{destination.Value()};
        const auto longReplacement = "First replacement page " + std::string(1080, 'x') + " exact tail";
        const auto proposal = std::string{R"({"version":1,"files":[
            {"kind":"edit","path":"code.cpp","hunks":[
                {"offset":0,"before":"","after":"new short text"},
                {"offset":5,"before":"delete me\n","after":""},
                {"offset":15,"before":"source text","after":")"} +
                              longReplacement + R"("}]},
            {"kind":"create","path":"new.cpp","text":""}
        ]})";
        NativeDurableFileSystem files;
        const EditorPatchReviewFiles reviewFiles{destinations, project.directory, files, {}};
        auto planned = PrepareEditorLocalPatchReview(proposal, {{source}, "test", 1}, "layout-test", 1, &reviewFiles);
        REQUIRE(planned.HasValue());
        auto review = std::move(planned).Value();
        REQUIRE(review.files.size() == 2);
        REQUIRE(review.files.front().path == code);
        REQUIRE(review.files.back().path == destination.Value());
        REQUIRE(review.decisions.Decide(*review.plan, {0, 0}, ReviewChoice::Accept).HasValue());
        REQUIRE(review.decisions.Decide(*review.plan, {0, 1}, ReviewChoice::Reject).HasValue());
        REQUIRE(
            SaveEditorPatchCheckpoint(files, project.directory, {review.proposal, review.decisions, review.offeredPaths}, {}).HasValue());
        const auto readDisk = [](const std::filesystem::path &path) {
            std::ifstream disk{path, std::ios::binary};
            REQUIRE(disk.good());
            return std::string(std::istreambuf_iterator<char>{disk}, {});
        };
        const auto checkpoint = project.directory / ".horo/local/agent/source-review";
        const auto stored = readDisk(checkpoint);

        LocalAgentFixture fixture{locale, [&](PanelContext &panel) {
            panel.projectFileRoot = &project.directory;
            panel.openSourceSnapshots = [&] {
                return std::span<const SourceDocumentSnapshot>{sources};
            };
            panel.requestSourceReview = [](const auto &, const auto &, std::size_t, auto &) {
                return false;
            };
        }};
        const auto label = [&](const std::string_view key) -> const std::string & {
            return fixture.gui.localization.Get("editor", std::string{"workspace.local_agent."}.append(key));
        };
        const auto *empty = narrow ? "Boş metin" : "Empty text";
        const auto &beforeText = label("source_patch_before_text");
        const auto &afterText = label("source_patch_after_text");
        const auto hasEmptyOperand = [&](const std::string_view log, const std::string &operand) {
            const auto title = log.find(operand);
            if (title == std::string_view::npos)
                return false;
            const auto start = title + operand.size();
            const auto value = log.find_first_not_of(" \t\r\n", start);
            return value != std::string_view::npos && log.substr(value).starts_with(empty);
        };
        const auto fileActionId = [&](const int file, const char *key) {
            auto *chat = fixture.ChatWindow();
            REQUIRE(chat);
            return ImHashStr(key, 0, chat->GetID(file));
        };
        const auto activate = [&](const int file, const char *key) {
            ImGui::FocusWindow(fixture.ChatWindow());
            ImGui::ActivateItemByID(fileActionId(file, key));
            fixture.Draw(width);
        };
        fixture.Draw(width);
        fixture.ToggleTools();
        fixture.Activate("###source_patch_checkpoint_load");
        REQUIRE(Await([&] {
            return fixture.DrawnText(width).find(label("source_patch_checkpoint_loaded")) != std::string::npos;
        }));
        activate(0, "###source_patch_hunks");
        const auto insertion = fixture.DrawnText(width);
        CHECK(insertion.find("new short text") != std::string::npos);
        CHECK(insertion.find(label("patch_file_accepted")) != std::string::npos);
        CHECK(hasEmptyOperand(insertion, beforeText));
        CHECK_FALSE(hasEmptyOperand(insertion, afterText));

        activate(0, "###source_patch_next_hunk");
        const auto deletion = fixture.DrawnText(width);
        CHECK(deletion.find("delete me") != std::string::npos);
        CHECK(deletion.find(label("patch_file_rejected")) != std::string::npos);
        CHECK(hasEmptyOperand(deletion, afterText));
        CHECK_FALSE(hasEmptyOperand(deletion, beforeText));

        activate(0, "###source_patch_next_hunk");
        const auto replacement = fixture.DrawnText(width);
        CHECK(replacement.find("source text") != std::string::npos);
        CHECK(replacement.find("First replacement page") != std::string::npos);
        CHECK(replacement.find("exact tail") == std::string::npos);
        CHECK_FALSE(hasEmptyOperand(replacement, beforeText));
        CHECK_FALSE(hasEmptyOperand(replacement, afterText));
        activate(0, "###source_patch_next_text_page");
        const auto finalPage = fixture.DrawnText(width);
        CHECK(finalPage.find("exact tail") != std::string::npos);
        CHECK(finalPage.find(beforeText) == std::string::npos);
        CHECK(finalPage.find(empty) == std::string::npos);

        activate(1, "###source_patch_create_preview");
        const auto creation = fixture.DrawnText(width);
        CHECK(creation.find("new.cpp") != std::string::npos);
        CHECK(creation.find(beforeText) == std::string::npos);
        CHECK(hasEmptyOperand(creation, afterText));
        CHECK(fixture.command.command == EditorWorkspaceViewCommand::None);
        CHECK(owner.Documents().Snapshot(source.Identity().instance).Value().SharesStateWith(source));
        CHECK(owner.Documents().History(source.Identity().instance).Value().undoEntries == 0);
        CHECK(readDisk(project.directory / "code.cpp") == original);
        CHECK(readDisk(checkpoint) == stored);
        CHECK_FALSE(std::filesystem::exists(project.directory / "new.cpp"));
    }

    TEST_CASE("A queued hunk decision cannot select the newly displayed change", "[editor][agent][source]") {
        TestSupport::SourceProject project;
        project.Put("one two", "review.cpp");
        SourceFileOpenService owner{project.directory};
        const auto source = *owner.Open({.path = "review.cpp"}).Value().sourceSnapshot;
        const std::array sources{source};
        const auto prepared = PrepareEditorLocalPatchReview(
            R"({"version":1,"files":[{"kind":"edit","path":"review.cpp","hunks":[
                {"offset":0,"before":"one","after":"three"},{"offset":4,"before":"two","after":"four"}
            ]}]})",
            {{source}, "test", 1}, "layout-test", 1);
        REQUIRE(prepared.HasValue());
        const auto &review = prepared.Value();
        NativeDurableFileSystem files;
        REQUIRE(
            SaveEditorPatchCheckpoint(files, project.directory, {review.proposal, review.decisions, review.offeredPaths}, {}).HasValue());
        LocalAgentFixture fixture{"en-US", [&](PanelContext &panel) {
            panel.projectFileRoot = &project.directory;
            panel.openSourceSnapshots = [&] {
                return std::span<const SourceDocumentSnapshot>{sources};
            };
            panel.requestSourceReview = [](const auto &, const auto &, auto, auto &) {
                return false;
            };
        }};
        fixture.Draw(420);
        fixture.ToggleTools();
        fixture.Activate("###source_patch_checkpoint_load");
        REQUIRE(Await([&] {
            return fixture.DrawnText().find("Saved source review restored.") != std::string::npos;
        }));
        fixture.Activate("###source_patch_hunks");
        REQUIRE(fixture.DrawnText().find("Change 1/2") != std::string::npos);
        auto *chat = fixture.ChatWindow();
        REQUIRE(chat);
        const auto previous = ImHashStr("###source_patch_accept_hunk", 0, chat->GetID(0));
        fixture.Activate("###source_patch_next_hunk");
        REQUIRE(fixture.DrawnText().find("Change 2/2") != std::string::npos);
        ImGui::FocusWindow(chat);
        ImGui::ActivateItemByID(previous);
        fixture.Draw(420);
        CHECK(fixture.DrawnText().find("Mixed decisions") == std::string::npos);
        ImGui::ActivateItemByID(ImHashStr("###source_patch_accept_hunk", 0, chat->GetID(1)));
        fixture.Draw(420);
        CHECK(fixture.DrawnText().find("Mixed decisions") != std::string::npos);
        CHECK(fixture.command.command == EditorWorkspaceViewCommand::None);
        CHECK(source.IsCurrent());
    }

    TEST_CASE("Chat keeps all proposal files reachable without drawing every card on one page", "[editor][agent][source]") {
        using namespace Proposals;
        bool staleBulkAcceptance{};
        SECTION("Every page remains navigable and stale accepted files prevent applying") {}
        SECTION("A stale file on a later page prevents bulk acceptance but leaves valid decisions available") {
            staleBulkAcceptance = true;
        }
        TestSupport::SourceProject project;
        SourceDocumentService documents{project.directory};
        EditorLocalAgentPatchSource offered{{}, "test", 1};
        const auto count = Limits{}.maximumFiles;
        const auto path = [](std::size_t index) {
            return "paged-source-" + std::to_string(index) + ".cpp";
        };
        std::string reply = R"({"version":1,"files":[)";
        for (std::size_t index = 0; index < count; ++index) {
            const auto name = path(index);
            project.Put("original", name.c_str());
            const auto opened = documents.Open(project.Identity(name.c_str(), index + 1), project.directory / name);
            REQUIRE(opened.HasValue());
            offered.sources.push_back(opened.Value());
            if (index > 0)
                reply += ',';
            reply += R"({"kind":"edit","path":")" + name + R"(","hunks":[{"offset":0,"before":"original","after":"proposed"}]})";
        }
        reply += "]}";
        const auto prepared = PrepareEditorLocalPatchReview(reply, offered, "layout-test", 1);
        REQUIRE(prepared.HasValue());
        const auto &review = prepared.Value();
        NativeDurableFileSystem files;
        REQUIRE(
            SaveEditorPatchCheckpoint(files, project.directory, {review.proposal, review.decisions, review.offeredPaths}, {}).HasValue());

        std::optional<std::size_t> selected;
        std::size_t applyRequests{};
        LocalAgentFixture fixture{"en-US", [&](PanelContext &panel) {
            panel.projectFileRoot = &project.directory;
            panel.openSourceSnapshots = [&] {
                return std::span<const SourceDocumentSnapshot>{offered.sources};
            };
            panel.requestSourceReview = [&](const auto &, const auto &, const std::size_t index, auto &) {
                selected = index;
                return true;
            };
            panel.requestSourceReviewApply = [&](const auto &, const auto &, const auto &, const auto &, auto &) {
                ++applyRequests;
                return false;
            };
        }};
        fixture.Draw(350);
        fixture.ToggleTools();
        fixture.Activate("###source_patch_checkpoint_load");
        REQUIRE(Await([&] {
            return fixture.DrawnText().find("Saved source review restored.") != std::string::npos;
        }));

        constexpr std::size_t PageSize = 8;
        if (staleBulkAcceptance) {
            REQUIRE(count > PageSize);
            const auto hiddenSource = std::ranges::find_if(offered.sources, [&](const SourceDocumentSnapshot &source) {
                return source.Identity().key.source == review.files.back().path;
            });
            REQUIRE(hiddenSource != offered.sources.end());
            const auto &hidden = *hiddenSource;
            REQUIRE(documents.Edit(hidden.Identity().instance, {hidden.Revision(), 0, hidden.Text().size(), "manual edit"}).HasValue());
            const auto &locale = fixture.gui.localization;
            const auto &reason = locale.Get("editor", "workspace.local_agent.source_patch_bulk_accept_conflict");
            const auto &staleFailure = locale.Get("editor", "workspace.local_agent.source_patch_stale");
            const auto firstPage = fixture.DrawnText();
            CHECK(firstPage.find(review.files.front().path.Value()) != std::string::npos);
            CHECK(firstPage.find(review.files.back().path.Value()) == std::string::npos);
            CHECK(firstPage.find(reason) != std::string::npos);

            fixture.Activate("###source_patch_accept_all");
            const auto blocked = fixture.DrawnText();
            CHECK(blocked.find(reason) != std::string::npos);
            CHECK(blocked.find(staleFailure) == std::string::npos);
            CHECK(blocked.find("Accepted") == std::string::npos);

            auto *chat = fixture.ChatWindow();
            REQUIRE(chat);
            ImGui::FocusWindow(chat);
            ImGui::ActivateItemByID(ImHashStr("###source_patch_accept_file", 0, chat->GetID(0)));
            fixture.Draw(420);
            CHECK(fixture.DrawnText().find("Accepted") != std::string::npos);
            fixture.Activate("###source_patch_reject");
            const auto rejected = fixture.DrawnText();
            CHECK(rejected.find("Accepted") == std::string::npos);
            CHECK(rejected.find("Rejected") != std::string::npos);
            CHECK(rejected.find(reason) != std::string::npos);
            fixture.Activate("###source_patch_undo");
            CHECK(fixture.DrawnText().find("Accepted") != std::string::npos);
            CHECK(applyRequests == 0);
            CHECK(fixture.command.command == EditorWorkspaceViewCommand::None);
            for (const auto &source : offered.sources) {
                const auto identity = source.Identity();
                const auto snapshot = documents.Snapshot(identity.instance);
                REQUIRE(snapshot.HasValue());
                CHECK(snapshot.Value().Text() == (identity == hidden.Identity() ? "manual edit" : "original"));
                std::ifstream disk{project.directory / identity.key.source.Value(), std::ios::binary};
                REQUIRE(disk.good());
                CHECK(std::string(std::istreambuf_iterator<char>{disk}, {}) == "original");
            }

            const auto &jump = locale.Get("editor", "workspace.local_agent.source_patch_find_conflict");
            REQUIRE_FALSE(FindLoggedButton(firstPage, jump).empty());
            const auto jumpToConflict = [&] {
                auto *window = fixture.ChatWindow();
                REQUIRE(window);
                ImGui::FocusWindow(window);
                ImGui::ActivateItemByID(window->GetID("###source_patch_find_conflict"));
                static_cast<void>(fixture.DrawnText(350));
            };
            jumpToConflict();
            const auto lastPage = fixture.DrawnText(350);
            CHECK(lastPage.find(review.files.back().path.Value()) != std::string::npos);
            CHECK(lastPage.find("The source changed after this request.") != std::string::npos);
            CHECK(FindLoggedButton(lastPage, jump).empty());
            CHECK_FALSE(selected);

            const auto &first = offered.sources.front();
            REQUIRE(documents.Edit(first.Identity().instance, {first.Revision(), 0, first.Text().size(), "second edit"}).HasValue());
            REQUIRE_FALSE(FindLoggedButton(fixture.DrawnText(), jump).empty());
            jumpToConflict();
            const auto wrapped = fixture.DrawnText(350);
            CHECK(wrapped.find(review.files.front().path.Value()) != std::string::npos);
            CHECK(wrapped.find("Accepted") != std::string::npos);
            CHECK_FALSE(selected);
            CHECK(applyRequests == 0);
            CHECK(fixture.command.command == EditorWorkspaceViewCommand::None);
            return;
        }
        for (std::size_t first = 0; first < count; first += PageSize) {
            const auto text = fixture.DrawnText(350);
            const auto last = std::min(first + PageSize, count);
            for (std::size_t index = 0; index < count; ++index)
                CHECK((text.find(review.files[index].path.Value()) != std::string::npos) == (index >= first && index < last));
            if (last < count)
                fixture.Activate("###source_patch_next_file_page");
        }
        const auto lastCard = fixture.ChatWindow()->GetID(static_cast<int>(count - 1));
        ImGui::ActivateItemByID(ImHashStr("###source_patch_review", 0, lastCard));
        fixture.Draw(350);
        CHECK(selected == count - 1);
        CHECK(fixture.command.command == EditorWorkspaceViewCommand::None);
        CHECK(offered.sources.back().IsCurrent());

        fixture.Activate("###source_patch_accept_all");
        const auto &hidden = offered.sources.front();
        REQUIRE(documents.Edit(hidden.Identity().instance, {hidden.Revision(), 0, hidden.Text().size(), "manual edit"}).HasValue());
        const auto stale = fixture.DrawnText();
        CHECK(stale.find(review.files.front().path.Value()) == std::string::npos);
        CHECK(stale.find("The source changed after this request.") != std::string::npos);
        fixture.ActivateSourceApply(2);
        CHECK(applyRequests == 0);
        CHECK(fixture.command.command == EditorWorkspaceViewCommand::None);
        CHECK(offered.sources.back().IsCurrent());

        fixture.Activate("###source_patch_previous_file_page");
        CHECK(fixture.DrawnText().find(review.files.back().path.Value()) == std::string::npos);
        for (auto page = (count - 1) / PageSize - 1; page > 0; --page)
            fixture.Activate("###source_patch_previous_file_page");

        fixture.Activate("###source_patch_reject");
        const auto rejected = fixture.DrawnText(350);
        REQUIRE(rejected.find(review.files.front().path.Value()) != std::string::npos);
        CHECK(rejected.find("Rejected") != std::string::npos);
        CHECK(rejected.find("The source changed after this request.") != std::string::npos);
        const auto staleCard = fixture.ChatWindow()->GetID(0);
        ImGui::ActivateItemByID(ImHashStr("###source_patch_review", 0, staleCard));
        fixture.Draw(350);
        CHECK(selected == count - 1);
        CHECK(fixture.command.command == EditorWorkspaceViewCommand::None);
        CHECK(documents.Snapshot(hidden.Identity().instance).Value().Text() == "manual edit");
    }

    TEST_CASE("Chat checks detached proposed HoroScript and marks results stale after the source changes", "[editor][agent][source]") {
        TestSupport::SourceProject project;
        constexpr std::string_view original = "\xEF\xBB\xBF-- caf\xC3\xA9\r\n-- another comment\n\rreturn 1";
        constexpr auto offset = original.find("return 1");
        project.Put(original, "check.lua");
        const auto readDisk = [&] {
            std::ifstream input{project.directory / "check.lua", std::ios::binary};
            REQUIRE(input.good());
            return std::string(std::istreambuf_iterator<char>{input}, {});
        };
        const auto beforeCheck = readDisk();
        REQUIRE(beforeCheck == original);
        SourceFileOpenService owner{project.directory};
        const auto base = *owner.Open({.path = "check.lua"}).Value().sourceSnapshot;
        REQUIRE(base.Text() == original);
        const std::array sources{base};
        const bool invalid = GENERATE(false, true);
        const auto *replacement = invalid ? "local =" : "error('must not execute')";
        const auto *expected = invalid ? "The proposed script has a syntax error." : "Proposed script syntax passed.";
        const auto patch = std::string{R"({"version":1,"files":[{"kind":"edit","path":"check.lua","hunks":[{"offset":)"} +
                           std::to_string(offset) + R"(,"before":"return 1","after":")" + replacement + R"("}]}]})";
        auto prepared = PrepareEditorLocalPatchReview(patch, {{base}, "test", 1}, "layout-test", 1);
        REQUIRE(prepared.HasValue());
        auto review = std::move(prepared).Value();
        NativeDurableFileSystem files;
        REQUIRE(
            SaveEditorPatchCheckpoint(files, project.directory, {review.proposal, review.decisions, review.offeredPaths}, {}).HasValue());
        LocalAgentFixture fixture{"en-US", [&project, &sources](PanelContext &panel) {
            panel.projectFileRoot = &project.directory;
            panel.openSourceSnapshots = [&sources] {
                return std::span<const SourceDocumentSnapshot>{sources};
            };
            panel.requestSourceReview = [](const auto &, const auto &, auto, auto &) {
                return false;
            };
        }};
        fixture.Draw(420);
        fixture.ToggleTools();
        fixture.Activate("###source_patch_checkpoint_load");
        REQUIRE(Await([&fixture] {
            return fixture.DrawnText().find("Check proposed script syntax") != std::string::npos;
        }));
        bool checked = false;
        SECTION("after a requested check") {
            for (int attempt = 0; attempt < 2; ++attempt) {
                CAPTURE(attempt);
                auto *chat = fixture.ChatWindow();
                REQUIRE(chat);
                ImGui::FocusWindow(chat);
                ImGui::ActivateItemByID(chat->GetID("###source_patch_check_syntax"));
                const auto checking = fixture.DrawnText();
                CHECK(checking.find("Checking proposed file…") != std::string::npos);
                CHECK(checking.find(expected) == std::string::npos);
                CHECK(checking.find("Proposed line 3") == std::string::npos);
                REQUIRE(Await([&fixture, expected] {
                    const auto settled = fixture.DrawnText();
                    return settled.find(expected) != std::string::npos && settled.find("Checking proposed file…") == std::string::npos;
                }));
            }
            checked = true;
        }
        SECTION("with no requested check") {}
        const auto findings = fixture.DrawnText();
        CHECK((findings.find("Proposed line 3") != std::string::npos) == (invalid && checked));
        CHECK(findings.find("horo-source") == std::string::npos);
        CHECK(fixture.command.command == EditorWorkspaceViewCommand::None);
        CHECK(owner.Documents().Snapshot(base.Identity().instance).Value().SharesStateWith(base));
        CHECK(readDisk() == beforeCheck);
        REQUIRE(owner.Documents().Edit(base.Identity().instance, {base.Revision(), offset + 7, 1, "2"}).HasValue());
        const auto stale = fixture.DrawnText();
        CHECK(stale.find(expected) == std::string::npos);
        CHECK(stale.find("Proposed line 3") == std::string::npos);
        CHECK(stale.find("Check proposed script syntax") == std::string::npos);
        CHECK(stale.find("The source changed after this request.") != std::string::npos);
        CHECK((stale.find("Validation is stale. Review the current sources before trying again.") != std::string::npos) == checked);
    }

    TEST_CASE("Source review validation requires distinct approvals for build and tests", "[editor][agent][source]") {
        using enum Proposals::SourceReviewValidation;
        Proposals::SourceTransactionStatus state{.audit = std::make_shared<const Proposals::SourceReviewAudit>(),
                                                 .disposition = Proposals::SourceReviewDisposition::Saved,
                                                 .validation = Ready};
        std::optional<SourceReviewValidationAction> requested;
        LocalAgentFixture fixture{"en-US", [&](PanelContext &panel) {
            panel.sourceReviewTransaction = [&] {
                return state;
            };
            panel.requestSourceReviewValidation = [&](const auto action, const auto &review, const auto &lifetime, auto &) {
                CHECK(review.audit == state.audit);
                CHECK_FALSE(lifetime.IsCancellationRequested());
                requested = action;
            };
        }};
        const auto ready = fixture.DrawnText();
        CHECK(ready.find("Approve build") != std::string::npos);
        CHECK(ready.find("Approve tests") == std::string::npos);
        CHECK_FALSE(requested);
        const auto staleBuild = fixture.SourceApplyId(1, "###source_validation_approve_build");
        state.audit = std::make_shared<const Proposals::SourceReviewAudit>();
        ImGui::ActivateItemByID(staleBuild);
        fixture.Draw(420);
        CHECK_FALSE(requested);
        requested.reset();
        fixture.ActivateSourceApply(2, "###source_validation_approve_build");
        CHECK(requested == SourceReviewValidationAction::Build);
        requested.reset();
        const auto priorBuildStage = fixture.SourceApplyId(2, "###source_validation_approve_build");
        state.validation = BuildFailed;
        ImGui::ActivateItemByID(priorBuildStage);
        fixture.Draw(420);
        CHECK_FALSE(requested);
        requested.reset();
        fixture.ActivateSourceApply(3, "###source_validation_approve_build");
        CHECK(requested == SourceReviewValidationAction::Build);
        requested.reset();
        state.validation = BuildPassed;
        state.canRunTests = true;
        CHECK(fixture.DrawnText().find("Approve tests") != std::string::npos);
        CHECK_FALSE(requested);
        const auto staleTest = fixture.SourceApplyId(4, "###source_validation_approve_test");
        state.audit = std::make_shared<const Proposals::SourceReviewAudit>();
        ImGui::ActivateItemByID(staleTest);
        fixture.Draw(420);
        CHECK_FALSE(requested);
        requested.reset();
        fixture.ActivateSourceApply(5, "###source_validation_approve_test");
        CHECK(requested == SourceReviewValidationAction::Test);
        requested.reset();
        state.validation = Stale;
        state.canRunTests = false;
        const auto stale = fixture.DrawnText();
        CHECK(stale.find("Validation is stale.") != std::string::npos);
        CHECK(stale.find("Approve tests") == std::string::npos);
    }

    TEST_CASE("Restored source audit identifies its exact application and accepted file count", "[editor][agent][source][history]") {
        using namespace Proposals;
        TestSupport::SourceProject project;
        project.Put("one", "a.cpp");
        project.Put("two", "b.cpp");
        project.Put("three", "c.cpp");
        SourceFileOpenService sources{project.directory};
        const auto open = [&](const char *name) {
            const auto opened = sources.Open({.path = name});
            REQUIRE(opened.HasValue());
            REQUIRE(opened.Value().sourceSnapshot);
            return *opened.Value().sourceSnapshot;
        };
        const auto first = open("a.cpp");
        const auto rejected = open("b.cpp");
        const auto last = open("c.cpp");
        auto planned = PrepareEditorLocalPatchReview(
            R"({"version":1,"files":[
                {"kind":"edit","path":"a.cpp","hunks":[{"offset":0,"before":"one","after":"private replacement"}]},
                {"kind":"edit","path":"b.cpp","hunks":[{"offset":0,"before":"two","after":"reject this"}]},
                {"kind":"edit","path":"c.cpp","hunks":[{"offset":0,"before":"three","after":"another replacement"}]}
            ]})",
            {{first, rejected, last}, "private model", 1}, "layout-test", 1);
        REQUIRE(planned.HasValue());
        auto review = std::move(planned).Value();
        REQUIRE(review.decisions.Decide(*review.plan, {0}, ReviewChoice::Accept).HasValue());
        REQUIRE(review.decisions.Decide(*review.plan, {1}, ReviewChoice::Reject).HasValue());
        REQUIRE(review.decisions.Decide(*review.plan, {2}, ReviewChoice::Accept).HasValue());
        const auto redacted = Audit(review.proposal);
        REQUIRE(redacted.HasValue());
        const auto decisions = review.decisions.Encode();
        const SourceReviewAudit record{.proposal = redacted.Value(),
                                       .decisionDigest = ComputeSha256(std::as_bytes(std::span{decisions})),
                                       .choices = {{ReviewState::Accepted}, {ReviewState::Rejected}, {ReviewState::Accepted}},
                                       .revisions = {{0, first.Revision(), first.Revision() + 1},
                                                     {2, last.Revision(), last.Revision() + 1}}};
        const auto historyPath = project.directory / ".horo/local/agent/source-review-history";
        const auto readDisk = [](const std::filesystem::path &path) {
            std::ifstream disk{path, std::ios::binary};
            REQUIRE(disk.good());
            return std::string(std::istreambuf_iterator<char>{disk}, {});
        };
        std::uint64_t sequence{};
        SECTION("Latest persisted application is numbered even for an identical proposal digest") {
            NativeDurableFileSystem files;
            ProjectMutationCoordinator mutations{files};
            for (std::uint64_t expected = 1; expected <= 2; ++expected) {
                const auto written =
                    WriteSourceReviewHistory(project.directory, record, 0, SourceReviewDisposition::Saved, mutations, files);
                REQUIRE(written.HasValue());
                REQUIRE_FALSE(written.Value().durabilityError);
                CHECK(written.Value().sequence == expected);
                sequence = written.Value().sequence;
            }
        }
        SECTION("A historical record without a sequence has no invented application number") {
            const auto encoded = EncodeSourceReviewAudit(record);
            REQUIRE(encoded.HasValue());
            std::filesystem::create_directories(historyPath.parent_path());
            std::ofstream disk{historyPath, std::ios::binary};
            REQUIRE(static_cast<bool>(disk << "horo.source-review-history.v1\n" << encoded.Value() << '\n'));
        }
        const auto beforeHistory = readDisk(historyPath);
        SourceReviewTransactions history;
        unsigned undoRequests{};
        LocalAgentFixture fixture{"en-US", [&](PanelContext &panel) {
            panel.projectFileRoot = &project.directory;
            panel.sourceReviewTransaction = [&] {
                return history.Status();
            };
            panel.requestSourceReviewUndo = [&](const auto &, auto &) {
                ++undoRequests;
                return true;
            };
        }, {}, {}, true, {}, {}, 1};
        const auto idle = fixture.DrawnText();
        CHECK(idle.find("Application #") == std::string::npos);
        CHECK(idle.find("Files in this application") == std::string::npos);
        REQUIRE(Await([&] {
            history.UpdateAuditHistory(&fixture.jobs, project.directory, nullptr, nullptr);
            return history.Status().audit || history.Status().auditHistoryError;
        }));
        const auto status = history.Status();
        REQUIRE_FALSE(status.auditHistoryError);
        REQUIRE(status.audit);
        CHECK(status.audit->historySequence == sequence);
        CHECK(status.audit->revisions.size() == 2);
        CHECK_FALSE(status.canUndo);
        const auto loaded = fixture.DrawnText();
        CHECK(loaded.find("Last applied proposal") != std::string::npos);
        CHECK((loaded.find("Application #") != std::string::npos) == (sequence != 0));
        CHECK((loaded.find("Application #2") != std::string::npos) == (sequence == 2));
        CHECK(loaded.find("Application #0") == std::string::npos);
        CHECK(loaded.find("Application #1") == std::string::npos);
        CHECK(loaded.find("Files in this application 2") != std::string::npos);
        CHECK(loaded.find("Undo applied changes") == std::string::npos);
        CHECK(loaded.find("private replacement") == std::string::npos);
        CHECK(loaded.find("private model") == std::string::npos);
        CHECK(loaded.find("a.cpp") == std::string::npos);
        CHECK(undoRequests == 0);
        CHECK(readDisk(historyPath) == beforeHistory);
        CHECK(readDisk(project.directory / "a.cpp") == "one");
        CHECK(readDisk(project.directory / "b.cpp") == "two");
        CHECK(readDisk(project.directory / "c.cpp") == "three");
    }

    TEST_CASE("A queued group undo cannot revert a replacement source review", "[editor][agent][source]") {
        Proposals::SourceTransactionStatus state{.canUndo = true, .audit = std::make_shared<const Proposals::SourceReviewAudit>()};
        unsigned requests{};
        LocalAgentFixture fixture{"en-US", [&](PanelContext &panel) {
            panel.sourceReviewTransaction = [&] {
                return state;
            };
            panel.requestSourceReviewUndo = [&](const auto &, auto &) {
                ++requests;
                return true;
            };
        }};
        fixture.Draw(420);
        const auto previous = fixture.SourceApplyId(1, "###source_patch_revert");
        state.audit = std::make_shared<const Proposals::SourceReviewAudit>();
        ImGui::ActivateItemByID(previous);
        fixture.Draw(420);
        CHECK(requests == 0);
        fixture.ActivateSourceApply(2, "###source_patch_revert");
        CHECK(requests == 1);
    }

    TEST_CASE("Structural confirmation follows accepted files in a restored review", "[editor][agent][source]") {
        using namespace Proposals;
        TestSupport::SourceProject project;
        project.Put("one", "edit.cpp");
        project.Put("remove", "remove.cpp");
        SourceFileOpenService owner{project.directory};
        const auto edited = *owner.Open({.path = "edit.cpp"}).Value().sourceSnapshot;
        const auto removed = *owner.Open({.path = "remove.cpp"}).Value().sourceSnapshot;
        const std::array sources{edited, removed};
        auto prepared = PrepareEditorLocalPatchReview(
            R"({"version":1,"files":[{"kind":"edit","path":"edit.cpp","hunks":[{"offset":0,"before":"one","after":"two"}]},
                {"kind":"delete","path":"remove.cpp"}]})",
            {{edited, removed}, "test", 1}, "layout-test", 1);
        REQUIRE(prepared.HasValue());
        auto review = std::move(prepared).Value();
        REQUIRE(review.decisions.Decide(*review.plan, {}, ReviewChoice::Accept).HasValue());
        NativeDurableFileSystem files;
        REQUIRE(
            SaveEditorPatchCheckpoint(files, project.directory, {review.proposal, review.decisions, review.offeredPaths}, {}).HasValue());
        SourceReviewTransactions transactions;
        const auto context = [&](PanelContext &panel) {
            panel.projectFileRoot = &project.directory;
            panel.openSourceSnapshots = [&] {
                return std::span<const SourceDocumentSnapshot>{sources};
            };
            panel.requestSourceReview = [](const auto &, const auto &, const auto, auto &) {
                return false;
            };
            panel.requestSourceReviewApply = [](const auto &decisions, const auto &policy, const auto &plan, const auto &lifetime,
                                                auto &command) {
                return QueueSourceReviewApplication("layout-test", decisions, policy, plan, lifetime, command);
            };
            panel.sourceReviewTransaction = [&] {
                return transactions.Status();
            };
        };
        LocalAgentFixture fixture{"en-US", context};
        fixture.Draw(420);
        fixture.ToggleTools();
        fixture.Activate("###source_patch_checkpoint_load");
        REQUIRE(Await([&] {
            return fixture.DrawnText().find("Saved source review restored.") != std::string::npos;
        }));
        fixture.ActivateSourceApply(1);
        CHECK(fixture.command.command == EditorWorkspaceViewCommand::None);
        bool mixed{};
        SECTION("A selected deletion keeps its dedicated confirmation") {
            REQUIRE(fixture.ChatWindow());
            ImGui::FocusWindow(fixture.ChatWindow());
            ImGui::ActivateItemByID(ImHashStr("###source_patch_reject_file", 0, fixture.ChatWindow()->GetID(0)));
            fixture.Draw(420);
            fixture.ActivateSourceApply(2, "###source_patch_confirm_delete");
        }
        SECTION("The group confirmation applies the deletion and text edit together") {
            mixed = true;
            fixture.ActivateSourceApply(1, "###source_patch_confirm_moves");
        }
        REQUIRE(fixture.command.command == EditorWorkspaceViewCommand::ApplySourceReview);
        CHECK(std::filesystem::is_regular_file(project.directory / "remove.cpp"));
        JobSystem jobs{JobSystemConfig{.workerCount = 1, .ioWorkerCount = 1}};
        ProjectMutationCoordinator mutations{files};
        auto apply = std::exchange(fixture.command, {});
        apply.command = EditorWorkspaceViewCommand::UndoSourceReview;
        CHECK_FALSE(ProcessSourceReviewCommand(transactions, apply, owner.Documents(), &jobs, project.directory, &files, &owner));
        apply.command = EditorWorkspaceViewCommand::ApplySourceReview;
        REQUIRE(ProcessSourceReviewCommand(transactions, apply, owner.Documents(), &jobs, project.directory, &files, &owner));
        REQUIRE(Await([&] {
            return transactions.Poll(owner.Documents(), &files, &owner, nullptr, &mutations);
        }));
        CHECK(transactions.Status().feedback == (mixed ? SourceTransactionFeedback::Applied : SourceTransactionFeedback::Deleted));
        CHECK_FALSE(std::filesystem::exists(project.directory / "remove.cpp"));
        CHECK(edited.IsCurrent() != mixed);
        const auto current = owner.Documents().Snapshot(edited.Identity().instance);
        REQUIRE(current.HasValue());
        CHECK(current.Value().Text() == (mixed ? "two" : "one"));
    }

    TEST_CASE("A saved structural group restores only with its original disk evidence", "[editor][agent][source]") {
        using namespace Proposals;
        TestSupport::SourceProject project;
        project.Put("original");
        SourceFileOpenService owner{project.directory};
        const auto source = *owner.Open({.path = "code.cpp"}).Value().sourceSnapshot;
        const std::array sources{source};
        const auto create = SourceDocumentId::Parse("draft.cpp").Value();
        const auto rename = SourceDocumentId::Parse("renamed.cpp").Value();
        const std::array paths{create, rename};
        NativeDurableFileSystem files;
        const EditorPatchReviewFiles destinations{paths, project.directory, files, {}};
        auto prepared = PrepareEditorLocalPatchReview(
            R"({"version":1,"files":[{"kind":"create","path":"draft.cpp","text":"new"},
                {"kind":"rename","path":"code.cpp","destination":"renamed.cpp","hunks":[]}]})",
            {{source}, "test", 1}, "layout-test", 1, &destinations);
        REQUIRE(prepared.HasValue());
        auto review = std::move(prepared).Value();
        REQUIRE(review.decisions.Decide(*review.plan, {}, ReviewChoice::Accept).HasValue());
        REQUIRE(
            SaveEditorPatchCheckpoint(files, project.directory, {review.proposal, review.decisions, review.offeredPaths}, {}).HasValue());
        const auto read = [&](const char *name) {
            std::ifstream disk{project.directory / name, std::ios::binary};
            return std::string(std::istreambuf_iterator<char>{disk}, {});
        };
        constexpr auto checkpoint = ".horo/local/agent/source-review";
        const auto stored = read(checkpoint);
        REQUIRE_FALSE(stored.empty());
        bool external = false;
        SECTION("unchanged disk bases allow explicit apply and undo after loading") {}
        SECTION("an unobserved external rewrite leaves the saved checkpoint inert") {
            project.Put("external");
            external = true;
        }

        SourceReviewTransactions transactions;
        LocalAgentFixture fixture{"en-US", [&](PanelContext &panel) {
            panel.projectFileRoot = &project.directory;
            panel.openSourceSnapshots = [&] {
                return std::span<const SourceDocumentSnapshot>{sources};
            };
            panel.requestSourceReview = [](const auto &, const auto &, auto, auto &) {
                return false;
            };
            panel.requestSourceReviewApply = [](const auto &decisions, const auto &policy, const auto &plan, const auto &lifetime,
                                                auto &command) {
                return QueueSourceReviewApplication("layout-test", decisions, policy, plan, lifetime, command);
            };
            panel.requestSourceReviewUndo = [&](const auto &lifetime, auto &command) {
                return QueueSourceReviewUndo(transactions, lifetime, command);
            };
            panel.sourceReviewTransaction = [&] {
                return transactions.Status();
            };
        }};
        fixture.Draw(420);
        fixture.ToggleTools();
        fixture.Activate("###source_patch_checkpoint_load");
        constexpr auto loaded = "Saved source review restored.";
        constexpr auto stale = "The saved decisions require the original source versions.";
        REQUIRE(Await([&] {
            const auto response = fixture.DrawnText();
            return response.find(loaded) != std::string::npos || response.find(stale) != std::string::npos;
        }));
        const auto response = fixture.DrawnText();
        CHECK((response.find(loaded) != std::string::npos) == !external);
        CHECK((response.find(stale) != std::string::npos) == external);
        CHECK(fixture.command.command == EditorWorkspaceViewCommand::None);
        CHECK(source.IsCurrent());
        CHECK(read("code.cpp") == (external ? "external" : "original"));
        CHECK(read(checkpoint) == stored);
        CHECK_FALSE(std::filesystem::exists(project.directory / "draft.cpp"));
        CHECK_FALSE(std::filesystem::exists(project.directory / "renamed.cpp"));
        fixture.ActivateSourceApply(1, "###source_patch_confirm_moves");
        if (external) {
            CHECK(fixture.command.command == EditorWorkspaceViewCommand::None);
            return;
        }

        JobSystem jobs{JobSystemConfig{.workerCount = 1, .ioWorkerCount = 1}};
        ProjectMutationCoordinator mutations{files};
        const auto commit = [&] {
            const auto command = std::exchange(fixture.command, {});
            REQUIRE(ProcessSourceReviewCommand(transactions, command, owner.Documents(), &jobs, project.directory, &files, &owner));
            REQUIRE(Await([&] {
                return transactions.Poll(owner.Documents(), &files, &owner, nullptr, &mutations);
            }));
        };
        REQUIRE(fixture.command.command == EditorWorkspaceViewCommand::ApplySourceReview);
        commit();
        REQUIRE(transactions.Status().feedback == SourceTransactionFeedback::Applied);
        REQUIRE(transactions.Status().audit);
        CHECK(transactions.Status().audit->proposal.digest == review.proposal.Digest());
        CHECK_FALSE(std::filesystem::exists(project.directory / "code.cpp"));
        CHECK(read("renamed.cpp") == "original");
        CHECK_FALSE(std::filesystem::exists(project.directory / "draft.cpp"));
        REQUIRE(owner.DocumentRegistry().Find({DocumentKind::Source, create}));
        fixture.Draw(420);
        fixture.ActivateSourceApply(1, "###source_patch_revert");
        REQUIRE(fixture.command.command == EditorWorkspaceViewCommand::UndoSourceReview);
        commit();
        CHECK(transactions.Status().disposition == SourceReviewDisposition::Reverted);
        CHECK(owner.DocumentRegistry().Find(source.Identity().instance)->key.source == source.Identity().key.source);
        CHECK_FALSE(owner.DocumentRegistry().Find({DocumentKind::Source, create}));
        CHECK_FALSE(std::filesystem::exists(project.directory / "renamed.cpp"));
        CHECK(read("code.cpp") == "original");
        CHECK(read(checkpoint) == stored);
    }

    TEST_CASE("Open file context review keeps current choices when another choice retires", "[editor][agent][gui][source]") {
        TestSupport::SourceProject project;
        constexpr auto originalText = "original context line\n";
        constexpr auto replacementText = "replacement context line\n";
        constexpr auto retainedText = "retained context line\n";
        project.Put(originalText, "changing.cpp");
        project.Put(retainedText, "retained.cpp");
        SourceDocumentService owner{project.directory};
        const auto changing = owner.Open(project.Identity("changing.cpp", 1), project.directory / "changing.cpp").Value();
        const auto retained = owner.Open(project.Identity("retained.cpp", 2), project.directory / "retained.cpp").Value();
        std::vector open{changing, retained};
        LocalAgentFixture fixture{"en-US", [&](PanelContext &context) {
            context.openSourceSnapshots = [&]() -> std::span<const SourceDocumentSnapshot> {
                return open;
            };
        }};
        fixture.Draw(420);
        fixture.OpenModel();
        fixture.Enter("##Endpoint", "http://127.0.0.1:11434");
        fixture.Enter("##Model", "local-test");
        fixture.Enter("##Prompt", "Compare the explicitly selected sources");
        fixture.ToggleTools();
        fixture.Activate("###section_sources");
        fixture.Activate("###context_file_offer");
        fixture.SelectOpenFile(changing);
        fixture.SelectOpenFile(retained);

        bool selectReplacement = false;
        SECTION("a closed tab is no longer an invisible selection") {
            REQUIRE(owner.Close(changing.Identity().instance).HasValue());
            open.erase(open.begin());
        }
        SECTION("a revised open tab requires fresh selection of its new bytes") {
            const auto edited = owner.Edit(changing.Identity().instance, {changing.Revision(), 0, changing.Text().size(), replacementText});
            REQUIRE(edited.HasValue());
            open.front() = edited.Value();
            SECTION("the revised tab is omitted by default") {}
            SECTION("the revised tab can be explicitly selected again") {
                selectReplacement = true;
            }
        }

        const auto picker = fixture.DrawnText();
        CHECK(picker.find("A selected source changed or closed.") != std::string::npos);
        if (selectReplacement)
            fixture.SelectOpenFile(open.front());
        fixture.Activate("###context_files_preview");
        const auto reviewed = fixture.DrawnText();
        CHECK(reviewed.find("retained context line") != std::string::npos);
        CHECK(reviewed.find("original context line") == std::string::npos);
        CHECK((reviewed.find("replacement context line") != std::string::npos) == selectReplacement);
        CHECK(reviewed.find("Review the exact context") != std::string::npos);
        CHECK(owner.Snapshot(retained.Identity().instance).Value().SharesStateWith(retained));
    }

    TEST_CASE("Open file consent can return to the exact selected tabs and amend the review", "[editor][agent][gui][source]") {
        TestSupport::SourceProject project;
        constexpr auto firstPath = "first-choice.cpp";
        constexpr auto lastPath = "last-choice.cpp";
        constexpr auto firstText = "first reviewed source payload";
        constexpr auto lastText = "last reviewed source payload";
        constexpr auto replacementText = "revised last source payload";
        project.Put(firstText, firstPath);
        project.Put(lastText, lastPath);
        SourceDocumentService owner{project.directory};
        const auto first = owner.Open(project.Identity(firstPath, 1), project.directory / firstPath).Value();
        const auto last = owner.Open(project.Identity(lastPath, 6), project.directory / lastPath).Value();
        std::vector open{first};
        for (std::uint64_t index = 2; index < 6; ++index) {
            const auto path = std::format("unselected-{}.cpp", index);
            project.Put("unselected source payload", path.c_str());
            open.push_back(owner.Open(project.Identity(path.c_str(), index), project.directory / path).Value());
        }
        open.push_back(last);

        LocalAgentFixture fixture{"en-US", [&](PanelContext &context) {
            context.openSourceSnapshots = [&]() -> std::span<const SourceDocumentSnapshot> {
                return open;
            };
        }};
        fixture.Draw(420);
        fixture.OpenModel();
        fixture.Enter("##Endpoint", "http://127.0.0.1:11434");
        fixture.Enter("##Model", "local-test");
        fixture.Enter("##Prompt", "Compare the explicitly selected sources");
        fixture.ToggleTools();
        fixture.Activate("###section_sources");
        fixture.Activate("###context_file_offer");
        const auto firstPage = fixture.DrawnText();
        REQUIRE(firstPage.find(firstPath) != std::string::npos);
        REQUIRE(firstPage.find(lastPath) == std::string::npos);
        fixture.SelectOpenFile(first);
        fixture.Activate("###context_file_next");
        const auto lastPage = fixture.DrawnText();
        REQUIRE(lastPage.find(lastPath) != std::string::npos);
        REQUIRE(lastPage.find(firstPath) == std::string::npos);
        fixture.SelectOpenFile(last);
        fixture.Activate("###context_files_preview");
        const auto originalReview = fixture.DrawnText();
        REQUIRE(originalReview.find("Review the exact context") != std::string::npos);
        REQUIRE(originalReview.find(firstText) != std::string::npos);
        REQUIRE(originalReview.find(lastText) != std::string::npos);
        REQUIRE(originalReview.find("unselected source payload") == std::string::npos);

        REQUIRE_FALSE(FindLoggedButton(originalReview, "Back to file selection").empty());
        SECTION("a stale consent preview cannot return its selection") {
            REQUIRE(owner.Close(last.Identity().instance).HasValue());
            open.pop_back();
            fixture.Activate("###context_files_back");
            const auto expired = fixture.DrawnText();
            CHECK(expired.find("The selected context changed or expired.") != std::string::npos);
            CHECK(FindLoggedButton(expired, "Back to file selection").empty());
            CHECK(FindLoggedButton(expired, "Review selected files").empty());
            fixture.Activate("###context_file_offer");
            const auto reopened = fixture.DrawnText();
            CHECK(reopened.find(firstPath) != std::string::npos);
            CHECK(FindLoggedButton(reopened, "Remove from selection").empty());
        }
        SECTION("a current consent can amend its selection") {
            fixture.Activate("###context_files_back");
            const auto returned = fixture.DrawnText();
            REQUIRE(returned.find("Review the exact context") == std::string::npos);
            REQUIRE(returned.find(lastPath) != std::string::npos);
            REQUIRE(returned.find(firstPath) == std::string::npos);
            REQUIRE_FALSE(FindLoggedButton(returned, "Remove from selection").empty());

            bool retired = false;
            bool selectedReplacement = false;
            SECTION("explicit removal amends only that choice") {
                auto *chat = fixture.ChatWindow();
                REQUIRE(chat);
                const auto row = std::format("1/{:x}/{:x}", last.Identity().instance.Value(), last.Revision());
                ImGui::FocusWindow(chat);
                ImGui::ActivateItemByID(ImHashStr("###context_file_remove", 0, chat->GetID(row.c_str())));
                fixture.Draw(420);
                REQUIRE_FALSE(FindLoggedButton(fixture.DrawnText(), "Select file").empty());
            }
            SECTION("a closed tab cannot be reviewed again") {
                REQUIRE(owner.Close(last.Identity().instance).HasValue());
                open.pop_back();
                retired = true;
            }
            SECTION("a changed tab requires an explicit new choice") {
                const auto revised = owner.Edit(last.Identity().instance, {last.Revision(), 0, last.Text().size(), replacementText});
                REQUIRE(revised.HasValue());
                open.back() = revised.Value();
                retired = true;
                const auto changed = fixture.DrawnText();
                REQUIRE_FALSE(FindLoggedButton(changed, "Select file").empty());
                REQUIRE(FindLoggedButton(changed, "Remove from selection").empty());
                SECTION("the revised bytes remain omitted by default") {}
                SECTION("the newly selected revision can be reviewed") {
                    fixture.SelectOpenFile(open.back());
                    selectedReplacement = true;
                }
            }

            const auto picker = fixture.DrawnText();
            CHECK((picker.find("A selected source changed or closed.") != std::string::npos) == retired);
            fixture.Activate("###context_files_preview");
            const auto amendedReview = fixture.DrawnText();
            CHECK(amendedReview.find("Review the exact context") != std::string::npos);
            CHECK(amendedReview.find(firstText) != std::string::npos);
            CHECK(amendedReview.find(lastText) == std::string::npos);
            CHECK(amendedReview.find("unselected source payload") == std::string::npos);
            CHECK((amendedReview.find(replacementText) != std::string::npos) == selectedReplacement);
        }
        CHECK(fixture.command.command == EditorWorkspaceViewCommand::None);
        CHECK(owner.Snapshot(first.Identity().instance).Value().SharesStateWith(first));
    }

    TEST_CASE("Queued keyboard selection belongs to the displayed open source revision", "[editor][agent][gui][source]") {
        const auto selectFresh = GENERATE(false, true);
        CAPTURE(selectFresh);
        TestSupport::SourceProject project;
        project.Put("positive context\n", "retained.cpp");
        project.Put("original source context\n", "changing.cpp");
        SourceDocumentService owner{project.directory};
        const auto retained = owner.Open(project.Identity("retained.cpp", 1), project.directory / "retained.cpp").Value();
        const auto changing = owner.Open(project.Identity("changing.cpp", 2), project.directory / "changing.cpp").Value();
        std::array open{retained, changing};
        LocalAgentFixture fixture{"en-US", [&](PanelContext &context) {
            context.openSourceSnapshots = [&]() -> std::span<const SourceDocumentSnapshot> {
                return open;
            };
        }};
        fixture.Draw(420);
        fixture.OpenModel();
        fixture.Enter("##Endpoint", "http://127.0.0.1:11434");
        fixture.Enter("##Model", "local-test");
        fixture.Enter("##Prompt", "Compare the explicitly selected sources");
        fixture.ToggleTools();
        fixture.Activate("###section_sources");
        fixture.Activate("###context_file_offer");
        const auto initial = fixture.DrawnText();
        REQUIRE(initial.find("retained.cpp") != std::string::npos);
        REQUIRE(initial.find("changing.cpp") != std::string::npos);
        REQUIRE_FALSE(FindLoggedButton(initial, "Select file").empty());

        const auto press = [&](const ImGuiKey key) {
            ImGui::GetIO().AddKeyEvent(key, true);
            fixture.Draw(420);
            ImGui::GetIO().AddKeyEvent(key, false);
            fixture.Draw(420);
            fixture.Draw(420);
        };
        const auto focusPrevious = [&](const char *anchor, const int steps) {
            auto *chat = fixture.ChatWindow();
            REQUIRE(chat);
            const auto anchorId = chat->GetID(anchor);
            ImGui::ClearActiveID();
            ImGui::FocusWindow(chat);
            ImGui::SetFocusID(anchorId, chat);
            ImGui::SetNavCursorVisible(true);
            fixture.Draw(420);
            auto &io = ImGui::GetIO();
            io.AddKeyEvent(ImGuiMod_Shift, true);
            for (int step = 0; step < steps; ++step)
                press(ImGuiKey_Tab);
            io.AddKeyEvent(ImGuiMod_Shift, false);
            fixture.Draw(420);
            const auto *context = ImGui::GetCurrentContext();
            REQUIRE(context->NavWindow == chat);
            REQUIRE(context->NavIdIsAlive);
            REQUIRE(context->NavId != anchorId);
        };
        focusPrevious("###context_cancel", 2);
        press(ImGuiKey_Enter);
        REQUIRE_FALSE(FindLoggedButton(fixture.DrawnText(), "Remove from selection").empty());

        focusPrevious("###context_files_preview", 1);
        const auto revised =
            owner.Edit(changing.Identity().instance, {changing.Revision(), 0, changing.Text().size(), "new source context\n"});
        REQUIRE(revised.HasValue());
        REQUIRE(revised.Value().Identity() == changing.Identity());
        REQUIRE(revised.Value().Revision() > changing.Revision());
        open[1] = revised.Value();
        if (selectFresh) {
            fixture.Draw(420);
            focusPrevious("###context_files_preview", 1);
        }
        press(ImGuiKey_Enter);

        fixture.Activate("###context_files_preview");
        const auto review = fixture.DrawnText();
        CHECK(review.find("Review the exact context") != std::string::npos);
        CHECK(review.find("positive context") != std::string::npos);
        CHECK(review.find("original source context") == std::string::npos);
        CHECK((review.find("new source context") != std::string::npos) == selectFresh);
        CHECK(fixture.command.command == EditorWorkspaceViewCommand::None);
        CHECK(owner.Snapshot(retained.Identity().instance).Value().SharesStateWith(retained));
        CHECK(owner.Snapshot(changing.Identity().instance).Value().SharesStateWith(revised.Value()));
    }

    TEST_CASE("Structural review requires the exact destination set", "[editor][agent][source]") {
        using namespace Proposals;
        TestSupport::SourceProject project;
        project.Put("base");
        REQUIRE(std::filesystem::create_directory(project.directory / "src"));
        SourceDocumentService owner{project.directory};
        const auto source = owner.Open(project.Identity(), project.directory / "code.cpp").Value();
        const EditorLocalAgentPatchSource offered{{source}, "test", 1};
        constexpr auto reply = R"({"version":1,"files":[{"kind":"create","path":"src/new.cpp","text":"new"},
            {"kind":"rename","path":"code.cpp","destination":"src/renamed.cpp","hunks":[]}]})";
        NativeDurableFileSystem files;
        CancellationSource stop;
        auto paths = std::vector{SourceDocumentId::Parse("src/new.cpp").Value(), SourceDocumentId::Parse("src/renamed.cpp").Value()};
        auto expected = std::optional<ErrorCode>{};
        SECTION("a destination is omitted") {
            paths.pop_back();
            expected = Errors::PolicyDenied.code;
        }
        SECTION("a destination is not in the proposal") {
            paths.push_back(SourceDocumentId::Parse("src/unrelated.cpp").Value());
            expected = Errors::PolicyDenied.code;
        }
        SECTION("destination inspection was cancelled") {
            stop.RequestCancellation();
            expected = SourceDocumentErrors::Cancelled.code;
        }
        bool collision = false;
        SECTION("a destination is occupied") {
            project.Put("existing", "src/new.cpp");
            collision = true;
        }
        const EditorPatchReviewFiles destinations{paths, project.directory, files, stop.Token()};
        const auto result = PrepareEditorLocalPatchReview(reply, offered, "workspace", 1, &destinations);
        if (expected) {
            REQUIRE(result.HasError());
            CHECK(result.ErrorValue().code.Value() == expected->Value());
        } else {
            REQUIRE(result.HasValue());
            REQUIRE(result.Value().plan->entries.size() == 2);
            CHECK(std::holds_alternative<FilePreview>(result.Value().plan->entries[0]));
            REQUIRE(std::holds_alternative<PlanConflict>(result.Value().plan->entries[1]));
            CHECK(std::get<PlanConflict>(result.Value().plan->entries[1]).reason == PlanConflictReason::DestinationOccupied);
        }
        CHECK(owner.Snapshot(source.Identity().instance).Value().SharesStateWith(source));
        CHECK(std::filesystem::exists(project.directory / "src/new.cpp") == collision);
        CHECK_FALSE(std::filesystem::exists(project.directory / "src/renamed.cpp"));
        CHECK_FALSE(std::filesystem::exists(project.directory / "src/unrelated.cpp"));
    }

    TEST_CASE("A source plan reads only the offered files used by the proposal", "[editor][agent][source]") {
        struct Files final : TestSupport::NativePublicationFiles {
            mutable std::vector<std::filesystem::path> observed;

            Result<std::optional<FileEntryInfo>> InspectEntry(const std::filesystem::path &path) const override {
                observed.push_back(path.filename());
                return native.InspectEntry(path);
            }
        } files;

        TestSupport::SourceProject project;
        project.Put("base", "review.cpp");
        project.Put("base", "unused.cpp");
        SourceDocumentService owner{project.directory};
        const auto reviewed = owner.Open(project.Identity("review.cpp", 1), project.directory / "review.cpp").Value();
        const auto unused = owner.Open(project.Identity("unused.cpp", 2), project.directory / "unused.cpp").Value();
        project.Put("user", "unused.cpp");
        const EditorLocalAgentPatchSource offered{{reviewed, unused}, "test", 1};
        const EditorPatchReviewFiles scope{{}, project.directory, files, {}};
        const auto result = PrepareEditorLocalPatchReview(
            R"({"version":1,"files":[{"kind":"edit","path":"review.cpp","hunks":[{"offset":0,"before":"base","after":"next"}]}]})", offered,
            "workspace", 1, &scope);
        REQUIRE(result.HasValue());
        REQUIRE(result.Value().plan->entries.size() == 1);
        const auto *planned = std::get_if<Proposals::FilePreview>(&result.Value().plan->entries.front());
        REQUIRE(planned);
        CHECK(planned->after == "next");
        REQUIRE_FALSE(files.observed.empty());
        CHECK(std::ranges::all_of(files.observed, [](const auto &name) {
            return name == "review.cpp";
        }));
        CHECK(reviewed.IsCurrent());
        CHECK(unused.IsCurrent());
    }

    TEST_CASE("Chat reviews a structural group only after every destination is explicitly selected", "[.][chat-http]") {
        const auto *endpoint = std::getenv("HORO_MODEL_TEST_ENDPOINT");
        REQUIRE(endpoint);
        TestSupport::SourceProject project;
        project.Put("int value = 1;\n");
        REQUIRE(std::filesystem::create_directory(project.directory / "src"));
        SourceDocumentService owner{project.directory};
        const auto source = owner.Open(project.Identity(), project.directory / "code.cpp").Value();
        const std::array sources{source};
        std::size_t openedReviews{};
        LocalAgentFixture fixture{"en-US", [&](PanelContext &panel) {
            panel.projectFileRoot = &project.directory;
            panel.openSourceSnapshots = [&] {
                return std::span<const SourceDocumentSnapshot>{sources};
            };
            panel.requestSourceReview = [&](const auto &, const auto &, auto, auto &) {
                ++openedReviews;
                return true;
            };
        }};
        fixture.Draw(420);
        fixture.OpenModel();
        fixture.Enter("##Endpoint", endpoint);
        fixture.Enter("##Model", "editor-structural-patch");
        fixture.Enter("##Prompt", "Propose a new file and rename the attached one");
        fixture.ToggleTools();
        fixture.Activate("###section_sources");
        fixture.Activate("###context_file_offer");
        fixture.SelectOpenFile(source);
        fixture.Activate("###context_files_preview");
        fixture.Activate("###context_approve");
        // A streamed draft can already name both destinations while the initial plan is still pending.
        const auto unselected = fixture.gui.localization.Get("editor", "workspace.local_agent.source_patch_invalid");
        REQUIRE(Await([&] {
            const auto response = fixture.DrawnText();
            return response.find("src/renamed.cpp") != std::string::npos && response.find(unselected) != std::string::npos;
        }));
        CHECK(fixture.DrawnText().find("Awaiting review") == std::string::npos);

        bool external = false;
        SECTION("the saved source is unchanged") {}
        SECTION("the source changed externally before structural review") {
            project.Put("int value = 2;\n");
            external = true;
        }
        fixture.Enter("##PatchDestination", "src/new.cpp");
        fixture.Activate("###source_patch_destination_add");
        fixture.Enter("##PatchDestination", "src/new.cpp");
        fixture.Activate("###source_patch_destination_add");
        const auto selected = fixture.DrawnText();
        const auto firstRemoval = selected.find("Remove destination");
        REQUIRE(firstRemoval != std::string::npos);
        CHECK(selected.find("Remove destination", firstRemoval + 1) == std::string::npos);
        fixture.Enter("##PatchDestination", "src/renamed.cpp");
        fixture.Activate("###source_patch_destination_review");
        std::string review;
        const auto ready = Await([&] {
            review = fixture.DrawnText(350);
            const auto first = review.find("Awaiting review");
            return first != std::string::npos && review.find("Awaiting review", first + 1) != std::string::npos;
        });
        CAPTURE(external, review);
        REQUIRE(ready);
        CHECK(review.find("New file") != std::string::npos);
        CHECK(review.find("Rename file") != std::string::npos);
        CHECK(review.find("src/new.cpp") != std::string::npos);
        CHECK(review.find("src/renamed.cpp") != std::string::npos);
        CHECK((review.find("The original source changed on disk.") != std::string::npos) == external);
        REQUIRE(fixture.ChatWindow());
        ImGui::ActivateItemByID(ImHashStr("###source_patch_accept_file", 0, fixture.ChatWindow()->GetID(0)));
        fixture.Draw(350);
        CHECK((fixture.DrawnText(350).find("Accepted") != std::string::npos) == !external);
        if (external) {
            ImGui::ActivateItemByID(ImHashStr("###source_patch_accept_file", 0, fixture.ChatWindow()->GetID(1)));
            fixture.Draw(350);
            CHECK(fixture.DrawnText(350).find("Accepted") != std::string::npos);
        }
        CHECK(fixture.command.command == EditorWorkspaceViewCommand::None);
        CHECK(owner.Snapshot(source.Identity().instance).Value().SharesStateWith(source));
        CHECK(std::filesystem::is_regular_file(project.directory / "code.cpp"));
        std::ifstream disk{project.directory / "code.cpp"};
        CHECK(std::string(std::istreambuf_iterator<char>{disk}, {}) == (external ? "int value = 2;\n" : "int value = 1;\n"));
        CHECK_FALSE(std::filesystem::exists(project.directory / "src/new.cpp"));
        CHECK_FALSE(std::filesystem::exists(project.directory / "src/renamed.cpp"));
        if (!external) {
            REQUIRE(owner.Edit(source.Identity().instance, {source.Revision(), 12, 1, "3"}).HasValue());
            CHECK(fixture.DrawnText(350).find("The source changed after this request.") != std::string::npos);
        }
        ImGui::ActivateItemByID(ImHashStr("###source_patch_review", 0, fixture.ChatWindow()->GetID(0)));
        fixture.Draw(350);
        CHECK(openedReviews == 0);
    }

    TEST_CASE("The file picker sends the selected sources and routes each returned card", "[.][chat-http]") {
        const auto *endpoint = std::getenv("HORO_MODEL_TEST_ENDPOINT");
        REQUIRE(endpoint);
        TestSupport::SourceProject project;
        constexpr auto longPath = "two_very_long_source_name_for_a_narrow_review_card_in_the_local_agent_panel.cpp";
        project.Put("one\n", "one.cpp");
        project.Put("two\n", longPath);
        SourceDocumentService owner{project.directory};
        const auto one = owner.Open(project.Identity("one.cpp", 1), project.directory / "one.cpp").Value();
        const auto two = owner.Open(project.Identity(longPath, 2), project.directory / longPath).Value();
        const std::array open{one, two};
        std::vector<DocumentInstanceId> selections;
        SourceReviewTransactions transactions;
        const auto configure = [&](PanelContext &context) {
            context.projectFileRoot = &project.directory;
            context.openSourceSnapshots = [&]() -> std::span<const SourceDocumentSnapshot> {
                return open;
            };
            context.requestSourceReview = [&](const Proposals::ChangeSet &proposal, const Proposals::WorkspaceEditPlan &plan,
                                              const std::size_t operation, EditorWorkspaceViewCommandData &) {
                const auto overlay = SourceReviewOverlay::Capture(proposal, plan, operation);
                REQUIRE(overlay.HasValue());
                selections.push_back(overlay.Value().Source().Identity().instance);
                return true;
            };
            context.requestSourceReviewApply = [](const auto &decisions, const auto &policy, const auto &plan, const auto &lifetime,
                                                  auto &command) {
                return QueueSourceReviewApplication("layout-test", decisions, policy, plan, lifetime, command);
            };
            context.requestSourceReviewUndo = [&](const auto &lifetime, auto &command) {
                return QueueSourceReviewUndo(transactions, lifetime, command);
            };
            context.sourceReviewTransaction = [&] {
                return transactions.Status();
            };
        };
        LocalAgentFixture fixture{"en-US", configure};
        JobSystem sourceJobs{JobSystemConfig{.workerCount = 1, .ioWorkerCount = 1}};
        fixture.Draw(420);
        fixture.OpenModel();
        fixture.Enter("##Endpoint", endpoint);
        fixture.Enter("##Model", "editor-multi-inline-patch");
        fixture.Enter("##Prompt", "Propose two source edits");
        fixture.ToggleTools();
        fixture.Activate("###section_sources");
        fixture.Activate("###context_file_offer");
        const auto select = [&](const ImGuiID seed, const char *id) {
            ImGui::FocusWindow(fixture.ChatWindow());
            ImGui::ActivateItemByID(ImHashStr(id, 0, seed));
            fixture.Draw(420);
        };
        const auto activateByKeyboard = [&](const ImGuiID id) {
            auto *chat = fixture.ChatWindow();
            REQUIRE(chat);
            ImGui::ClearActiveID();
            ImGui::FocusWindow(chat);
            ImGui::SetNavID(id, ImGuiNavLayer_Main, chat->NavRootFocusScopeId, {});
            ImGui::SetNavCursorVisible(true);
            auto &io = ImGui::GetIO();
            io.AddKeyEvent(ImGuiKey_Enter, true);
            fixture.Draw(350);
            io.AddKeyEvent(ImGuiKey_Enter, false);
            fixture.Draw(350);
        };
        fixture.SelectOpenFile(two);
        fixture.SelectOpenFile(one);
        fixture.Activate("###context_files_preview");
        REQUIRE(fixture.DrawnText().find(longPath) != std::string::npos);
        fixture.Activate("###context_approve");
        REQUIRE(Await([&] {
            const auto response = fixture.DrawnText();
            const auto first = response.find("Awaiting review");
            return first != std::string::npos && response.find("Awaiting review", first + 1) != std::string::npos;
        }));
        fixture.Draw(350);
        const auto narrow = fixture.DrawnText(350);
        REQUIRE(fixture.ChatWindow());
        CHECK(fixture.ChatWindow()->ContentSizeIdeal.x <= fixture.ChatWindow()->InnerRect.GetWidth());
        CHECK(narrow.find(longPath) != std::string::npos);
        Theme::ApplyUiScale(150, 1.0F);
        INFO("Review cards at increased scale");
        activateByKeyboard(ImHashStr("###source_patch_review", 0, fixture.ChatWindow()->GetID(1)));
        activateByKeyboard(ImHashStr("###source_patch_review", 0, fixture.ChatWindow()->GetID(0)));
        Theme::ApplyUiScale(100, 1.0F);
        CHECK(selections == std::vector{two.Identity().instance, one.Identity().instance});
        select(fixture.ChatWindow()->GetID(0), "###source_patch_hunks");
        CHECK(fixture.DrawnText().find("Change 1/2") != std::string::npos);
        select(fixture.ChatWindow()->GetID(0), "###source_patch_next_hunk");
        CHECK(fixture.DrawnText().find("Change 2/2") != std::string::npos);
        const auto hunkSeed = [&](const int index) {
            return ImHashData(&index, sizeof index, fixture.ChatWindow()->GetID(0));
        };
        select(hunkSeed(1), "###source_patch_accept_hunk");
        CHECK(fixture.DrawnText().find("Mixed decisions") != std::string::npos);
        fixture.Activate("###source_patch_undo");
        CHECK(fixture.DrawnText().find("Mixed decisions") == std::string::npos);
        select(fixture.ChatWindow()->GetID(0), "###source_patch_accept_file");
        CHECK(fixture.DrawnText().find("Accepted") != std::string::npos);
        fixture.Activate("###source_patch_reject");
        CHECK(fixture.DrawnText().find("Rejected") != std::string::npos);
        select(fixture.ChatWindow()->GetID(0), "###source_patch_review");
        CHECK(selections.size() == 2);
        fixture.Activate("###source_patch_undo");
        CHECK(fixture.DrawnText().find("Accepted") != std::string::npos);
        fixture.Activate("###source_patch_checkpoint_save");
        REQUIRE(Await([&] {
            return fixture.DrawnText().find("Source review saved in this project.") != std::string::npos;
        }));
        const auto priorWorkspaceApply = fixture.SourceApplyId(6);
        fixture.panels.DetachAll();
        PanelContext next{.dataBus = fixture.gui.editorEvents,
                          .inputRouter = &fixture.gui.input,
                          .workspaceInputContext = &fixture.workspace,
                          .projectIdentity = "layout-test"};
        configure(next);
        fixture.panels.AttachAll(next);
        CHECK(fixture.DrawnText().find("Accepted") == std::string::npos);
        fixture.ToggleTools();
        fixture.Activate("###source_patch_checkpoint_load");
        REQUIRE(Await([&] {
            return fixture.DrawnText().find("Saved source review restored.") != std::string::npos;
        }));
        CHECK(fixture.DrawnText().find("Accepted") != std::string::npos);
        CHECK(one.IsCurrent());
        CHECK(two.IsCurrent());
        activateByKeyboard(priorWorkspaceApply);
        REQUIRE(fixture.command.command == EditorWorkspaceViewCommand::None);
        const auto previousApply = fixture.SourceApplyId(7);
        select(fixture.ChatWindow()->GetID(0), "###source_patch_hunks");
        select(hunkSeed(0), "###source_patch_reject_hunk");
        select(fixture.ChatWindow()->GetID(1), "###source_patch_accept_file");
        activateByKeyboard(previousApply);
        REQUIRE(fixture.command.command == EditorWorkspaceViewCommand::None);
        Theme::ApplyUiScale(150, 1.0F);
        INFO("Apply at increased scale");
        activateByKeyboard(fixture.SourceApplyId(9));
        Theme::ApplyUiScale(100, 1.0F);
        REQUIRE(fixture.command.command == EditorWorkspaceViewCommand::ApplySourceReview);
        CHECK(one.IsCurrent());
        CHECK(two.IsCurrent());
        REQUIRE(ProcessSourceReviewCommand(transactions, std::exchange(fixture.command, {}), owner, &sourceJobs, project.directory,
                                           &fixture.files));
        CHECK(fixture.DrawnText().find("Preparing accepted source changes") != std::string::npos);
        CHECK(one.IsCurrent());
        CHECK(two.IsCurrent());
        REQUIRE(Await([&] {
            return transactions.Poll(owner, &fixture.files);
        }));
        CHECK(fixture.DrawnText().find("Accepted changes applied to the open files.") != std::string::npos);
        const auto appliedOne = owner.Snapshot(one.Identity().instance).Value();
        const auto appliedTwo = owner.Snapshot(two.Identity().instance).Value();
        CHECK(appliedOne.Text() == "onE\n");
        CHECK(appliedTwo.Text() == "new two\n");
        CHECK(appliedOne.Dirty());
        CHECK(appliedTwo.Dirty());
        const auto audit = transactions.Status().audit;
        REQUIRE(audit);
        CHECK(fixture.DrawnText().find("Last applied proposal") != std::string::npos);
        REQUIRE(audit->choices.size() == 2);
        CHECK(audit->choices[0] == std::vector{Proposals::ReviewState::Rejected, Proposals::ReviewState::Accepted});
        CHECK(audit->choices[1] == std::vector{Proposals::ReviewState::Accepted});
        REQUIRE(audit->revisions.size() == 2);
        CHECK(audit->revisions[0].file == 0);
        CHECK(audit->revisions[0].before == one.Revision());
        CHECK(audit->revisions[0].after == appliedOne.Revision());
        CHECK(audit->revisions[1].file == 1);
        CHECK(audit->revisions[1].before == two.Revision());
        CHECK(audit->revisions[1].after == appliedTwo.Revision());
        const auto redacted = Proposals::EncodeAudit(audit->proposal);
        REQUIRE(redacted.HasValue());
        CHECK(redacted.Value().find("one.cpp") == std::string::npos);
        CHECK(redacted.Value().find("new two") == std::string::npos);
        CHECK(redacted.Value().find("ollama") == std::string::npos);
        SourceDocumentService disk(project.directory);
        CHECK(disk.Open(project.Identity("one.cpp", 1), project.directory / "one.cpp").Value().Text() == one.Text());
        CHECK(disk.Open(project.Identity(longPath, 2), project.directory / longPath).Value().Text() == two.Text());
        fixture.ActivateSourceApply(1, "###source_patch_revert");
        REQUIRE(fixture.command.command == EditorWorkspaceViewCommand::UndoSourceReview);
        fixture.panels.DetachAll();
        REQUIRE(ProcessSourceReviewCommand(transactions, std::exchange(fixture.command, {}), owner, &sourceJobs, project.directory,
                                           &fixture.files));
        CHECK(transactions.Status().feedback == Proposals::SourceTransactionFeedback::Cancelled);
        CHECK(appliedOne.IsCurrent());
        CHECK(appliedTwo.IsCurrent());
        fixture.panels.AttachAll(next);
        CHECK(fixture.DrawnText().find("The source review action was cancelled.") != std::string::npos);
        SECTION("Saving admits validation and group undo changes only the buffers") {
            REQUIRE(owner.Save({one.Identity().instance, appliedOne.Revision(), {}}, fixture.files).HasValue());
            CHECK(transactions.CaptureSavedReview(owner).HasError());
            REQUIRE(owner.Save({two.Identity().instance, appliedTwo.Revision(), {}}, fixture.files).HasValue());
            const auto saved = transactions.CaptureSavedReview(owner);
            REQUIRE(saved.HasValue());
            REQUIRE(saved.Value().VerifyDisk(project.directory, fixture.files, CancellationToken{}).HasValue());
            fixture.ActivateSourceApply(2, "###source_patch_revert");
            REQUIRE(fixture.command.command == EditorWorkspaceViewCommand::UndoSourceReview);
            REQUIRE(ProcessSourceReviewCommand(transactions, std::exchange(fixture.command, {}), owner, &sourceJobs, project.directory,
                                               &fixture.files));
            CHECK(transactions.Status().disposition == Proposals::SourceReviewDisposition::Reverted);
            const auto undoneOne = owner.Snapshot(one.Identity().instance).Value();
            const auto undoneTwo = owner.Snapshot(two.Identity().instance).Value();
            CHECK(undoneOne.Text() == one.Text());
            CHECK(undoneTwo.Text() == two.Text());
            CHECK(undoneOne.Dirty());
            CHECK(undoneTwo.Dirty());
            SourceDocumentService savedDisk(project.directory);
            CHECK(savedDisk.Open(project.Identity("one.cpp", 1), project.directory / "one.cpp").Value().Text() == appliedOne.Text());
            CHECK(savedDisk.Open(project.Identity(longPath, 2), project.directory / longPath).Value().Text() == appliedTwo.Text());
        }
        SECTION("A new explicit group undo reverts the unsaved workspace transaction") {
            fixture.ActivateSourceApply(2, "###source_patch_revert");
            REQUIRE(fixture.command.command == EditorWorkspaceViewCommand::UndoSourceReview);
            REQUIRE(ProcessSourceReviewCommand(transactions, std::exchange(fixture.command, {}), owner, &sourceJobs, project.directory,
                                               &fixture.files));
            CHECK(fixture.DrawnText().find("Applied changes were undone together.") != std::string::npos);
            CHECK_FALSE(transactions.Status().canUndo);
            CHECK(transactions.Status().audit == audit);
            CHECK(owner.Snapshot(one.Identity().instance).Value().Text() == one.Text());
            CHECK(owner.Snapshot(two.Identity().instance).Value().Text() == two.Text());
        }
    }
}  // namespace
