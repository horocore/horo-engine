#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"

#include <type_traits>

namespace Horo::AI {
    class EnvironmentQueryAsset;
    class QuerySchemaRegistry;
}  // namespace Horo::AI

namespace Horo::Gameplay {
    struct BehaviorField;
}

namespace Horo::Audio {
    class AudioFrontend;
    struct AudioFrontendSnapshot;
}  // namespace Horo::Audio

namespace Horo::Editor {
    class ActivityBarLayout;
    struct AssetSceneDragPayload;
    struct AssetSceneDropPolicyResult;
    struct BlackboardWorkspaceRequest;
    struct DecisionExternalRequest;
    class EditorViewportModel;
    struct EnvironmentQueryEditRequest;
    struct PhysicsInspectorValues;
    struct PrefabDocumentFence;
    struct PrefabDocumentSnapshot;
    struct PrefabExternalComparison;
    struct PrefabExternalDifferences;
    struct SceneObjectLightPreview;
    struct SceneObjectTransformPreview;
    struct SourceCodeActionIntent;
    struct SourceLanguageIntent;
    struct WorldBrowserSnapshot;
    struct StateMachineEditRequest;
    struct TaskDecisionCreationRequest;
}  // namespace Horo::Editor

namespace Horo::Runtime {
    class PrimitiveCatalog;
    struct PrimitiveDescriptor;
    struct RigidBodyComponent;
    struct UiCanvasComponent;
}  // namespace Horo::Runtime

namespace Horo::WorldStreaming {
    struct WorldLayerDescriptor;
}

namespace {
    template <typename T>
    concept CompleteType = requires { sizeof(T); };

    template <typename T>
    concept DefinesAxisAlignment = requires { T::PositiveX; };

    template <typename T>
    concept DefinesTransformTool = requires { T::Move; };

    template <typename T>
    concept DefinesTransformSpace = requires { T::World; };

    static_assert(!DefinesAxisAlignment<Horo::Editor::EditorViewportAxisView>);
    static_assert(!DefinesTransformTool<Horo::Editor::EditorTransformTool>);
    static_assert(!DefinesTransformSpace<Horo::Editor::EditorTransformSpace>);
    static_assert(std::is_aggregate_v<Horo::Editor::EditorWorkspaceViewCommandData>);
    static_assert(!CompleteType<Horo::Audio::AudioFrontend>);
    static_assert(!CompleteType<Horo::Audio::AudioFrontendSnapshot>);
    static_assert(CompleteType<Horo::Editor::AudioComponentPreviewOutputSwitch>);
    using FrameCommand = Horo::Editor::EditorWorkspaceViewCommandData;
    static_assert(std::is_same_v<decltype(FrameCommand::sourceLanguage), std::shared_ptr<const Horo::Editor::SourceLanguageAction>>);
    static_assert(!CompleteType<Horo::Editor::SourceLanguageAction>);
    static_assert(!CompleteType<Horo::Editor::SourceLanguageIntent>);
    static_assert(!CompleteType<Horo::Editor::SourceCodeActionIntent>);
    static_assert(std::is_same_v<decltype(FrameCommand::cameraPayload), std::shared_ptr<const Horo::Runtime::CameraComponent>>);
    static_assert(std::is_same_v<decltype(FrameCommand::lightPayload), std::optional<Horo::Runtime::LightComponent>>);
    static_assert(
        std::is_same_v<decltype(FrameCommand::triggerVolumePayload), std::shared_ptr<const Horo::Runtime::TriggerVolumeComponent>>);
    static_assert(std::is_same_v<decltype(FrameCommand::audioSourcePayload), std::shared_ptr<const Horo::Runtime::AudioSourceComponent>>);
    static_assert(
        std::is_same_v<decltype(FrameCommand::audioListenerPayload), std::shared_ptr<const Horo::Runtime::AudioListenerComponent>>);
    static_assert(std::is_same_v<decltype(FrameCommand::behaviorPayload), std::shared_ptr<const Horo::Gameplay::BehaviorComponent>>);
    static_assert(std::is_same_v<decltype(FrameCommand::inspectorEdit), std::shared_ptr<const Horo::Editor::InspectorExtensionEdit>>);
    static_assert(std::is_same_v<decltype(FrameCommand::colliderPayload), std::shared_ptr<const Horo::Editor::ColliderViewportRequest>>);
    static_assert(
        std::is_same_v<decltype(FrameCommand::characterPayload), std::shared_ptr<const Horo::Runtime::CharacterControllerComponent>>);
    static_assert(std::is_same_v<decltype(FrameCommand::playDecisionDebugCommand),
                                 std::shared_ptr<const Horo::Editor::EditorPlayDecisionDebugCommand>>);
    static_assert(!CompleteType<Horo::AI::EnvironmentQueryAsset>);
    static_assert(!CompleteType<Horo::AI::QuerySchemaRegistry>);
    static_assert(!CompleteType<Horo::Editor::ActivityBarLayout>);
    static_assert(CompleteType<Horo::Editor::AssetSceneDropRequest>);
    static_assert(!CompleteType<Horo::Editor::AssetSceneDragPayload>);
    static_assert(!CompleteType<Horo::Editor::AssetSceneDropPolicyResult>);
    static_assert(!CompleteType<Horo::Editor::BlackboardWorkspaceRequest>);
    static_assert(!CompleteType<Horo::Editor::ColliderViewportRequest>);
    static_assert(!CompleteType<Horo::Editor::DecisionExternalRequest>);
    static_assert(!CompleteType<Horo::Editor::EditorPlayDecisionDebugCommand>);
    static_assert(!CompleteType<Horo::Editor::EditorViewportModel>);
    static_assert(!CompleteType<Horo::Editor::EnvironmentQueryEditRequest>);
    static_assert(!CompleteType<Horo::Editor::InspectorExtensionEdit>);
    static_assert(CompleteType<Horo::Editor::EnvironmentQueryPreviewRequest>);
    static_assert(!CompleteType<Horo::Editor::PhysicsInspectorValues>);
    static_assert(!CompleteType<Horo::Editor::PhysicsInspectorRequest>);
    static_assert(!CompleteType<Horo::Editor::PrefabDocumentFence>);
    static_assert(!CompleteType<Horo::Editor::PrefabWorkspaceDocumentRequest>);
    static_assert(!CompleteType<Horo::Editor::WorldSourceToolCommand>);
    static_assert(!CompleteType<Horo::Editor::PrefabDocumentSnapshot>);
    static_assert(!CompleteType<Horo::Editor::PrefabExternalComparison>);
    static_assert(!CompleteType<Horo::Editor::PrefabExternalDifferences>);
    static_assert(!CompleteType<Horo::Editor::SceneObjectLightPreview>);
    static_assert(!CompleteType<Horo::Editor::SceneObjectTransformPreview>);
    static_assert(!CompleteType<Horo::Editor::WorldBrowserSnapshot>);
    static_assert(!CompleteType<Horo::Editor::WorldLayerIntent>);
    static_assert(!CompleteType<Horo::WorldStreaming::WorldLayerDescriptor>);
    static_assert(!CompleteType<Horo::Editor::StateMachineEditRequest>);
    static_assert(!CompleteType<Horo::Editor::TaskDecisionCreationRequest>);
    static_assert(!CompleteType<Horo::Editor::WorkspaceAiAuthoringRequests>);
    static_assert(!CompleteType<Horo::Runtime::RigidBodyComponent>);
    static_assert(!CompleteType<Horo::Runtime::CameraComponent>);
    static_assert(CompleteType<Horo::Runtime::LightComponent>);
    static_assert(!CompleteType<Horo::Runtime::TriggerVolumeComponent>);
    static_assert(!CompleteType<Horo::Runtime::AudioSourceComponent>);
    static_assert(!CompleteType<Horo::Runtime::AudioListenerComponent>);
    static_assert(CompleteType<Horo::Runtime::PrimitiveId>);
    static_assert(!CompleteType<Horo::Runtime::PrimitiveCatalog>);
    static_assert(!CompleteType<Horo::Runtime::PrimitiveDescriptor>);
    static_assert(!CompleteType<Horo::Runtime::CharacterControllerComponent>);
    static_assert(!CompleteType<Horo::Runtime::UiCanvasComponent>);
    static_assert(!CompleteType<Horo::Gameplay::BehaviorComponent>);
    static_assert(!CompleteType<Horo::Gameplay::BehaviorField>);
}  // namespace
