#include "PartitionedWorldResidencyTestSupport.h"
#include "editor/core/document/SceneDocument.h"
#include "editor/project_model/EditorSelectionModel.h"
#include "editor/project_model/EditorWorldSelection.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <vector>

namespace Horo::Editor::WorldResidencyTests {
    TEST_CASE("Editor selection adapter publishes actual page-owner selections without changing scene selection",
              "[editor][world_residency]") {
        EditorDataBus bus;
        SceneDocument scene;
        EditorHistory history;
        SceneDocumentCommandExecutor commands{scene, history};
        EditorSelectionModel selection{scene, bus};
        const auto created = commands.Execute(CreateSceneObjectCommand{.name = "Selected Scene object"});
        REQUIRE(created.HasValue());
        const auto object = created.Value().object;
        REQUIRE(selection.SetObjects({object}, object).HasValue());
        PartitionedWorldWorkspace world{Asset(9)};
        const auto document = Document();
        REQUIRE(world.Open(document).HasValue());
        REQUIRE(world.LoadPage(document.pages.front().head, Source(), Current(world)->fence).HasValue());
        std::vector<WorldDocumentFence> events;
        auto subscription = bus.Subscribe<WorldSelectionChangedEvent>([&](const auto &event) {
            events.push_back(event.fence);
        });
        const std::array objects{WS::WorldAuthoringObjectAddress{Asset(2), 1}};
        const auto before = Current(world);
        auto changed = PublishWorldSelection(world, bus, objects, objects.front(), before->fence);
        REQUIRE(changed.HasValue());
        CHECK(changed.Value() == Current(world));
        CHECK(Current(world)->selectedObjects == std::vector{objects.front()});
        CHECK(events == std::vector{changed.Value()->fence});
        CHECK(selection.Current().objects == std::vector{object});
        CHECK(selection.Current().primary == object);
        REQUIRE(PublishWorldSelection(world, bus, objects, objects.front(), Current(world)->fence).HasValue());
        ErrorIs(PublishWorldSelection(world, bus, objects, objects.front(), before->fence), "world_document.stale");
        CHECK(events.size() == 1);
        ErrorIs(world.UnloadPage(Asset(2), Current(world)->fence), "world_document.conflict");
        REQUIRE(PublishWorldSelection(world, bus, {}, {}, Current(world)->fence).HasValue());
        CHECK(events.size() == 2);
        REQUIRE(world.UnloadPage(Asset(2), Current(world)->fence).HasValue());
        static_cast<void>(subscription);
    }
}  // namespace Horo::Editor::WorldResidencyTests

namespace Horo::Editor::WorldResidencyTests {
    TEST_CASE("World selection notification preserves a fence borrowed from the root released during publication",
              "[editor][world_residency][lifetime]") {
        EditorDataBus bus;
        PartitionedWorldWorkspace world{Asset(9)};
        REQUIRE(world.Open(Document()).HasValue());
        std::vector<WorldDocumentFence> events;
        auto subscription = bus.Subscribe<WorldSelectionChangedEvent>([&](const auto &event) {
            events.push_back(event.fence);
        });
        const std::array objects{WS::WorldAuthoringObjectAddress{Asset(2), 1}};
        // Only the owner retains this root; the adapter must capture its identity before replacing it.
        const auto &borrowedFence = world.Snapshot().Value()->fence;
        auto selected = PublishWorldSelection(world, bus, objects, objects.front(), borrowedFence);
        REQUIRE(selected.HasValue());
        CHECK(events == std::vector{selected.Value()->fence});
        CHECK(Current(world)->selectedObjects == std::vector{objects.front()});
        CHECK(Current(world)->primary == objects.front());
        static_cast<void>(subscription);
    }
}  // namespace Horo::Editor::WorldResidencyTests
