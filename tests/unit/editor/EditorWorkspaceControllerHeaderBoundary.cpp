#include "editor/screens/workspace/EditorWorkspaceController.h"

namespace Horo::AI {
    struct AiCapabilitySet;
    class BlackboardSchema;
    struct BuiltinPerceptionQuerySettings;
    struct BuiltinPointQuerySettings;
    struct QueryContextProviderAccess;
    class QueryContextProviderRegistry;
    class QueryContextSnapshot;
}  // namespace Horo::AI

namespace Horo::Assets {
    class AssetCookService;
    struct AssetSourceCapture;
    struct AssetSourceIdentity;
    struct AssetSourcePublication;
}  // namespace Horo::Assets

namespace Horo::Application {
    struct GameplayBuildEnvironment;
    struct GameplayBuildSnapshot;
    struct GameplayTestEnvironment;
    struct TerrainAuthoringCookFence;
    struct TerrainAuthoringCookRequest;
    class TerrainAuthoringCookSession;
    class WorldBakeApplication;
    struct WorldBakeDependencySource;
}  // namespace Horo::Application

namespace Horo::Audio {
    class AudioFrontend;
    struct AudioFrontendSnapshot;
}  // namespace Horo::Audio

namespace Horo::Gameplay {
    struct SerializedComponent;
}

namespace Horo::Extensions {
    struct ScriptModuleRuntimeIdentity;
}

namespace Horo::Editor {
    struct BlackboardReferenceEditPreview;
    struct BlackboardSchemaSource;
    struct AssetSceneDragPayload;
    struct AssetSceneDropPolicyResult;
    class CreateSceneObjectUseCase;
    class DecisionGraphDocumentHistory;
    struct DecisionGraphLayoutRequest;
    struct DecisionNodePlacement;
    class EditorAssetMeshCache;
    class EditorHistory;
    class InstantiateSceneAssetUseCase;
    class SceneDocument;
    class SceneDocumentCommandExecutor;
    struct EnvironmentQueryHistoryEntry;
    struct EnvironmentQueryPreviewWork;
    struct EnvironmentQueryState;
    struct PrefabApplyRecovery;
    struct PrefabHierarchySources;
    struct PreparedPrefabHierarchySources;
    struct ProjectSceneDestinationSaveResult;
    struct ProjectSceneRecoveryRecord;
    struct ProjectSceneSaveResult;
    struct SceneDocumentChangedEvent;
    struct SceneFileWatchUpdate;
}  // namespace Horo::Editor

namespace Horo::Runtime {
    struct LightComponent;
    class PrimitiveMeshCache;
    struct SceneCellComponentSchema;
}  // namespace Horo::Runtime

namespace Horo::SceneSource {
    struct SceneObjectComponentSet;
}

namespace {
    template <typename T>
    concept CompleteType = requires { sizeof(T); };

    static_assert(!CompleteType<Horo::JobSystem>);
    static_assert(!CompleteType<Horo::Editor::AssetSceneDropRequest>);
    static_assert(!CompleteType<Horo::Editor::AssetSceneDragPayload>);
    static_assert(!CompleteType<Horo::Editor::AssetSceneDropPolicyResult>);
    static_assert(!CompleteType<Horo::Audio::AudioFrontend>);
    static_assert(!CompleteType<Horo::Audio::AudioFrontendSnapshot>);
    static_assert(CompleteType<Horo::Editor::AudioComponentPreviewOutputSwitch>);
    static_assert(!CompleteType<Horo::Editor::EditorWorkspaceDependencies>);
    static_assert(!CompleteType<Horo::Editor::EditorWorkspaceViewModel>);
    static_assert(!CompleteType<Horo::Editor::InspectorProviderApproval>);
    static_assert(!CompleteType<Horo::Application::TerrainAuthoringAssetCreated>);
    static_assert(!CompleteType<Horo::Application::TerrainAuthoringAssetRequest>);
    static_assert(!CompleteType<Horo::Application::TerrainAuthoringCookFence>);
    static_assert(!CompleteType<Horo::Application::TerrainAuthoringCookRequest>);
    static_assert(!CompleteType<Horo::Application::TerrainAuthoringCookSession>);
    static_assert(!CompleteType<Horo::Editor::TerrainCreationAssetChoice>);
    static_assert(!CompleteType<Horo::Editor::EditorPlaySceneHost>);
    static_assert(!CompleteType<Horo::Extensions::ScriptCallResult>);
    static_assert(!CompleteType<Horo::Extensions::ScriptModuleRuntimeIdentity>);
    static_assert(!CompleteType<Horo::Extensions::ScriptModuleUpdateReport>);
    static_assert(!CompleteType<Horo::Editor::EnvironmentQueryHistoryEntry>);
    static_assert(!CompleteType<Horo::Editor::EnvironmentQueryPreviewNavigation>);
    static_assert(!CompleteType<Horo::Editor::EnvironmentQueryPreviewWork>);
    static_assert(!CompleteType<Horo::Editor::EnvironmentQueryState>);
    static_assert(!CompleteType<Horo::Editor::EnvironmentQueryWorkspaceDocument>);
    static_assert(!CompleteType<Horo::AI::BuiltinPerceptionQuerySettings>);
    static_assert(!CompleteType<Horo::AI::BuiltinPointQuerySettings>);
    static_assert(!CompleteType<Horo::AI::BlackboardSchema>);
    static_assert(!CompleteType<Horo::Editor::BlackboardDocumentFence>);
    static_assert(!CompleteType<Horo::Editor::BlackboardReferenceEditPreview>);
    static_assert(!CompleteType<Horo::Editor::EnvironmentQueryDocumentFence>);
    static_assert(!CompleteType<Horo::Editor::EditorWorkspaceBlackboardState>);
    static_assert(!CompleteType<Horo::Editor::EditorWorkspaceGameplayToolingState>);
    static_assert(!CompleteType<Horo::Application::GameplayBuildEnvironment>);
    static_assert(!CompleteType<Horo::Application::GameplayBuildRequest>);
    static_assert(!CompleteType<Horo::Application::GameplayBuildSnapshot>);
    static_assert(!CompleteType<Horo::Application::GameplayTestEnvironment>);
    static_assert(!CompleteType<Horo::Editor::BlackboardSchemaDocumentSnapshot>);
    static_assert(!CompleteType<Horo::Editor::BlackboardSchemaSource>);
    static_assert(!CompleteType<Horo::AI::DecisionGraphSource>);
    static_assert(!CompleteType<Horo::AI::DecisionNodeGeneration>);
    static_assert(!CompleteType<Horo::Editor::DecisionGraphDocumentFence>);
    static_assert(!CompleteType<Horo::Editor::DecisionGraphDocumentHistory>);
    static_assert(!CompleteType<Horo::Editor::DecisionGraphHistoryReservation>);
    static_assert(!CompleteType<Horo::Editor::DecisionGraphLayoutRequest>);
    static_assert(!CompleteType<Horo::Editor::DecisionNodePlacement>);
    static_assert(!CompleteType<Horo::AI::EnvironmentQueryAsset>);
    static_assert(!CompleteType<Horo::AI::AiCapabilitySet>);
    static_assert(!CompleteType<Horo::AI::QueryContextProviderRegistry>);
    static_assert(!CompleteType<Horo::AI::QueryContextSnapshot>);
    static_assert(!CompleteType<Horo::AI::QueryContextProviderAccess>);
    static_assert(!CompleteType<Horo::Editor::PartitionedWorldWorkspace>);
    static_assert(!CompleteType<Horo::Editor::PCGGraphDocumentService>);
    static_assert(!CompleteType<Horo::Editor::PCGEditorCatalog>);
    static_assert(!CompleteType<Horo::Editor::PCGPreviewInputs>);
    static_assert(!CompleteType<Horo::Editor::PCGWorkspaceDocument>);
    static_assert(!CompleteType<Horo::Editor::PrefabDocumentSession>);
    static_assert(!CompleteType<Horo::Editor::PrefabHierarchySources>);
    static_assert(!CompleteType<Horo::Editor::PreparedPrefabHierarchySources>);
    static_assert(!CompleteType<Horo::Editor::PrefabApplyRecovery>);
    static_assert(!CompleteType<Horo::Editor::PrefabApplyRecoveryCandidate>);
    static_assert(!CompleteType<Horo::Assets::AssetSourceIdentity>);
    static_assert(!CompleteType<Horo::Assets::AssetSourceCapture>);
    static_assert(!CompleteType<Horo::Assets::AssetSourcePublication>);
    static_assert(!CompleteType<Horo::Editor::Proposals::SourceReviewAudit>);
    static_assert(!CompleteType<Horo::Editor::Proposals::SourceTransactionStatus>);
    static_assert(!CompleteType<Horo::Editor::SourceFileOpenService>);
    static_assert(!CompleteType<Horo::Editor::SourceSaveResult>);
    static_assert(!CompleteType<Horo::Editor::SourceSaveAllItem>);
    static_assert(!CompleteType<Horo::Editor::SourceLanguageIntent>);
    static_assert(!CompleteType<Horo::Editor::Language::ClangdSettings>);
    static_assert(!CompleteType<Horo::Editor::UiCanvasWorkspaceAction>);
    static_assert(!CompleteType<Horo::Editor::EditorWorkspaceViewportPublication>);
    static_assert(!CompleteType<Horo::Editor::EditorViewportModel>);
    static_assert(!CompleteType<Horo::Editor::EditorViewportCamera>);
    static_assert(!CompleteType<Horo::Editor::EditorViewportSceneSnapshot>);
    static_assert(!CompleteType<Horo::Editor::SceneObjectTransformUpdate>);
    static_assert(!CompleteType<Horo::Runtime::LightComponent>);
    static_assert(!CompleteType<Horo::Editor::ViewportRevision>);
    static_assert(!CompleteType<Horo::Editor::EditorAssetMeshCache>);
    static_assert(!CompleteType<Horo::Editor::EditorXrSceneSourcePort>);
    static_assert(!CompleteType<Horo::Runtime::PrimitiveMeshCache>);
    static_assert(!CompleteType<Horo::Editor::CreateSceneObjectUseCase>);
    static_assert(!CompleteType<Horo::Editor::EditorHistory>);
    static_assert(!CompleteType<Horo::Editor::InstantiateSceneAssetUseCase>);
    static_assert(!CompleteType<Horo::Editor::SceneCommandResult>);
    static_assert(!CompleteType<Horo::Editor::SceneDocument>);
    static_assert(!CompleteType<Horo::Editor::SceneDocumentChangedEvent>);
    static_assert(!CompleteType<Horo::Editor::SceneDocumentCommandExecutor>);
    static_assert(!CompleteType<Horo::Editor::SceneDocumentSnapshot>);
    static_assert(!CompleteType<Horo::Editor::SceneDocumentTransactions>);
    static_assert(!CompleteType<Horo::Editor::SceneObjectReplacement>);
    static_assert(!CompleteType<Horo::Editor::SceneTransactionResult>);
    static_assert(!CompleteType<Horo::Editor::SceneTransactionSnapshot>);
    static_assert(!CompleteType<Horo::SceneSource::SceneObjectComponentSet>);
    static_assert(!CompleteType<Horo::SceneSource::SceneObjectSnapshot>);
    static_assert(!CompleteType<Horo::Editor::LoadedProjectScene>);
    static_assert(!CompleteType<Horo::Editor::ProjectSceneDestinationSaveResult>);
    static_assert(!CompleteType<Horo::Editor::ProjectSceneRecoveryRecord>);
    static_assert(!CompleteType<Horo::Editor::ProjectSceneSaveResult>);
    static_assert(!CompleteType<Horo::Editor::SceneFileWatchService>);
    static_assert(!CompleteType<Horo::Editor::SceneFileWatchUpdate>);
    static_assert(CompleteType<Horo::Editor::SceneApprovalRecoveryReceipt>);
    static_assert(CompleteType<Horo::Editor::SceneFileFingerprint>);
    static_assert(!CompleteType<Horo::Application::WorldBakeApplication>);
    static_assert(!CompleteType<Horo::Application::WorldBakeDependencySource>);
    static_assert(!CompleteType<Horo::Application::WorldBakeProjectCapture>);
    static_assert(!CompleteType<Horo::Runtime::SceneCellComponentSchema>);
    static_assert(!CompleteType<Horo::Runtime::RuntimeSceneView>);
    static_assert(!CompleteType<Horo::Gameplay::SerializedComponent>);
    static_assert(!CompleteType<Horo::Assets::AssetCookPinnedSource>);
    static_assert(!CompleteType<Horo::Assets::AssetCookService>);
    static_assert(!CompleteType<Horo::Assets::AssetRecord>);
    static_assert(!CompleteType<Horo::Assets::AssetRegistry>);
    static_assert(CompleteType<Horo::Assets::AssetRegistrySnapshot>);
    static_assert(!CompleteType<Horo::Prefab::PrefabValueSchemaSnapshot>);
}  // namespace
