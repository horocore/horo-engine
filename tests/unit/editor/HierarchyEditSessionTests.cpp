#include "HierarchyRowLayout.h"
#include "Horo/Runtime/InputPresentation.h"
#include "editor/core/project_model/SceneObjectPresentation.h"
#include "editor/screens/workspace/panels/hierarchy/HierarchyEditSession.h"

#include <array>
#include <catch2/catch_test_macros.hpp>

using Horo::SceneSource::SceneObjectId;

TEST_CASE("Hierarchy edit session projects scene objects without ImGui", "[unit][editor]") {
    using namespace Horo::Editor;

    const std::array objects{
        SceneObject{
            .id = SceneObjectId{1},
            .name = "Root",
            .kind = SceneObjectKind::GameObject,
        },
        SceneObject{
            .id = SceneObjectId{2},
            .parent = SceneObjectId{1},
            .name = "Camera",
            .kind = SceneObjectKind::Camera,
        },
    };
    const std::array selection{SceneObjectId{2}};
    const std::shared_ptr<const PrefabHierarchyProjection> prefab;
    const std::optional<PrefabHierarchyTarget> prefabSelection;
    const HierarchySessionView frame{.objects = objects,
                                     .documentRevision = {3},
                                     .primarySelection = selection[0],
                                     .selectedObjects = selection,
                                     .prefabHierarchy = prefab,
                                     .prefabSelection = prefabSelection};

    HierarchyEditSession session;
    session.Synchronize(frame);

    const std::vector<HierarchyVisibleRow> &rows = session.VisibleRows("");
    REQUIRE((rows.size() == 2));
    REQUIRE((rows[0].node->name == "Root"));
    REQUIRE((rows[1].node->name == "Camera"));
    REQUIRE((rows[1].depth == 1));
    REQUIRE((session.SelectedId() == HierarchyNodeId{2}));
    REQUIRE((session.ParentId(1) == std::nullopt));
    REQUIRE((session.ParentId(2) == HierarchyNodeId{1}));

    const std::vector<HierarchyVisibleRow> &filtered = session.VisibleRows("camera");
    REQUIRE((filtered.size() == 2));
}

TEST_CASE("Hierarchy edit session reduces semantic actions to typed commands", "[unit][editor]") {
    using namespace Horo::Editor;

    const std::array objects{
        SceneObject{.id = SceneObjectId{7}, .name = "First"},
        SceneObject{.id = SceneObjectId{8}, .name = "Second"},
        SceneObject{.id = SceneObjectId{9}, .name = "Third"},
    };
    const std::array initialSelection{SceneObjectId{7}};
    const std::shared_ptr<const PrefabHierarchyProjection> prefab;
    const std::optional<PrefabHierarchyTarget> prefabSelection;
    HierarchySessionView frame{.objects = objects,
                               .documentRevision = {1},
                               .primarySelection = initialSelection[0],
                               .selectedObjects = initialSelection,
                               .prefabHierarchy = prefab,
                               .prefabSelection = prefabSelection};
    HierarchyEditSession session;
    session.Synchronize(frame);
    static_cast<void>(session.VisibleRows(""));

    const auto selected = std::get<HierarchySelectionIntent>(session.SelectCommand(8, HierarchySelectionGesture::Replace));
    REQUIRE(selected.action == HierarchySelectionIntent::Action::Select);
    REQUIRE(selected.objects == std::vector{SceneObjectId{8}});
    REQUIRE(selected.primary == SceneObjectId{8});

    const auto toggled = std::get<HierarchySelectionIntent>(session.SelectCommand(8, HierarchySelectionGesture::Toggle));
    REQUIRE((toggled.objects == std::vector{SceneObjectId{7}, SceneObjectId{8}}));
    REQUIRE(toggled.primary == SceneObjectId{8});

    const auto ranged = std::get<HierarchySelectionIntent>(session.SelectCommand(9, HierarchySelectionGesture::Range));
    REQUIRE((ranged.objects == std::vector{SceneObjectId{8}, SceneObjectId{9}}));
    REQUIRE(ranged.primary == SceneObjectId{9});

    const auto renamed = std::get<HierarchyRenameIntent>(HierarchyEditSession::RenameCommand(7, "Gameplay Camera"));
    REQUIRE(renamed.object == SceneObjectId{7});
    REQUIRE(renamed.name == "Gameplay Camera");
    REQUIRE(std::holds_alternative<std::monostate>(HierarchyEditSession::RenameCommand(7, "")));

    const auto duplicated = std::get<HierarchyDuplicateIntent>(HierarchyEditSession::DuplicateCommand(7));
    REQUIRE(duplicated.object == SceneObjectId{7});

    const HierarchyNode editableNode{.id = 7, .locallyVisible = true, .locallyLocked = false};
    const auto hidden = std::get<HierarchyEditorStateIntent>(HierarchyEditSession::ToggleVisibilityCommand(editableNode));
    REQUIRE(hidden.object == SceneObjectId{7});
    REQUIRE((hidden.state == Horo::SceneSource::SceneObjectEditorState{.visible = false, .locked = false}));
    const auto locked = std::get<HierarchyEditorStateIntent>(HierarchyEditSession::ToggleLockCommand(editableNode));
    REQUIRE(locked.object == SceneObjectId{7});
    REQUIRE((locked.state == Horo::SceneSource::SceneObjectEditorState{.visible = true, .locked = true}));

    const std::array batch{SceneObjectId{7}, SceneObjectId{8}};
    frame.selectedObjects = batch;
    frame.primarySelection = batch[1];
    session.Synchronize(frame);
    const auto deleted = std::get<HierarchySelectionIntent>(session.DeleteSelectionCommand());
    REQUIRE(deleted.action == HierarchySelectionIntent::Action::Delete);
    REQUIRE((deleted.objects == std::vector{SceneObjectId{7}, SceneObjectId{8}}));
    REQUIRE(deleted.primary == SceneObjectId{8});

    const std::array latest{SceneObjectId{9}};
    frame.selectedObjects = latest;
    frame.primarySelection = latest[0];
    session.Synchronize(frame);
    const auto outsideSelectionDelete = std::get<HierarchySelectionIntent>(session.DeleteSelectionCommand());
    REQUIRE(outsideSelectionDelete.objects == std::vector{SceneObjectId{9}});

    REQUIRE((HierarchyEditSession::IsDeleteShortcut(Horo::Input::Key::Delete, {})));
    REQUIRE((HierarchyEditSession::IsDeleteShortcut(Horo::Input::Key::Backspace, Horo::Input::ModifierState{.shift = true})));
    REQUIRE((HierarchyEditSession::IsDeleteShortcut(Horo::Input::Key::Backspace, Horo::Input::ModifierState{.command = true})));
    REQUIRE((!HierarchyEditSession::IsDeleteShortcut(Horo::Input::Key::Backspace, {})));
}

TEST_CASE("Hierarchy display type resolution follows component priority and concrete light kind", "[unit][editor]") {
    using namespace Horo::Editor;

    SceneObject generic{.id = SceneObjectId{1}, .name = "Generic"};
    REQUIRE((ResolveHierarchyNodeType(generic) == HierarchyNodeType::Empty));

    SceneObject mesh{.id = SceneObjectId{2}, .name = "Mesh", .kind = SceneObjectKind::Mesh};
    REQUIRE((ResolveHierarchyNodeType(mesh) == HierarchyNodeType::Mesh));

    SceneObject directional{.id = SceneObjectId{3}, .name = "Sun"};
    directional.components.light = Horo::Runtime::LightComponent{.kind = Horo::Runtime::LightKind::Directional};
    REQUIRE((ResolveHierarchyNodeType(directional) == HierarchyNodeType::DirectionalLight));
    directional.components.light->kind = Horo::Runtime::LightKind::Point;
    REQUIRE((ResolveHierarchyNodeType(directional) == HierarchyNodeType::PointLight));
    directional.components.light->kind = Horo::Runtime::LightKind::Spot;
    REQUIRE((ResolveHierarchyNodeType(directional) == HierarchyNodeType::SpotLight));

    SceneObject prioritized{.id = SceneObjectId{4}, .name = "Camera With Light", .kind = SceneObjectKind::Mesh};
    prioritized.components.camera = Horo::Runtime::CameraComponent{};
    prioritized.components.light = Horo::Runtime::LightComponent{};
    prioritized.components.audioSource = Horo::Runtime::AudioSourceComponent{};
    REQUIRE((ResolveHierarchyNodeType(prioritized) == HierarchyNodeType::DirectionalLight));
}

TEST_CASE("Hierarchy row layout preserves icon columns and safely shrinks the label", "[unit][editor]") {
    using namespace Horo::Editor;

    const HierarchyRowLayout regular = CalculateHierarchyRowLayout(280.0F, 0, 1.0F, 36.0F);
    REQUIRE((regular.IsValid()));
    REQUIRE((regular.height == 22.0F));
    REQUIRE((regular.row.minimum == 0.0F));
    REQUIRE((regular.row.maximum == 280.0F));
    REQUIRE((regular.chevron.minimum == 7.0F));
    REQUIRE((regular.chevron.Width() == 13.0F));
    REQUIRE((regular.typeIcon.minimum == 22.0F));
    REQUIRE((regular.typeIcon.Width() == 16.0F));
    REQUIRE((regular.label.maximum <= regular.actions.minimum));
    REQUIRE((regular.visibilityAction.Width() == 18.0F));
    REQUIRE((regular.lockAction.Width() == 18.0F));
    REQUIRE((regular.visibilityAction.maximum == regular.lockAction.minimum));

    const HierarchyRowLayout nested = CalculateHierarchyRowLayout(280.0F, 3, 1.0F, 36.0F);
    REQUIRE((nested.IsValid()));
    REQUIRE((nested.chevron.minimum > regular.chevron.minimum));
    REQUIRE((nested.typeIcon.minimum > regular.typeIcon.minimum));

    const HierarchyRowLayout child = CalculateHierarchyRowLayout(280.0F, 1, 1.0F, 36.0F);
    const HierarchyRowLayout grandchild = CalculateHierarchyRowLayout(280.0F, 2, 1.0F, 36.0F);
    REQUIRE((child.typeIcon.minimum - regular.typeIcon.minimum == 8.0F));
    REQUIRE((grandchild.typeIcon.minimum - child.typeIcon.minimum == 8.0F));

    const HierarchyRowLayout leaf = CalculateHierarchyRowLayout(280.0F, 0, 1.0F, 36.0F, true);
    REQUIRE((leaf.IsValid()));
    REQUIRE((leaf.chevron.Width() == 0.0F));
    REQUIRE((leaf.typeIcon.minimum == regular.chevron.minimum + 6.0F));

    const HierarchyRowLayout narrow = CalculateHierarchyRowLayout(48.0F, 8, 2.0F, 20.0F);
    REQUIRE((narrow.IsValid()));
    REQUIRE((narrow.label.Width() == 0.0F));
    REQUIRE((narrow.typeIcon.maximum <= narrow.label.minimum));
    REQUIRE((narrow.label.maximum <= narrow.actions.minimum));
    REQUIRE((narrow.visibilityAction.Width() == narrow.lockAction.Width()));
    REQUIRE((narrow.visibilityAction.maximum == narrow.lockAction.minimum));

    for (const float scale : {0.75F, 1.0F, 1.5F, 2.0F}) {
        const HierarchyRowLayout scaled = CalculateHierarchyRowLayout(280.0F * scale, 0, scale, 48.0F * scale);
        REQUIRE((scaled.IsValid()));
        const auto childLeaf = CalculateHierarchyRowLayout(280.0F * scale, 1, scale, 48.0F * scale, true);
        REQUIRE(childLeaf.typeIcon.minimum - HierarchyChevronCenter(0, scale) == 7.5F * scale);
        REQUIRE((scaled.chevron.minimum == 7.0F * scale));
        REQUIRE((scaled.chevron.Width() == 13.0F * scale));
        REQUIRE((scaled.typeIcon.minimum == 22.0F * scale));
        REQUIRE((scaled.visibilityAction.Width() == 24.0F * scale));
        REQUIRE((scaled.lockAction.Width() == 24.0F * scale));
        REQUIRE((scaled.visibilityAction.maximum == scaled.lockAction.minimum));
    }

    for (const float width : {160.0F, 280.0F, 480.0F}) {
        const HierarchyRowLayout resized = CalculateHierarchyRowLayout(width, 0, 1.0F, 48.0F);
        REQUIRE((resized.IsValid()));
        REQUIRE((resized.typeIcon.minimum == 22.0F));
        REQUIRE((resized.actions.maximum == width - 7.0F));
    }
}
