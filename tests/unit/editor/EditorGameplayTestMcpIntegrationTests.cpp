#include "../../support/OwnedTestDirectory.h"
#include "../mcp/McpAuthorizationTestSupport.h"
#include "EditorMcpCommandTestSupport.h"
#include "EditorTestMcpTools.h"
#include "Horo/Application/GameplayTestService.h"
#include "Horo/Foundation/OperationStore.h"
#include "Horo/Foundation/Platform.h"
#include "Horo/Platform/ExternalProcess.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;
    using namespace Horo::Editor::McpCommandTests;
    using namespace Horo::Mcp;
    using namespace std::chrono_literals;

    class WaitingRunner final : public IExternalProcessRunner {
    public:
        Result<ExternalProcessResult> Run(const ExternalProcessRequest &, const CancellationToken &stop) override {
            calls.fetch_add(1, std::memory_order_release);
            while (!stop.IsCancellationRequested())
                std::this_thread::sleep_for(2ms);
            return Result<ExternalProcessResult>::Success({ProcessTerminationReason::Cancelled, 1, ProcessStopCause::Cancellation});
        }

        std::atomic_uint calls{};
    };

    TEST_CASE("Configured test commands run through an approved embedded editor session", "[unit][editor][mcp][gameplay-test]") {
        Horo::Tests::OwnedTestDirectory project{"horo-test-mcp"};
        const auto configured = Application::GameplayLocalBuildDirectory(project.Path());
        std::filesystem::create_directories(configured);
        std::filesystem::create_directories(project.Path() / ".horo/local/locks");
        std::ofstream(configured / "CTestTestfile.cmake") << "";
        WaitingRunner runner;
        NativeDurableFileSystem files;
        JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 4, .ioWorkerCount = 1}};
        OperationStore nativeOperations{4, 4};
        BuildOutputStore output{32};
        Application::GameplayTestService service(runner, jobs, files, nativeOperations, output);
        const Application::GameplayTestEnvironment environment{HORO_EDITOR_TEST_CTEST};
        const auto endpoint = std::make_shared<EditorTestCommandEndpoint>(
            EditorTestCommandEndpoint{"project-one", 3, std::this_thread::get_id(), [&](const std::function<bool()> &stop) {
            return service.Start(project.Path(), environment, stop);
        }, [&](const auto id) {
            return service.Query(id);
        }, [&](const auto id) {
            return service.RequestCancel(id);
        }});
        auto session = EditorCommandMcpSession::Create({.test = endpoint},
                                                       {"configured-tests",
                                                        "project-one",
                                                        3,
                                                        {std::string{EditorTestExecutionGrant}, std::string{EditorTestObservationGrant}}},
                                                       Test::Authorization());
        REQUIRE(session.HasValue());
        auto &host = *session.Value();
        const auto client = host.Client();

        const auto start = Command("start", "editor.test.start");
        const auto denied = client->Call(start);
        REQUIRE(denied.HasError());
        CHECK(runner.calls.load(std::memory_order_acquire) == 0);
        Approve(host, start);
        const auto launched = Execute(host, start);
        REQUIRE(launched.at("status") == "succeeded");
        const auto &result = launched.at("result");
        const auto id = result.at("testId");
        CHECK(result.at("operationId") == id);
        CHECK(id.is_string());
        const auto deadline = std::chrono::steady_clock::now() + 5s;
        while (runner.calls.load(std::memory_order_acquire) == 0 && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(2ms);
        REQUIRE(runner.calls.load(std::memory_order_acquire) == 1);
        service.Poll();
        const auto status = Execute(host, Command("observe", "editor.test.status", {{"testId", id}}));
        CHECK(status.at("status") == "succeeded");
        CHECK(status.at("result").at("testId") == id);
        CHECK(status.at("result").at("state") == "running");

        const auto cancel = Command("stop", "editor.test.cancel", {{"testId", id}});
        CHECK(client->Call(cancel).HasError());
        Approve(host, cancel);
        CHECK(Execute(host, cancel).at("result").at("cancellationRequested") == true);
        service.Close();
        const auto terminal = Execute(host, Command("terminal", "editor.test.status", {{"testId", id}}));
        CHECK(terminal.at("result").at("state") == "cancelled");
    }
}  // namespace
