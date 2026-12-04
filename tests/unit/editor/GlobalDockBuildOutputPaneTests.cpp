#include "Horo/Foundation/BuildOutputStore.h"
#include "editor/screens/workspace/panels/global_dock/panes/build_output/GlobalDockBuildOutputPane.h"

#include <array>
#include <catch2/catch_test_macros.hpp>

namespace {
    TEST_CASE("Build output status and search filters only change the projection", "[unit][editor][gui]") {
        using namespace Horo;
        using Pane = Horo::Editor::GlobalDockBuildOutputPane;

        BuildOutputStore store{8};
        const auto firstSession = store.BeginSession();
        const auto secondSession = store.BeginSession();
        REQUIRE(firstSession.has_value());
        REQUIRE(secondSession.has_value());
        const std::array sourceRecords{
            BuildOutputRecord{.sessionId = firstSession,
                              .severity = DiagnosticSeverity::Warning,
                              .stage = "compile",
                              .message = "First warning"},
            BuildOutputRecord{.sessionId = firstSession, .severity = DiagnosticSeverity::Error, .stage = "link", .message = "Link error"},
            BuildOutputRecord{.sessionId = secondSession,
                              .severity = DiagnosticSeverity::Warning,
                              .stage = "compile",
                              .message = "Second warning"},
        };
        for (const BuildOutputRecord &record : sourceRecords)
            store.Append(record);
        const auto snapshot = store.SnapshotIfChanged(0);
        REQUIRE(snapshot.has_value());
        REQUIRE(Pane::ProjectRecords(snapshot->records, Pane::StatusFilter::Warning, "SECOND") == std::vector<std::size_t>{2});
        REQUIRE(Pane::ProjectRecords(snapshot->records, Pane::StatusFilter::Warning, "link").empty());
        REQUIRE(Pane::ProjectRecords(snapshot->records, Pane::StatusFilter::All, {}) == std::vector<std::size_t>{0, 1, 2});
        REQUIRE_FALSE(store.SnapshotIfChanged(snapshot->revision).has_value());
        store.Append(BuildOutputRecord{.sessionId = secondSession, .severity = DiagnosticSeverity::Note, .message = "After clear"});
        const auto next = store.SnapshotIfChanged(snapshot->revision);
        REQUIRE(next.has_value());
        REQUIRE(Pane::ProjectRecords(next->records, Pane::StatusFilter::All, "After clear") == std::vector<std::size_t>{3});
    }

    TEST_CASE("Build output status presentation maps every typed result and severity", "[unit][editor][gui]") {
        using namespace Horo;
        using Pane = Horo::Editor::GlobalDockBuildOutputPane;
        using ColorRole = Pane::BuildStatusColorRole;
        using Presentation = Pane::BuildStatusPresentation;

        struct StatusExpectation {
            BuildOutputRecord record;
            Presentation presentation;
        };

        const std::array expectations{
            StatusExpectation{BuildOutputRecord{.result = BuildOutputResult::Succeeded},
                              Presentation{ColorRole::Positive, "OK", "workspace.global_dock.build_output.row_status.succeeded"}},
            StatusExpectation{BuildOutputRecord{.result = BuildOutputResult::Failed},
                              Presentation{ColorRole::Error, "FAILED", "workspace.global_dock.build_output.row_status.failed"}},
            StatusExpectation{BuildOutputRecord{.result = BuildOutputResult::Cached},
                              Presentation{ColorRole::Muted, "CACHED", "workspace.global_dock.build_output.row_status.cached"}},
            StatusExpectation{BuildOutputRecord{.result = BuildOutputResult::Cancelled},
                              Presentation{ColorRole::Warning, "CANCELLED", "workspace.global_dock.build_output.row_status.cancelled"}},
            StatusExpectation{BuildOutputRecord{.result = BuildOutputResult::TimedOut},
                              Presentation{ColorRole::Error, "TIMED OUT", "workspace.global_dock.build_output.row_status.timed_out"}},
            StatusExpectation{BuildOutputRecord{.severity = DiagnosticSeverity::Fatal},
                              Presentation{ColorRole::Error, "FATAL", "workspace.global_dock.build_output.row_status.fatal"}},
            StatusExpectation{BuildOutputRecord{.severity = DiagnosticSeverity::Error},
                              Presentation{ColorRole::Error, "ERROR", "workspace.global_dock.build_output.row_status.failed"}},
            StatusExpectation{BuildOutputRecord{.severity = DiagnosticSeverity::Warning},
                              Presentation{ColorRole::Warning, "WARNING", "workspace.global_dock.build_output.row_status.warning"}},
            StatusExpectation{BuildOutputRecord{.severity = DiagnosticSeverity::Note},
                              Presentation{ColorRole::Accent, "INFO", "workspace.global_dock.build_output.row_status.info"}},
            StatusExpectation{BuildOutputRecord{.severity = static_cast<DiagnosticSeverity>(255)},
                              Presentation{ColorRole::Default, "INFO", "workspace.global_dock.build_output.row_status.info"}},
        };

        for (const StatusExpectation &expectation : expectations)
            REQUIRE((Pane::ProjectStatusPresentation(expectation.record) == expectation.presentation));
    }

    TEST_CASE("Build output projections use typed status and case-insensitive text", "[unit][editor][gui]") {
        using namespace Horo;
        using namespace Horo::Editor;

        const std::array buildRecords{
            BuildOutputRecord{.result = BuildOutputResult::Succeeded,
                              .stage = "Compile",
                              .code = DiagnosticCode{"shader.compile.succeeded"},
                              .message = "Shader complete"},
            BuildOutputRecord{.severity = DiagnosticSeverity::Error,
                              .stage = "Validate",
                              .code = DiagnosticCode{"shader.validation.syntax"},
                              .message = "Invalid syntax",
                              .source = DiagnosticSourceLocation{.absolutePath = "/project/assets/material.glsl", .line = 8}},
            BuildOutputRecord{.result = BuildOutputResult::Cached,
                              .stage = "Reuse",
                              .code = DiagnosticCode{"mesh.cache.hit"},
                              .message = "Reused mesh"},
            BuildOutputRecord{.severity = DiagnosticSeverity::Warning,
                              .stage = "Compile",
                              .code = DiagnosticCode{"shader.compile.deprecated"},
                              .message = "Deprecated syntax"},
            BuildOutputRecord{.severity = DiagnosticSeverity::Fatal,
                              .stage = "Validate",
                              .code = DiagnosticCode{"shader.validation.abort"},
                              .message = "Compiler process cannot continue"},
            BuildOutputRecord{.result = BuildOutputResult::Failed,
                              .stage = "Link",
                              .code = DiagnosticCode{"gameplay.link.terminal"},
                              .message = "Linker stopped"},
            BuildOutputRecord{.result = BuildOutputResult::Cancelled,
                              .stage = "Generate",
                              .code = DiagnosticCode{"gameplay.generate.cancel"},
                              .message = "Generation stopped"},
            BuildOutputRecord{.result = BuildOutputResult::TimedOut,
                              .stage = "Package",
                              .code = DiagnosticCode{"gameplay.package.timeout"},
                              .message = "Packaging stopped"},
            BuildOutputRecord{.severity = DiagnosticSeverity::Note,
                              .stage = "Resolve",
                              .code = DiagnosticCode{"gameplay.resolve.detail"},
                              .message = "Dependency resolved"},
        };
        REQUIRE((GlobalDockBuildOutputPane::ProjectRecords(buildRecords, GlobalDockBuildOutputPane::StatusFilter::Failed, "MATERIAL") ==
                 std::vector<std::size_t>{1}));
        REQUIRE((GlobalDockBuildOutputPane::ProjectRecords(buildRecords, GlobalDockBuildOutputPane::StatusFilter::Cached, {}) ==
                 std::vector<std::size_t>{2}));
        REQUIRE((GlobalDockBuildOutputPane::ProjectRecords(buildRecords, GlobalDockBuildOutputPane::StatusFilter::Failed, "deprecated")
                     .empty()));
        REQUIRE((GlobalDockBuildOutputPane::ProjectRecords(buildRecords, GlobalDockBuildOutputPane::StatusFilter::All,
                                                           "shader.compile.deprecated") == std::vector<std::size_t>{3}));
        REQUIRE((GlobalDockBuildOutputPane::ProjectRecords(buildRecords, GlobalDockBuildOutputPane::StatusFilter::Failed, "FATAL") ==
                 std::vector<std::size_t>{4}));
        REQUIRE((GlobalDockBuildOutputPane::ProjectRecords(buildRecords, GlobalDockBuildOutputPane::StatusFilter::Ok, {}) ==
                 std::vector<std::size_t>{0, 8}));
        REQUIRE((GlobalDockBuildOutputPane::ProjectRecords(buildRecords, GlobalDockBuildOutputPane::StatusFilter::Failed, {}) ==
                 std::vector<std::size_t>{1, 4, 5, 6, 7}));
        REQUIRE((GlobalDockBuildOutputPane::ProjectRecords(buildRecords, GlobalDockBuildOutputPane::StatusFilter::Errors, {}) ==
                 std::vector<std::size_t>{1, 4, 5, 7}));
        REQUIRE((GlobalDockBuildOutputPane::ProjectRecords(buildRecords, GlobalDockBuildOutputPane::StatusFilter::Warning, {}) ==
                 std::vector<std::size_t>{3, 6}));
        REQUIRE((GlobalDockBuildOutputPane::ProjectRecords(buildRecords, GlobalDockBuildOutputPane::StatusFilter::All, "OK") ==
                 std::vector<std::size_t>{0}));
        REQUIRE((GlobalDockBuildOutputPane::ProjectRecords(buildRecords, GlobalDockBuildOutputPane::StatusFilter::All, "ERROR") ==
                 std::vector<std::size_t>{1}));
        REQUIRE((GlobalDockBuildOutputPane::ProjectRecords(buildRecords, GlobalDockBuildOutputPane::StatusFilter::All, "CACHED") ==
                 std::vector<std::size_t>{2}));
        REQUIRE((GlobalDockBuildOutputPane::ProjectRecords(buildRecords, GlobalDockBuildOutputPane::StatusFilter::All, "WARNING") ==
                 std::vector<std::size_t>{3}));
        REQUIRE((GlobalDockBuildOutputPane::ProjectRecords(buildRecords, GlobalDockBuildOutputPane::StatusFilter::All, "FAILED") ==
                 std::vector<std::size_t>{5}));
        REQUIRE((GlobalDockBuildOutputPane::ProjectRecords(buildRecords, GlobalDockBuildOutputPane::StatusFilter::All, "CANCELLED") ==
                 std::vector<std::size_t>{6}));
        REQUIRE((GlobalDockBuildOutputPane::ProjectRecords(buildRecords, GlobalDockBuildOutputPane::StatusFilter::All, "TIMED OUT") ==
                 std::vector<std::size_t>{7}));
        REQUIRE((GlobalDockBuildOutputPane::ProjectRecords(buildRecords, GlobalDockBuildOutputPane::StatusFilter::All, "INFO") ==
                 std::vector<std::size_t>{8}));
    }

}  // namespace
