#include "editor/project_model/EditorSelectionModel.h"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <initializer_list>
#include <vector>

namespace {
    using namespace Horo::Editor;
    using Horo::SceneSource::SceneObjectId;

    struct SceneMembership {
        std::vector<SceneObjectId> objects;

        [[nodiscard]] bool Contains(SceneObjectId object) const noexcept {
            return std::ranges::find(objects, object) != objects.end();
        }
    };

    struct SelectionFixture {
        explicit SelectionFixture(std::initializer_list<SceneObjectId> objects) : document{objects} {}

        EditorDataBus events;
        SceneMembership document;
        EditorSelectionModel selection{document, events};
    };

    TEST_CASE("Valid Selection Commits Once And Deduplicates Stable Ids", "[unit][editor]") {
        constexpr SceneObjectId object{1};
        SelectionFixture fixture{object};

        std::vector<SelectionChangedEvent> events;
        auto subscription = fixture.events.Subscribe<SelectionChangedEvent>([&events](const SelectionChangedEvent &event) {
            events.push_back(event);
        });
        const auto selected = fixture.selection.SetObjects({object, object}, object);

        REQUIRE((selected.HasValue()));
        REQUIRE((fixture.selection.Current().objects == std::vector{object}));
        REQUIRE((fixture.selection.Current().primary == object));
        REQUIRE((fixture.selection.Current().revision == SelectionRevision{1}));
        REQUIRE((events.size() == 1));
        REQUIRE((events.back().kind == SelectionChangeKind::ObjectsChanged));

        REQUIRE((fixture.selection.SetObjects({object}, object).HasValue()));
        REQUIRE((events.size() == 1));
        static_cast<void>(subscription);
    }

    TEST_CASE("Invalid Selection Is Rejected Without Changing State", "[unit][editor]") {
        constexpr SceneObjectId object{1};
        SelectionFixture fixture{object};

        std::vector<SelectionChangedEvent> events;
        auto subscription = fixture.events.Subscribe<SelectionChangedEvent>([&events](const SelectionChangedEvent &event) {
            events.push_back(event);
        });
        const auto missing = fixture.selection.SetObjects({SceneObjectId{999}}, SceneObjectId{999});
        const auto invalidPrimary = fixture.selection.SetObjects({object}, SceneObjectId{999});

        REQUIRE((missing.HasError()));
        REQUIRE((invalidPrimary.HasError()));
        REQUIRE((fixture.selection.Current().revision == SelectionRevision{}));
        REQUIRE((fixture.selection.Current().objects.empty()));
        REQUIRE((events.empty()));
        static_cast<void>(subscription);
    }

    TEST_CASE("Reconcile Removes Deleted Objects And Promotes A Surviving Primary", "[unit][editor]") {
        constexpr SceneObjectId first{1}, second{2};
        SelectionFixture fixture{first, second};
        REQUIRE((fixture.selection.SetObjects({first, second}, first).HasValue()));

        std::vector<SelectionChangedEvent> events;
        auto subscription = fixture.events.Subscribe<SelectionChangedEvent>([&events](const SelectionChangedEvent &event) {
            events.push_back(event);
        });
        std::erase(fixture.document.objects, first);
        fixture.selection.Reconcile();

        REQUIRE((fixture.selection.Current().objects == std::vector{second}));
        REQUIRE((fixture.selection.Current().primary == second));
        REQUIRE((fixture.selection.Current().revision == SelectionRevision{2}));
        REQUIRE((events.size() == 1));
        REQUIRE((events.back().kind == SelectionChangeKind::Reconciled));

        std::erase(fixture.document.objects, second);
        fixture.selection.Reconcile();
        REQUIRE((fixture.selection.Current().objects.empty()));
        REQUIRE((!fixture.selection.Current().primary.has_value()));
        REQUIRE((events.size() == 2));
        REQUIRE((events.back().kind == SelectionChangeKind::Cleared));
        static_cast<void>(subscription);
    }
}  // namespace
