#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"

namespace Horo::AI {
    class EnvironmentQueryAsset;
    class QuerySchemaRegistry;
}

namespace Horo::Editor {
    class ActivityBarLayout;
    class EditorViewportModel;
    struct PhysicsInspectorValues;
    struct SceneObjectLightPreview;
    struct SceneObjectTransformPreview;
}

namespace Horo::Runtime {
    struct RigidBodyComponent;
    struct UiCanvasComponent;
}

namespace {
    template <typename T>
    concept CompleteType = requires { sizeof(T); };

    static_assert(!CompleteType<Horo::AI::EnvironmentQueryAsset>);
    static_assert(!CompleteType<Horo::AI::QuerySchemaRegistry>);
    static_assert(!CompleteType<Horo::Editor::ActivityBarLayout>);
    static_assert(!CompleteType<Horo::Editor::EditorViewportModel>);
    static_assert(!CompleteType<Horo::Editor::PhysicsInspectorValues>);
    static_assert(!CompleteType<Horo::Editor::SceneObjectLightPreview>);
    static_assert(!CompleteType<Horo::Editor::SceneObjectTransformPreview>);
    static_assert(!CompleteType<Horo::Runtime::RigidBodyComponent>);
    static_assert(!CompleteType<Horo::Runtime::UiCanvasComponent>);
}  // namespace
