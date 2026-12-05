#include "EditorMcpCommandPanelTestSupport.h"
#include "editor/screens/workspace/screen/EditorWorkspaceDependencies.h"
#include "Horo/Runtime/Scene/RuntimeScene.h"
#include "EditorWorkspaceController.h"
#include "editor/core/project_model/SceneObjectPresentation.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/panels/viewport/ViewportSceneReview.h"
#include "Horo/Platform/ExternalProcess.h"

#include <future>
#include <nlohmann/json.hpp>
#include <regex>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;
    using Horo::Editor::Tests::CommandPanelFixture;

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
        CommandPanelFixture fixture{"en-US", {.projectIdentity = std::string{CommandPanelFixture::Project},
                                             .bind = [&workspace](const std::uint64_t revision) {
            return EditorWorkspaceCommandEndpoints{.inspection = workspace.BindSceneInspection(std::string{CommandPanelFixture::Project},
                                                                                                revision)};
        }, .revoke = [&workspace] {
            workspace.RevokeWorkspaceCommands();
        }}};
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
        fixture.panel->Hide();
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
        CHECK_FALSE(workspace.ViewModel().SceneReview());
        SECTION("A hidden panel retains exact review and the operator can reject it") {
            fixture.panel->Hide();
            fixture.Tick();
            CHECK(fixture.Draw(true).find("CLI review") != std::string::npos);
            fixture.Activate("###deny");
            CHECK(FinishWorkspaceCli(fixture, propose, 5).at("error").at("code") == "workspace.local.request_rejected");
            CHECK_FALSE(workspace.ViewModel().SceneReview());
        }
        SECTION("A proposal cannot apply to a newer authored revision") {
            auto changed = edited;
            changed.translation.x += 1.0F;
            workspace.ProcessCommand(
                {.command = EditorWorkspaceViewCommand::CommitObjectTransform, .objectPayload = original.id, .transformPayload = changed});
            synchronizeViewport(3);
            fixture.Activate("###approve");
            CHECK(FinishWorkspaceCli(fixture, propose, 5).at("error").at("code") == "workspace.local.request_rejected");
            CHECK_FALSE(workspace.ViewModel().SceneReview());
            CHECK(workspace.ViewModel().objects.front().localTransform == changed);
        }
        SECTION("Detaching the project retires the pending request and listener") {
            fixture.panel->OnDetach();
            CHECK(FinishWorkspaceCli(fixture, propose, 5).at("status") == "failed");
            auto closed = InvokeWorkspaceCli({"workspace", "scene", "--session", address.str(), "--output", "json"});
            CHECK(FinishWorkspaceCli(fixture, closed, 5).at("error").at("code") == "workspace.local.unavailable");
            CHECK_FALSE(workspace.ViewModel().SceneReview());
        }
        SECTION("An expired terminal request withdraws its approval without retiring the session") {
            CHECK(FinishWorkspaceCli(fixture, propose, 8).at("error").at("code") == "cli.execution_timed_out");
            CHECK(fixture.Draw(true).find("Approve once") == std::string::npos);
            CHECK_FALSE(workspace.ViewModel().SceneReview());
            auto reconnect = InvokeWorkspaceCli({"workspace", "scene", "--session", address.str(), "--output", "json"});
            CHECK(ReadWorkspaceCliResult(fixture, reconnect).at("scene") == snapshot.at("scene"));
        }
        SECTION("GUI approval and Apply produce a single undoable edit") {
            fixture.Activate("###approve");
            const auto response = ReadWorkspaceCliResult(fixture, propose);
            REQUIRE(workspace.ViewModel().SceneReview());
            const auto review = workspace.ViewModel().SceneReview()->id;
            CHECK(response.at("reviewId") == std::to_string(review));
            CHECK(workspace.ViewModel().objects.front().name == original.name);

            EditorWorkspaceViewCommandData apply;
            apply.command = EditorWorkspaceViewCommand::ResolveAgentSceneReview;
            apply.agentSceneReviewDecision = {review, EditorWorkspaceViewCommandData::AgentSceneReviewDecision::Action::Apply,
                                              workspace.ViewModel().SceneReview()->workspaceIdentity};
            workspace.ProcessCommand(apply);
            CHECK(workspace.ViewModel().objects.front().name == "CLI review");
            workspace.ProcessCommand({.command = EditorWorkspaceViewCommand::UndoScene});
            CHECK(workspace.ViewModel().objects.front().name == original.name);
            CHECK(workspace.ViewModel().objects.front().localTransform == edited);
            CHECK(workspace.ViewModel().isDirty);
        }
    }
}  // namespace
