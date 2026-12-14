#include "editor/screens/workspace/EditorWorkspaceViewModel.h"

namespace Horo::Editor {
    class ActivityBarLayout;
    struct AssetSceneDragPayload;
    struct AssetSceneDropRequest;
    struct AudioComponentPreviewSnapshot;
    struct ContentBrowserDirectory;
    struct ContentBrowserClipboardState;
    struct EditorPlayDecisionProblem;
    struct EditorPlayQueryInspection;
    struct PrefabExternalDifferences;
    struct RecentAiAsset;
    struct WorldBrowserSnapshot;
}  // namespace Horo::Editor

namespace Horo::WorldStreaming {
    struct WorldLayerDescriptor;
}

namespace {
    template <typename T>
    concept CompleteType = requires { sizeof(T); };

    template <typename T>
    concept DefinesIdlePlayState = requires { T::Idle; };

    static_assert(!CompleteType<Horo::Editor::ActivityBarLayout>);
    static_assert(!CompleteType<Horo::Editor::AssetSceneDropFence>);
    static_assert(!CompleteType<Horo::Editor::AssetSceneDropRequest>);
    static_assert(!CompleteType<Horo::Editor::AssetSceneDragPayload>);
    static_assert(!CompleteType<Horo::Editor::AudioComponentPreviewSnapshot>);
    static_assert(!CompleteType<Horo::Editor::WorkspaceAudioPreviewPresentation>);
    static_assert(!CompleteType<Horo::Editor::WorkspaceDockLayoutState>);
    static_assert(!CompleteType<Horo::Editor::WorkspaceLayout>);
    static_assert(!CompleteType<Horo::Editor::WorkspacePanelPresentation>);
    static_assert(!CompleteType<Horo::Editor::AgentSceneReviewView>);
    static_assert(!CompleteType<Horo::Editor::ViewportLightPresentation>);
    static_assert(!CompleteType<Horo::Editor::ContentBrowserDirectory>);
    static_assert(!CompleteType<Horo::Editor::ContentBrowserClipboardState>);
    static_assert(!CompleteType<Horo::Editor::InspectorProviderApproval>);
    static_assert(!CompleteType<Horo::Editor::EditorPlayDecisionProblem>);
    static_assert(!CompleteType<Horo::Editor::EditorPlayQueryInspection>);
    static_assert(!DefinesIdlePlayState<Horo::Editor::EditorPlayState>);
    static_assert(!CompleteType<Horo::Editor::PlayWorkspaceInspection>);
    static_assert(!CompleteType<Horo::Editor::PhysicsMaterialChoice>);
    static_assert(!CompleteType<Horo::Editor::PhysicsProfileChoice>);
    static_assert(!CompleteType<Horo::Editor::PhysicsQueryChannelChoice>);
    static_assert(!CompleteType<Horo::Editor::PrefabDocumentSnapshot>);
    static_assert(!CompleteType<Horo::Editor::PrefabExternalDifferences>);
    static_assert(!CompleteType<Horo::Editor::PrefabHierarchyTarget>);
    static_assert(!CompleteType<Horo::Editor::RecentAiAsset>);
    static_assert(!CompleteType<Horo::Editor::SceneTransactionContext>);
    static_assert(!CompleteType<Horo::Editor::TerrainWorkspacePresentation>);
    static_assert(!CompleteType<Horo::Editor::WorkspaceAiPresentation>);
    static_assert(!CompleteType<Horo::Editor::WorldBrowserSnapshot>);
    static_assert(!CompleteType<Horo::Editor::WorldWorkspacePresentation>);
    static_assert(!CompleteType<Horo::WorldStreaming::WorldLayerDescriptor>);
}  // namespace
