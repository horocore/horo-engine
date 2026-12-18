#include "EditorWorkspaceControllerPolicyTestSupport.h"
#include "Horo/Assets/AssetRegistry.h"
#include "Horo/Editor/ProjectMutation.h"
#include "Horo/Editor/SequenceDocument.h"
#include "Horo/Editor/WorkspaceDocumentTab.h"
#include "SequenceDocumentTestSupport.h"
#include "editor/core/project_model/SceneObjectPresentation.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/assets/browser/ContentBrowserWorkspacePresentation.h"
#include "editor/screens/workspace/docking/WorkspacePathText.h"
#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/AssetBrowserWorkspaceCommand.h"
#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/grid/AssetBrowserInteractionSession.h"
#include "editor/screens/workspace/panels/viewport/visualizers/light/ViewportLightPresentation.h"
#include "editor/screens/workspace/sequence/SequenceWorkspaceDocument.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>

namespace {
    using namespace Horo::Editor;

    struct SequenceProject {
        std::filesystem::path root =
            std::filesystem::temp_directory_path() /
            ("horo-sequence-workspace-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));

        SequenceProject() {
            std::filesystem::create_directories(root);
        }

        ~SequenceProject() {
            std::error_code error;
            std::filesystem::remove_all(root, error);
        }

        void Write(const char *name, const std::string &bytes) const {
            std::ofstream output(root / name, std::ios::binary);
            output << bytes;
            REQUIRE(static_cast<bool>(output));
        }
    };

    EditorWorkspaceViewCommandData Open(const char *name) {
        EditorWorkspaceViewCommandData command;
        command.command = EditorWorkspaceViewCommand::OpenSourceFile;
        command.sourceOpenRequest = SourceOpenRequest{.path = name, .origin = SourceOpenOrigin::AssetActivation};
        return command;
    }

    float PreviewIntensity(const EditorWorkspaceViewModel &view, SceneObjectId id) {
        const auto found = std::ranges::find(view.viewportLights, id, &ViewportLightPresentation::object);
        REQUIRE(found != view.viewportLights.end());
        return found->light.intensity;
    }

    void VerifyNativeFocusHandoff(HoroEditorWorkspaceControllerPolicyTests::FocusedWorkspaceController &controller,
                                  const DocumentInstanceId instance, const EditorWorkspaceViewCommandData &scrub) {
        EditorWorkspaceViewCommandData native;
        native.command = EditorWorkspaceViewCommand::ChangeActivePanel;
        native.targetIndex = 3;
        native.stringPayload = "horo.viewport";
        controller.ProcessCommand(native);
        CHECK_FALSE(controller.ViewModel().ActiveDocument());
        controller.ProcessCommand(scrub);
        CHECK(controller.ViewModel().sequenceDocuments.front().timeline.playhead == 100);
        EditorWorkspaceViewCommandData focus;
        focus.command = EditorWorkspaceViewCommand::FocusWorkspaceDocument;
        focus.documentInstance = instance;
        controller.ProcessCommand(focus);
        CHECK(controller.ViewModel().ActiveDocument() == instance);
    }
}  // namespace

TEST_CASE("Sequence asset activation opens focuses and closes actual document tabs", "[unit][editor][sequence]") {
    SequenceProject project;
    project.Write("intro.hsequence", SequenceDocumentTests::Source());
    project.Write("alias.hsequence", SequenceDocumentTests::Source());
    bool external = false;
    HoroEditorWorkspaceControllerPolicyTests::FocusedWorkspaceController controller(project.root, {}, [&](const auto &) {
        external = true;
        return true;
    });
    controller.ProcessCommand(Open("intro.hsequence"));
    REQUIRE(controller.ViewModel().sequenceDocuments.size() == 1);
    REQUIRE(controller.ViewModel().DocumentTabs().size() == 1);
    const auto instance = controller.ViewModel().sequenceDocuments.front().source->identity.instance;
    CHECK(controller.ViewModel().ActiveDocument() == instance);
    CHECK_FALSE(external);
    CHECK_FALSE(controller.ViewModel().isDirty);
    controller.ProcessCommand(Open("alias.hsequence"));
    REQUIRE(controller.ViewModel().sequenceDocuments.size() == 1);
    CHECK(controller.ViewModel().ActiveDocument() == instance);

    EditorWorkspaceViewCommandData scrub;
    scrub.command = EditorWorkspaceViewCommand::UpdateSequenceTimeline;
    scrub.documentInstance = instance;
    scrub.sequenceTimeline = SequenceTimelineState{.firstFrame = 60, .playhead = 100, .zoom = 2.0};
    controller.ProcessCommand(scrub);
    CHECK(controller.ViewModel().sequenceDocuments.front().timeline.playhead == 100);
    CHECK_FALSE(controller.ViewModel().isDirty);
    CHECK_FALSE(controller.ViewModel().canUndo);
    controller.ProcessCommand(Open("intro.hsequence"));
    CHECK(controller.ViewModel().sequenceDocuments.front().timeline.playhead == 100);
    VerifyNativeFocusHandoff(controller, instance, scrub);
    project.Write("intro.hsequence", SequenceDocumentTests::Source() + "\n");
    controller.ProcessCommand(Open("intro.hsequence"));
    CHECK(controller.ViewModel().contentBrowserOperationError == "workspace.sequence.conflict");
    CHECK(controller.ViewModel().sequenceDocuments.size() == 1);
    EditorWorkspaceViewCommandData close;
    close.command = EditorWorkspaceViewCommand::CloseWorkspaceDocument;
    close.documentInstance = instance;
    controller.ProcessCommand(close);
    CHECK(controller.ViewModel().sequenceDocuments.empty());
    CHECK(controller.ViewModel().DocumentTabs().empty());
    CHECK_FALSE(controller.ViewModel().ActiveDocument());
    controller.ProcessCommand(Open("intro.hsequence"));
    REQUIRE(controller.ViewModel().sequenceDocuments.size() == 1);
    CHECK(controller.ViewModel().sequenceDocuments.front().source->identity.instance != instance);
    controller.ProcessCommand(scrub);
    CHECK(controller.ViewModel().sequenceDocuments.front().timeline.playhead == 0);
}

TEST_CASE("Malformed sequence activation rolls back its identity and leaves other tabs usable", "[unit][editor][sequence]") {
    SequenceProject project;
    project.Write("bad.hsequence", "{}");
    HoroEditorWorkspaceControllerPolicyTests::FocusedWorkspaceController controller(project.root);
    controller.ProcessCommand(Open("bad.hsequence"));
    CHECK(controller.ViewModel().sequenceDocuments.empty());
    CHECK(controller.ViewModel().DocumentTabs().empty());
    CHECK(controller.ViewModel().contentBrowserOperationError == "workspace.sequence.invalid");
    project.Write("bad.hsequence", SequenceDocumentTests::Source());
    controller.ProcessCommand(Open("bad.hsequence"));
    REQUIRE(controller.ViewModel().sequenceDocuments.size() == 1);
}

TEST_CASE("Sequence recording follows committed inspector and gizmo changes across viewport focus", "[unit][editor][sequence]") {
    using namespace Horo;
    using namespace Cinematic;
    SequenceProject project;
    project.Write("intro.hsequence", SequenceDocumentTests::Source());
    HoroEditorWorkspaceControllerPolicyTests::FocusedWorkspaceController controller(project.root);
    controller.ProcessCommand(
        {.command = EditorWorkspaceViewCommand::CreatePrimitive, .primitivePayload = Runtime::PrimitiveId{"primitive.object.light_point"}});
    const auto light = controller.ViewModel().objects.back();
    REQUIRE(light.components.light);
    controller.ProcessCommand(Open("intro.hsequence"));
    REQUIRE(controller.ViewModel().sequenceDocuments.size() == 1);
    const auto session = [&]() -> const SequenceWorkspaceDocument & {
        return controller.ViewModel().sequenceDocuments.at(0);
    };
    const auto original = session().source;
    EditorWorkspaceViewCommandData arm;
    arm.command = EditorWorkspaceViewCommand::UpdateSequenceTimeline;
    arm.documentInstance = original->identity.instance;
    arm.sequenceTimeline = SequenceTimelineState{.playhead = 37, .recording = true};
    controller.ProcessCommand(arm);
    EditorWorkspaceViewCommandData viewport;
    viewport.command = EditorWorkspaceViewCommand::ChangeActivePanel;
    viewport.targetIndex = 3;
    viewport.stringPayload = "horo.viewport";
    controller.ProcessCommand(viewport);
    auto transform = light.localTransform;
    transform.translation.x = 42;
    controller.ProcessCommand(
        {.command = EditorWorkspaceViewCommand::PreviewObjectTransform, .objectPayload = light.id, .transformPayload = transform});
    CHECK(session().source == original);
    controller.ProcessCommand(
        {.command = EditorWorkspaceViewCommand::CommitObjectTransform, .objectPayload = light.id, .transformPayload = transform});
    auto value = *light.components.light;
    value.intensity += 2;
    controller.ProcessCommand(
        {.command = EditorWorkspaceViewCommand::UpdateLightComponent, .objectPayload = light.id, .lightPayload = value});
    const auto &tracks = session().source->asset.Data().tracks;
    const auto first = original->asset.Data().tracks.size();
    REQUIRE(tracks.size() == first + 11);
    CHECK(tracks[first].binding == SequenceChannelBinding{light.id.value, SequenceChannel::TranslationX});
    CHECK(tracks[first].keys.front().value == 42);
    CHECK(tracks.back().binding == SequenceChannelBinding{light.id.value, SequenceChannel::LightIntensity});
    CHECK(tracks.back().keys.front().time == 37);
    CHECK(tracks.back().keys.front().value == value.intensity);
    controller.ProcessCommand({.command = EditorWorkspaceViewCommand::FocusWorkspaceDocument, .documentInstance = arm.documentInstance});
    arm.sequenceTimeline->edit = SequenceEdit::Undo;
    controller.ProcessCommand(arm);
    CHECK(session().source == original);
}

TEST_CASE("Sequence save all and autosave preserve the draft on external replacement", "[unit][editor][sequence]") {
    SequenceProject project;
    project.Write("intro.hsequence", SequenceDocumentTests::Source());
    HoroEditorWorkspaceControllerPolicyTests::FocusedWorkspaceController controller(project.root);
    controller.ProcessCommand(Open("intro.hsequence"));
    REQUIRE(controller.ViewModel().sequenceDocuments.size() == 1);
    const auto session = [&]() -> const SequenceWorkspaceDocument & {
        return controller.ViewModel().sequenceDocuments.at(0);
    };
    EditorWorkspaceViewCommandData command;
    command.command = EditorWorkspaceViewCommand::UpdateSequenceTimeline;
    command.documentInstance = session().source->identity.instance;
    command.sequenceTimeline = SequenceTimelineState{.edit = SequenceEdit::AddProperty};
    controller.ProcessCommand(command);
    REQUIRE(controller.HasDirtySourceDocuments());
    REQUIRE(controller.SaveSourceDocuments().HasValue());
    CHECK_FALSE(controller.HasDirtySourceDocuments());
    controller.ProcessCommand(command);
    controller.Controller().UpdateSourceAutosave(3.0F, 2);
    CHECK_FALSE(controller.HasDirtySourceDocuments());
    auto disk = SequenceDocument::Open(session().source->identity, session().path);
    REQUIRE(disk.HasValue());
    CHECK(disk.Value().asset.Data() == session().source->asset.Data());
    controller.ProcessCommand(command);
    const auto draft = session().source;
    project.Write("intro.hsequence", SequenceDocumentTests::Source());
    CHECK(controller.SaveSourceDocuments().HasError());
    CHECK(controller.HasDirtySourceDocuments());
    CHECK(session().timeline.conflict);
    CHECK(session().source == draft);
    command.sequenceTimeline->edit = SequenceEdit::Reload;
    controller.ProcessCommand(command);
    CHECK_FALSE(controller.HasDirtySourceDocuments());
    command.sequenceTimeline->edit = SequenceEdit::Undo;
    controller.ProcessCommand(command);
    CHECK(controller.HasDirtySourceDocuments());
    CHECK(session().source->asset.Data() == draft->asset.Data());
}

namespace {
    void VerifySequenceDuplicate(EditorWorkspaceController &controller, const Horo::Assets::AssetRegistry &registry,
                                 const std::filesystem::path &assets, const SequenceDocument &original) {
        controller.ProcessCommand({.command = EditorWorkspaceViewCommand::DuplicateContentBrowserAsset,
                                   .stringPayload = WorkspacePathText(assets / "Opening.hsequence")});
        INFO(controller.ViewModel().contentBrowserOperationError);
        const auto snapshot = registry.Snapshot();
        const auto *record = snapshot.FindByPath("assets/Opening (1).hsequence");
        REQUIRE(record);
        REQUIRE(record->id != original.asset.Data().asset);
        controller.ProcessCommand(Open("assets/Opening (1).hsequence"));
        REQUIRE(controller.ViewModel().sequenceDocuments.size() == 2);
        const auto &copy = controller.ViewModel().sequenceDocuments.back().source->asset.Data();
        CHECK(copy.asset == record->id);
        CHECK(copy.sequence != original.asset.Data().sequence);
        CHECK(copy.tracks == original.asset.Data().tracks);
    }
}  // namespace

TEST_CASE("Sequence creation publishes one registered source and opens the new document", "[unit][editor][sequence]") {
    using namespace Horo;
    SequenceProject project;
    const auto assets = project.root / "assets";
    std::filesystem::create_directories(assets);
    std::filesystem::create_directories(project.root / ".horo/local");
    project.Write("assets/legacy.hsequence", SequenceDocumentTests::Source());
    Assets::AssetRegistry registry;
    const auto loaded = Assets::RebuildAssetRegistry(registry, project.root, Assets::AssetRegistryOpenMode::Edit);
    REQUIRE(loaded.HasValue());
    REQUIRE(loaded.Value().status == Assets::AssetRegistryBuildStatus::Complete);
    CHECK(loaded.Value().registeredAssets == 0);
    NativeDurableFileSystem files;
    ProjectMutationCoordinator mutations{files};
    Runtime::RuntimeSceneService runtime;
    CancellationSource cancellation;
    REQUIRE(runtime.Startup(cancellation.Token()).HasValue());
    EditorWorkspaceController controller{project.root,
                                         runtime,
                                         registry.Snapshot(),
                                         {.assets = {.mutableAssetRegistry = &registry}, .mutations = &mutations, .durableFiles = &files}};
    REQUIRE(controller.ViewModel().ContentBrowser().canCreateSequence);
    AssetBrowserInteractionSession session;
    session.OpenCreateSequence(WorkspacePathText(assets));
    const auto create = ToWorkspaceCommand(session.CreateSequence(*session.State().sequenceDirectory, "Opening"));
    REQUIRE(create.command == EditorWorkspaceViewCommand::CreateSequenceAsset);
    session.OpenCreateFolder();
    CHECK_FALSE(session.State().sequenceDirectory);
    controller.ProcessCommand(create);
    INFO(controller.ViewModel().contentBrowserOperationError);
    REQUIRE(controller.ViewModel().sequenceDocuments.size() == 1);
    const auto document = controller.ViewModel().sequenceDocuments.front().source;
    CHECK(controller.ViewModel().ActiveDocument() == document->identity.instance);
    const auto snapshot = registry.Snapshot();
    const auto *record = snapshot.FindByPath("assets/Opening.hsequence");
    REQUIRE(record);
    CHECK(record->type.Value() == "core.sequence");
    CHECK(record->id == document->asset.Data().asset);
    CHECK(document->asset.Data().name == "Opening");
    CHECK(std::filesystem::is_regular_file(assets / "Opening.hsequence.horo"));
    controller.ProcessCommand(create);
    CHECK(controller.ViewModel().contentBrowserOperationError == "workspace.content_browser.operation.name_exists");
    CHECK(registry.Snapshot().Revision() == snapshot.Revision());
    CHECK(controller.ViewModel().sequenceDocuments.size() == 1);
    controller.ProcessCommand(ToWorkspaceCommand(session.CreateSequence(WorkspacePathText(project.root), "Outside")));
    CHECK_FALSE(std::filesystem::exists(project.root / "Outside.hsequence"));
    VerifySequenceDuplicate(controller, registry, assets, *document);
}

TEST_CASE("A conflicting sequence does not delay a second draft due on the same frame", "[unit][editor][sequence]") {
    SequenceProject project;
    project.Write("intro.hsequence", SequenceDocumentTests::Source());
    auto second = SequenceDocumentTests::Source();
    second.replace(second.find("000000000001"), 12, "000000000002");
    project.Write("outro.hsequence", second);
    HoroEditorWorkspaceControllerPolicyTests::FocusedWorkspaceController controller(project.root);
    for (const auto *path : {"intro.hsequence", "outro.hsequence"}) {
        controller.ProcessCommand(Open(path));
        EditorWorkspaceViewCommandData command;
        command.command = EditorWorkspaceViewCommand::UpdateSequenceTimeline;
        command.documentInstance = controller.ViewModel().ActiveDocument();
        command.sequenceTimeline = SequenceTimelineState{.edit = SequenceEdit::AddProperty};
        controller.ProcessCommand(command);
    }
    const auto &sessions = controller.ViewModel().sequenceDocuments;
    REQUIRE(sessions.size() == 2);
    project.Write("intro.hsequence", SequenceDocumentTests::Source() + "\n");
    controller.Controller().UpdateSourceAutosave(2.0F, 2);
    REQUIRE(sessions.front().timeline.conflict);
    CHECK(sessions.back().history.Dirty());
    controller.Controller().UpdateSourceAutosave(0.01F, 2);
    CHECK(sessions.front().history.Dirty());
    CHECK_FALSE(sessions.back().history.Dirty());
    const auto disk = SequenceDocument::Open(sessions.back().source->identity, sessions.back().path);
    REQUIRE(disk.HasValue());
    CHECK(disk.Value().asset.Data() == sessions.back().source->asset.Data());
}

TEST_CASE("Timeline scrubbing previews multiple lights together and restores authored intensities", "[unit][editor][sequence]") {
    using namespace Horo;
    using namespace Cinematic;
    SequenceProject project;
    HoroEditorWorkspaceControllerPolicyTests::FocusedWorkspaceController controller(project.root);
    auto data = SequenceDocumentTests::Asset().Data();
    data.tracks.clear();
    std::array<SceneObjectId, 2> ids{};
    std::array<float, 2> original{};
    for (std::size_t i = 0; i < ids.size(); ++i) {
        controller.ProcessCommand({.command = EditorWorkspaceViewCommand::CreatePrimitive,
                                   .primitivePayload = Runtime::PrimitiveId{"primitive.object.light_point"}});
        const auto &light = controller.ViewModel().objects.back();
        REQUIRE(light.components.light);
        ids[i] = light.id;
        original[i] = light.components.light->intensity;
        const float start = i == 0 ? 4.0F : 15.0F;
        data.tracks.push_back({.id = {i + 1, 1},
                               .type = SequenceTrackType::Property,
                               .keyframeCount = 2,
                               .keys = {{0, start}, {10, start + 10}},
                               .binding = {light.id.value, SequenceChannel::LightIntensity}});
    }
    std::ranges::reverse(data.tracks);
    const auto source = SequenceAsset::Create(std::move(data));
    REQUIRE(source.HasValue());
    const auto bytes = SerializeSequenceAsset(source.Value());
    REQUIRE(bytes.HasValue());
    project.Write("lighting.hsequence", bytes.Value());
    controller.ProcessCommand(Open("lighting.hsequence"));
    EditorWorkspaceViewCommandData scrub;
    scrub.command = EditorWorkspaceViewCommand::UpdateSequenceTimeline;
    scrub.documentInstance = controller.ViewModel().ActiveDocument();
    REQUIRE(scrub.documentInstance);
    scrub.sequenceTimeline = SequenceTimelineState{.playhead = 5};
    controller.ProcessCommand(scrub);
    CHECK(PreviewIntensity(controller.ViewModel(), ids[0]) == 9);
    CHECK(PreviewIntensity(controller.ViewModel(), ids[1]) == 20);
    scrub.sequenceTimeline->soloTrack = 1;
    controller.ProcessCommand(scrub);
    CHECK(PreviewIntensity(controller.ViewModel(), ids[0]) == 9);
    CHECK(PreviewIntensity(controller.ViewModel(), ids[1]) == original[1]);
    controller.ProcessCommand({.command = EditorWorkspaceViewCommand::CloseSequenceDocument, .documentInstance = scrub.documentInstance});
    CHECK(PreviewIntensity(controller.ViewModel(), ids[0]) == original[0]);
    CHECK(PreviewIntensity(controller.ViewModel(), ids[1]) == original[1]);
}

TEST_CASE("Timeline history restores the selected key controls and drops removed track filters", "[unit][editor][sequence]") {
    SequenceProject project;
    project.Write("take.hsequence", SequenceDocumentTests::Source());
    HoroEditorWorkspaceControllerPolicyTests::FocusedWorkspaceController controller(project.root);
    controller.ProcessCommand(Open("take.hsequence"));
    REQUIRE(controller.ViewModel().sequenceDocuments.size() == 1);
    const auto timeline = [&] {
        return controller.ViewModel().sequenceDocuments.front().timeline;
    };
    const auto apply = [&](SequenceEdit edit, SequenceTimelineState state) {
        state.edit = edit;
        EditorWorkspaceViewCommandData command;
        command.command = EditorWorkspaceViewCommand::UpdateSequenceTimeline;
        command.documentInstance = controller.ViewModel().ActiveDocument();
        command.sequenceTimeline = state;
        controller.ProcessCommand(command);
    };

    apply(SequenceEdit::AddProperty, timeline());
    auto key = timeline();
    REQUIRE(key.selectedTrack != 0);
    key.playhead = 5;
    key.value = 2.5F;
    key.soloTrack = key.selectedTrack;
    apply(SequenceEdit::SetKey, key);
    key.value = 8.0F;
    key.interpolation = Horo::Cinematic::CurveInterpolation::CubicBezier;
    key.outgoingFrames = 2;
    key.outgoing = 1.5F;
    apply(SequenceEdit::SetKey, key);
    REQUIRE(timeline().value == 8.0F);

    apply(SequenceEdit::Undo, timeline());
    CHECK(timeline().value == 2.5F);
    CHECK(timeline().interpolation == Horo::Cinematic::CurveInterpolation::Linear);
    CHECK(timeline().outgoingFrames == 0);
    CHECK(timeline().outgoing == 0);
    CHECK(timeline().soloTrack == key.selectedTrack);
    apply(SequenceEdit::Redo, timeline());
    CHECK(timeline().value == 8.0F);
    CHECK(timeline().outgoing == 1.5F);
    CHECK(timeline().outgoingFrames == 2);

    for (int step = 0; step < 3; ++step)
        apply(SequenceEdit::Undo, timeline());
    CHECK(timeline().selectedTrack == 0);
    CHECK(timeline().soloTrack == 0);
    CHECK(timeline().playhead == 5);
    apply(SequenceEdit::AddProperty, timeline());
    CHECK(timeline().selectedTrack == key.selectedTrack);
    CHECK(timeline().value == 0);
}

TEST_CASE("History restores the exact camera cut independently of the selected lane", "[unit][editor][sequence]") {
    auto data = SequenceDocumentTests::Asset().Data();
    data.tracks[2].cuts = {{5, 73}};
    const auto restored = Horo::Cinematic::SequenceAsset::Create(std::move(data));
    REQUIRE(restored.HasValue());
    SequenceTimelineState state{.playhead = 5, .selectedTrack = 11, .mutedTrack = 99, .cameraPreview = true, .cameraObject = 85};
    RestoreTimelineSelection(restored.Value(), state);
    CHECK(state.cameraObject == 73);
    CHECK_FALSE(state.cameraPreview);
    CHECK(state.selectedTrack == 11);
    CHECK(state.mutedTrack == 0);
    state.playhead = 6;
    RestoreTimelineSelection(restored.Value(), state);
    CHECK(state.cameraObject == 0);
}
