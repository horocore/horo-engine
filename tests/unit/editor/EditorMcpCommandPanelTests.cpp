#include "../../../apps/HoroEditor/app/EditorMcpCommandPanel.h"
#include "../mcp/McpAuthorizationTestSupport.h"
#include "EditorMcpWorkspaceHost.h"
#include "EditorSourceCommandEndpoint.h"
#include "EditorWorkspaceController.h"
#include "EditorWorkspaceViewModel.h"
#include "Horo/Editor/IWorkspacePanel.h"
#include "Horo/Platform/ExternalProcess.h"
#include "helpers/editor_ui/HeadlessEditorGuiFixture.h"

#include <filesystem>
#include <future>
#include <imgui_internal.h>
#include <nlohmann/json.hpp>
#include <regex>
#include <thread>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;

    struct CommandPanelFixture {
        Editor::Tests::EditorGuiContextFixture gui;
        EditorWorkspaceViewModel model;
        EditorWorkspaceViewCommandData command;
        std::vector<std::string> presented;
        std::shared_ptr<const EditorSourceCommandEndpoint> source;
        EditorMcpWorkspaceHost host{std::make_shared<Mcp::Test::Entropy>()};
        std::shared_ptr<EditorMcpCommandPanel> panel{MakeEditorMcpCommandPanel(host)};

        explicit CommandPanelFixture(const std::string &locale, EditorWorkspaceController *workspace = nullptr) {
            ImGui::GetIO().IniFilename = nullptr;
            ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
            const auto catalog = std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor" / (locale + ".json");
            REQUIRE(gui.localization.LoadCatalogFile(catalog));
            REQUIRE(gui.localization.Prepare(LocaleTag{locale}));
            REQUIRE(gui.localization.ActivatePrepared());
            REQUIRE(host.Attach({.projectIdentity = "command-panel-project", .bind = [this, workspace](const std::uint64_t revision) {
                if (workspace)
                    return EditorWorkspaceCommandEndpoints{.inspection = workspace->BindSceneInspection("command-panel-project", revision)};
                source = std::make_shared<EditorSourceCommandEndpoint>(
                    EditorSourceCommandEndpoint{"command-panel-project", revision, std::this_thread::get_id(),
                                                [this](const SourceDocumentId &path, std::optional<EditorSourceCommandPosition>,
                                                       const auto &) {
                    presented.push_back(path.Value());
                    return Result<void>::Success();
                }});
                return EditorWorkspaceCommandEndpoints{.source = source};
            }, .revoke = [this, workspace] {
                if (workspace)
                    workspace->RevokeWorkspaceCommands();
                source.reset();
            }}).HasValue());
            PanelContext context{.dataBus = gui.editorEvents, .inputRouter = &gui.input, .projectIdentity = "command-panel-project"};
            panel->OnAttach(context);
        }

        ~CommandPanelFixture() {
            panel->OnDetach();
        }

        void Tick() {
            REQUIRE(host.PumpWorkspaceCommands().HasValue());
            panel->Pump();
        }

        std::string Draw(const bool capture = false) {
            Tick();
            gui.imgui.BeginFrame();
            ImGui::SetNextWindowPos({0, 0});
            ImGui::SetNextWindowSize({420, 700});
            ImGui::Begin("Command panel fixture", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
            if (capture)
                ImGui::LogToBuffer();
            panel->DrawPanel(ImGui::GetCursorScreenPos(), ImGui::GetContentRegionAvail(), model, command, gui.context);
            std::string drawn;
            if (capture) {
                drawn = ImGui::GetCurrentContext()->LogBuffer.c_str();
                ImGui::LogFinish();
            }
            ImGui::End();
            gui.imgui.EndFrame();
            return drawn;
        }

        void Activate(const char *label, const bool text = false) {
            ImGuiWindow *child{};
            for (auto *window : ImGui::GetCurrentContext()->Windows)
                if (window->Active && window->ParentWindow &&
                    std::string_view{window->Name}.find("##McpCommands") != std::string_view::npos)
                    child = window;
            REQUIRE(child);
            ImGui::FocusWindow(child);
            ImGui::ActivateItemByID(child->GetID(label));
            if (text)
                ImGui::GetCurrentContext()->NavNextActivateFlags = ImGuiActivateFlags_PreferInput;
            Draw();
        }
    };

    TEST_CASE("The editor command panel approves only the visible request", "[editor][mcp][gui]") {
        CommandPanelFixture fixture{"en-US"};
        CHECK(fixture.Draw(true).find("Enable source navigation") != std::string::npos);
        CHECK_FALSE(fixture.host.ActiveSession());
        fixture.Activate("###open_source");
        REQUIRE(fixture.host.ActiveSession());
        fixture.Activate("editor.source.open");
        fixture.Activate("##CommandArguments", true);
        ImGui::GetIO().AddInputCharactersUTF8(R"({"path":"gameplay/main.cpp"})");
        fixture.Draw();
        fixture.Activate("###review");
        const auto review = fixture.Draw(true);
        CHECK(review.find("gameplay/main.cpp") != std::string::npos);
        CHECK(fixture.presented.empty());

        fixture.Activate("###deny");
        CHECK(fixture.Draw(true).find("Approval denied.") != std::string::npos);
        CHECK(fixture.presented.empty());
        fixture.Activate("###review");
        fixture.panel->OnPresentationHidden(fixture.command);
        CHECK(fixture.Draw(true).find("Approve once") == std::string::npos);
        CHECK(fixture.presented.empty());

        fixture.Activate("###review");
        fixture.Activate("###approve");
        CHECK(fixture.Draw(true).find("Command response received.") != std::string::npos);
        CHECK(fixture.presented == std::vector<std::string>{"gameplay/main.cpp"});
        fixture.Activate("###close");
        CHECK_FALSE(fixture.host.ActiveSession());
        CHECK_FALSE(fixture.source);
    }

    TEST_CASE("The MCP command panel uses the Turkish catalog", "[editor][mcp][gui]") {
        CommandPanelFixture fixture{"tr-TR"};
        CHECK(fixture.Draw(true).find("CTest komutlarını etkinleştir") != std::string::npos);
        CHECK_FALSE(fixture.host.ActiveSession());
    }

#if defined(HORO_TEST_WORKSPACE_CLI)
    namespace {
        using Json = nlohmann::json;
        using CliJob = std::future<std::pair<Result<ExternalProcessResult>, std::string>>;

        /** @brief Starts the real terminal executable on a separate lane while the editor pumps frames. */
        auto InvokeWorkspaceCli(std::vector<std::string> arguments) {
            return std::async(std::launch::async, [arguments = std::move(arguments)] {
                NativeExternalProcessRunner runner;
                std::string output;
                const auto result = runner.Run({.executable = HORO_TEST_WORKSPACE_CLI,
                                                .arguments = arguments,
                                                .workingDirectory = std::filesystem::path{HORO_TEST_WORKSPACE_CLI}.parent_path(),
                                                .timeout = std::chrono::seconds(12),
                                                .onOutput =
                                                    [&output](ProcessOutputLine line) {
                    if (line.stream == ProcessOutputStream::StandardOutput)
                        output += line.text;
                }},
                                               {});
                return std::pair{result, output};
            });
        }

        /** @brief Drives owner updates without drawing the panel until the native invocation finishes. */
        Json FinishWorkspaceCli(CommandPanelFixture &fixture, CliJob &job, const int expectedExit = 0) {
            while (job.wait_for(std::chrono::milliseconds(10)) != std::future_status::ready)
                fixture.Tick();
            const auto [process, output] = job.get();
            INFO(output);
            REQUIRE(process.HasValue());
            REQUIRE(process.Value().exitCode == expectedExit);
            fixture.Tick();
            return Json::parse(output);
        }

        /** @brief Extracts the response carried by the existing scalar CLI envelope. */
        Json ReadWorkspaceCliResult(CommandPanelFixture &fixture, CliJob &job) {
            return Json::parse(FinishWorkspaceCli(fixture, job).at("result").at("result").get<std::string>());
        }

        /** @brief Waits for an actual GUI approval prompt before exercising a decision. */
        bool WaitForReview(CommandPanelFixture &fixture, CliJob &job) {
            while (job.wait_for(std::chrono::milliseconds(10)) != std::future_status::ready)
                if (fixture.Draw(true).find("CLI review") != std::string::npos)
                    return true;
            return false;
        }
    }  // namespace

    TEST_CASE("Native CLI reads unsaved Scene and stages one GUI-approved undo transaction", "[editor][mcp][gui][live-workspace]") {
        Runtime::RuntimeSceneService scenes;
        CancellationSource process;
        EditorWorkspaceDependencies dependencies;
        dependencies.world.documentSessionOwner = Assets::AssetId::FromBytes({1});
        EditorWorkspaceController workspace{"command-panel-project", scenes, {}, dependencies};
        REQUIRE(scenes.Startup(process.Token()).HasValue());
        const auto synchronizeViewport = [&](const std::uint64_t frameNumber) {
            const Runtime::FrameContext frame{frameNumber, {}, 0.0, 0, {}, false, process.Token()};
            REQUIRE(scenes.OnPhase(Runtime::RuntimePhase::CommitDeferredLifecycleChanges, frame).HasValue());
            workspace.SynchronizeRuntimeScenePreview();
        };
        synchronizeViewport(1);
        CommandPanelFixture fixture{"en-US", &workspace};
        REQUIRE(workspace.ViewModel().objects.size() == 1);
        const auto original = workspace.ViewModel().objects.front();
        auto edited = original.localTransform;
        edited.translation.x += 3.0F;
        workspace.ProcessCommand(
            {.command = EditorWorkspaceViewCommand::CommitObjectTransform, .objectPayload = original.id, .transformPayload = edited});
        REQUIRE(workspace.ViewModel().isDirty);

        fixture.Draw();
        fixture.Activate("###open_live_workspace");
        const auto visible = fixture.Draw(true);
        const std::regex addressPattern{"[0-9a-f]{32}"};
        std::smatch address;
        REQUIRE(std::regex_search(visible, address, addressPattern));
        fixture.panel->OnPresentationHidden(fixture.command);
        auto read = InvokeWorkspaceCli({"workspace", "scene", "--session", address.str(), "--output", "json"});
        const auto snapshot = ReadWorkspaceCliResult(fixture, read);
        CHECK(snapshot.at("dirty") == true);
        REQUIRE(snapshot.at("records").size() == 1);
        CHECK(snapshot.at("records").at(0).at("translation").at(0) == edited.translation.x);

        synchronizeViewport(2);

        const Json draft{{"scene", snapshot.at("scene")}, {"renames", {{{"object", original.id.value}, {"name", "CLI review"}}}}};
        auto propose = InvokeWorkspaceCli(
            {"workspace", "propose", "--session", address.str(), "--arguments", draft.dump(), "--timeout-ms", "4000", "--output", "json"});
        REQUIRE(WaitForReview(fixture, propose));
        CHECK_FALSE(workspace.ViewModel().agentSceneReview);
        SECTION("A hidden panel retains exact review and the operator can reject it") {
            fixture.panel->OnPresentationHidden(fixture.command);
            fixture.Tick();
            CHECK(fixture.Draw(true).find("CLI review") != std::string::npos);
            fixture.Activate("###deny");
            CHECK(FinishWorkspaceCli(fixture, propose, 5).at("error").at("code") == "workspace.local.request_rejected");
            CHECK_FALSE(workspace.ViewModel().agentSceneReview);
        }
        SECTION("A proposal cannot apply to a newer authored revision") {
            auto changed = edited;
            changed.translation.x += 1.0F;
            workspace.ProcessCommand(
                {.command = EditorWorkspaceViewCommand::CommitObjectTransform, .objectPayload = original.id, .transformPayload = changed});
            synchronizeViewport(3);
            fixture.Activate("###approve");
            CHECK(FinishWorkspaceCli(fixture, propose, 5).at("error").at("code") == "workspace.local.request_rejected");
            CHECK_FALSE(workspace.ViewModel().agentSceneReview);
            CHECK(workspace.ViewModel().objects.front().localTransform == changed);
        }
        SECTION("Detaching the project retires the pending request and listener") {
            fixture.panel->OnDetach();
            CHECK(FinishWorkspaceCli(fixture, propose, 5).at("status") == "failed");
            auto closed = InvokeWorkspaceCli({"workspace", "scene", "--session", address.str(), "--output", "json"});
            CHECK(FinishWorkspaceCli(fixture, closed, 5).at("error").at("code") == "workspace.local.unavailable");
            CHECK_FALSE(workspace.ViewModel().agentSceneReview);
        }
        SECTION("An expired terminal request withdraws its approval without retiring the session") {
            CHECK(FinishWorkspaceCli(fixture, propose, 8).at("error").at("code") == "cli.execution_timed_out");
            CHECK(fixture.Draw(true).find("Approve once") == std::string::npos);
            CHECK_FALSE(workspace.ViewModel().agentSceneReview);
            auto reconnect = InvokeWorkspaceCli({"workspace", "scene", "--session", address.str(), "--output", "json"});
            CHECK(ReadWorkspaceCliResult(fixture, reconnect).at("scene") == snapshot.at("scene"));
        }
        SECTION("GUI approval and Apply produce a single undoable edit") {
            fixture.Activate("###approve");
            const auto response = ReadWorkspaceCliResult(fixture, propose);
            REQUIRE(workspace.ViewModel().agentSceneReview);
            const auto review = workspace.ViewModel().agentSceneReview->id;
            CHECK(response.at("reviewId") == std::to_string(review));
            CHECK(workspace.ViewModel().objects.front().name == original.name);

            EditorWorkspaceViewCommandData apply;
            apply.command = EditorWorkspaceViewCommand::ResolveAgentSceneReview;
            apply.agentSceneReviewDecision = {review, EditorWorkspaceViewCommandData::AgentSceneReviewDecision::Action::Apply};
            workspace.ProcessCommand(apply);
            CHECK(workspace.ViewModel().objects.front().name == "CLI review");
            workspace.ProcessCommand({.command = EditorWorkspaceViewCommand::UndoScene});
            CHECK(workspace.ViewModel().objects.front().name == original.name);
            CHECK(workspace.ViewModel().objects.front().localTransform == edited);
            CHECK(workspace.ViewModel().isDirty);
        }
    }
#endif
}  // namespace
