#include "editor/screens/workspace/panels/hierarchy/HierarchyEditSession.h"

#include "editor/core/project_model/SceneObjectPresentation.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <memory>
#include <optional>

namespace Horo::Gameplay {
    struct SerializedComponent;
}

namespace Horo::SceneSource {
    struct SceneObjectSnapshot;
}

namespace {
    template <typename T>
    concept CompleteType = requires { sizeof(T); };

    static_assert(!CompleteType<Horo::Gameplay::SerializedComponent>);
    static_assert(!CompleteType<Horo::SceneSource::SceneObjectSnapshot>);
}

namespace Horo::Editor {
    TEST_CASE("Hierarchy restores an authored selection and reveals it in a detached frame", "[editor][hierarchy]") {
        const SceneSource::SceneObjectId root{1};
        const SceneSource::SceneObjectId child{2};
        const std::array objects{SceneObject{.id = root, .name = "Root"},
                                 SceneObject{.id = child, .parent = root, .name = "Child"}};
        const std::shared_ptr<const PrefabHierarchyProjection> prefab;
        const std::optional<PrefabHierarchyTarget> prefabSelection;
        const HierarchySessionView frame{.objects = objects,
                                         .documentRevision = {1},
                                         .hierarchyRevealObject = child,
                                         .hierarchyRevealRevision = {1},
                                         .primarySelection = child,
                                         .prefabHierarchy = prefab,
                                         .prefabSelection = prefabSelection};
        HierarchyEditSession session;
        session.Synchronize(frame);
        const auto &rows = session.VisibleRows("");
        REQUIRE(rows.size() == 2);
        CHECK(rows[1].node->id == child.value);
        CHECK(session.ParentId(child.value) == root.value);
        CHECK(session.SelectedId() == child.value);
        CHECK(session.IsSelected(child.value));
    }
}  // namespace Horo::Editor
