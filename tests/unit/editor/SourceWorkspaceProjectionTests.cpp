#include "../../support/AllocationProbe.h"
#include "../../support/SourceDocumentTestProject.h"
#include "Horo/Editor/WorkspacePanelHost.h"
#include "editor/screens/workspace/source/SourceTabProjection.h"

#include <catch2/catch_test_macros.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace Horo::Editor {
    namespace {
        /** @brief Uses the real tab and source owners with retained projection slots. */
        struct SourceTabs final {
            TestSupport::SourceProject project;
            SourceDocumentService documents{project.directory};
            WorkspacePanelHost host;
            std::vector<SourceDocumentSnapshot> snapshots;
            std::vector<SourceHistoryState> history;

            /** @brief Opens one file under its actual tab identity. */
            SourceDocumentSnapshot Open(const char *name, const std::string_view text) {
                project.Put(text, name);
                const auto tab = host.OpenDocument(project.Identity(name).key);
                REQUIRE(tab.HasValue());
                const auto opened = documents.Open(tab.Value().identity, project.directory / name);
                REQUIRE(opened.HasValue());
                return opened.Value();
            }

            /** @brief Refreshes the retained slots through the production helper. */
            SourceDocumentSnapshot Refresh() {
                return RefreshSourceTabProjection(host, documents, snapshots, history);
            }
        };
    }  // namespace

    TEST_CASE("Source tab projection keeps snapshots, history and missing owners in tab order", "[unit][editor][source][documents]") {
        SourceTabs tabs;
        const auto first = tabs.Open("first.cpp", "first");
        const auto second = tabs.Open("second.cpp", "second");
        const auto firstId = first.Identity().instance;
        const auto secondId = second.Identity().instance;
        CHECK(tabs.Refresh().SharesStateWith(second));

        const auto edited = tabs.documents.Edit(secondId, {second.Revision(), second.Text().size(), 0, " updated"});
        REQUIRE(edited.HasValue());
        const auto scene = tabs.host.OpenDocument({DocumentKind::Scene, SourceDocumentId::Parse("main.horo_scene").Value()});
        REQUIRE(scene.HasValue());
        REQUIRE(tabs.host.SetDocumentDirty(scene.Value().identity.instance, true).HasValue());
        CHECK(tabs.Refresh().Revision() == 0);

        REQUIRE(tabs.host.MoveDocument(secondId, firstId).HasValue());
        REQUIRE(tabs.host.FocusDocument(secondId).HasValue());
        CHECK(tabs.Refresh().SharesStateWith(edited.Value()));
        REQUIRE(tabs.snapshots.size() == 2);
        CHECK(tabs.snapshots[0].SharesStateWith(edited.Value()));
        CHECK(tabs.snapshots[1].SharesStateWith(first));
        REQUIRE(tabs.history.size() == 2);
        CHECK(tabs.history[0].undoEntries == 1);
        CHECK(tabs.history[1].undoEntries == 0);
        REQUIRE(tabs.host.DocumentTabs().size() == 3);
        CHECK(tabs.host.DocumentTabs()[0].dirty);
        CHECK_FALSE(tabs.host.DocumentTabs()[1].dirty);
        CHECK(tabs.host.DocumentTabs()[2].dirty);

        REQUIRE(tabs.documents.Close(secondId).HasValue());
        CHECK(tabs.Refresh().Revision() == 0);
        REQUIRE(tabs.snapshots.size() == 2);
        CHECK(tabs.snapshots[0].Revision() == 0);
        CHECK(tabs.snapshots[1].SharesStateWith(first));
        REQUIRE(tabs.history.size() == 2);
        CHECK(tabs.history[0].undoEntries == 0);
        CHECK(tabs.history[0].redoEntries == 0);
        CHECK(tabs.history[0].retainedBytes == 0);

        REQUIRE(tabs.host.CloseDocument(secondId, WorkspaceDocumentClosePolicy::DiscardChanges).HasValue());
        static_cast<void>(tabs.Refresh());
        REQUIRE(tabs.snapshots.size() == 1);
        CHECK(tabs.snapshots.front().SharesStateWith(first));
        CHECK(tabs.history.size() == 1);
    }

    TEST_CASE("Warmed Source tab projection reorders and refreshes without allocation", "[unit][editor][source][documents][allocation]") {
        SourceTabs tabs;
        const auto first = tabs.Open("long_source_document_for_warmed_projection.cpp", std::string(1'048'576, 'a'));
        const auto second = tabs.Open("second.cpp", "second");
        const auto firstId = first.Identity().instance;
        const auto secondId = second.Identity().instance;
        const auto edited = tabs.documents.Edit(firstId, {first.Revision(), first.Text().size() - 1, 1, "b"});
        REQUIRE(edited.HasValue());
        REQUIRE(tabs.host.FocusDocument(firstId).HasValue());
        REQUIRE(tabs.Refresh().SharesStateWith(edited.Value()));
        REQUIRE(tabs.host.MoveDocument(secondId, firstId).HasValue());

        SourceDocumentSnapshot active;
        Tests::AllocationProbe::Measurement allocations;
        {
            const Tests::AllocationProbe::ScopedMeasurement measure;
            for (int frame = 0; frame < 32; ++frame)
                active = tabs.Refresh();
            allocations = measure.Snapshot();
        }
        CHECK(allocations.requests == 0);
        CHECK(active.SharesStateWith(edited.Value()));
        REQUIRE(tabs.snapshots.size() == 2);
        CHECK(tabs.snapshots[0].SharesStateWith(second));
        CHECK(tabs.snapshots[1].SharesStateWith(edited.Value()));
    }
}  // namespace Horo::Editor
