#include "Horo/Editor/PartitionedWorldWorkspace.h"
#include "Horo/Editor/WorldStreamingPreview.h"
#include "Horo/Runtime/Scene/RuntimeScene.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "editor/screens/workspace/screen/EditorWorkspaceDependencies.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/viewport/WorldSourceToolCommand.h"
#include "editor/screens/workspace/world/WorldWorkspacePresentation.h"

#include <catch2/catch_test_macros.hpp>
#include <limits>
#include <memory>
#include <utility>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;
    namespace WS = WorldStreaming;
    using Point = Math::WorldCoordinate64;

    Assets::AssetId Owner() {
        std::array<std::uint8_t, 16> bytes{};
        bytes[0] = 17;
        return Assets::AssetId::FromBytes(bytes);
    }

    PartitionedWorldDocument Document() {
        return {.settings = {.partition = WS::WorldPartitionId::Create(Owner().Bytes()).Value(),
                             .bounds = {},
                             .grid = WS::WorldCellQuantizationPolicy::Create({}, 1000, {-1, 1, -1, 1, -1, 1}, 1).Value()}};
    }

    WorldSourceToolCommand Create(const WorldViewportBinding &binding) {
        const PartitionedWorldSource source{.shape = WS::StreamingSourceSphere{binding.globalOrigin, 1000},
                                            .priority = WS::StreamingSourcePriority::Create(1).Value()};
        return {.action = WorldSourceToolAction::Create,
                .expected = binding.snapshot->fence,
                .draft = std::make_shared<const PartitionedWorldSource>(source),
                .globalOrigin = binding.globalOrigin,
                .viewRevision = binding.viewRevision};
    }

    void ProcessSource(EditorWorkspaceController &controller, WorldSourceToolCommand request) {
        controller.ProcessCommand({.command = EditorWorkspaceViewCommand::WorldSourceTool,
                                   .worldSource = std::make_shared<const WorldSourceToolCommand>(std::move(request))});
    }

    TEST_CASE("Viewport source commands use the composed canonical owner and exact world view", "[editor][world_document][viewport]") {
        PartitionedWorldWorkspace world{Owner()};
        auto root = world.Open(Document()).Value();
        Runtime::RuntimeSceneService runtime;
        EditorWorkspaceController controller{"test-project", runtime, {}, {.world = {.partitionedWorld = &world}}};
        const WorldViewportBinding binding{root, Point::FromMillimeters(9'000'000'000'000'000, 0, 0), 1};
        REQUIRE(controller.SetWorldViewportBinding(binding).HasValue());
        ProcessSource(controller, Create(binding));
        const auto sourceRoot = world.Snapshot().Value();
        REQUIRE(sourceRoot->document.sources.size() == 1);
        CHECK(controller.ViewModel().World().viewport.snapshot == sourceRoot);
        CHECK(std::get<WS::StreamingSourceSphere>(sourceRoot->document.sources[0].shape).center == binding.globalOrigin);
        ProcessSource(controller, Create(binding));
        REQUIRE(controller.ViewModel().World().sourceError.has_value());
        CHECK(controller.ViewModel().World().sourceError->code.Value() == "world_document.stale");
        CHECK(world.Snapshot().Value() == sourceRoot);
        WorldViewportBinding replacement{sourceRoot, Point::FromMillimeters(9'000'000'000'001'000, 0, 0), 1};
        CHECK(controller.SetWorldViewportBinding(replacement).HasError());
        replacement.viewRevision = 2;
        REQUIRE(controller.SetWorldViewportBinding(replacement).HasValue());
        auto oldView = Create(binding);
        oldView.expected = sourceRoot->fence;
        ProcessSource(controller, std::move(oldView));
        CHECK(controller.ViewModel().World().sourceError->code.Value() == "world_document.stale");
        CHECK(world.Snapshot().Value() == sourceRoot);
        auto undo = Create(replacement);
        undo.action = WorldSourceToolAction::Undo;
        ProcessSource(controller, std::move(undo));
        CHECK(world.Snapshot().Value()->document.sources.empty());
        CHECK(controller.ViewModel().World().viewport.snapshot == world.Snapshot().Value());
    }

    TEST_CASE("Viewport source binding detaches before the canonical owner is destroyed", "[editor][world_document][viewport]") {
        auto world = std::make_unique<PartitionedWorldWorkspace>(Owner());
        const auto root = world->Open(Document()).Value();
        Runtime::RuntimeSceneService runtime;
        EditorWorkspaceController controller{"test-project", runtime, {}, {.world = {.partitionedWorld = world.get()}}};
        const WorldViewportBinding binding{root, {}, 1};
        REQUIRE(controller.SetWorldViewportBinding(binding).HasValue());
        controller.DetachWorldSourceOwner();
        world.reset();
        controller.RefreshWorldSourceProjection();
        ProcessSource(controller, Create(binding));
        CHECK_FALSE(controller.ViewModel().World().viewport.snapshot);
        CHECK(controller.ViewModel().World().sourceError->code.Value() == "world_document.lifecycle");
        CHECK(root->document.sources.empty());
    }

    TEST_CASE("Actual controller world owner binding rejects implicit replacement and malformed edits",
              "[editor][world_document][viewport]") {
        Runtime::RuntimeSceneService runtime;
        EditorWorkspaceController controller{"test-project", runtime, {}, {.world = {.documentSessionOwner = Owner()}}};
        auto &canonical = controller.WorldDocuments();
        auto root = canonical.Open(Document()).Value();
        const WorldViewportBinding binding{root, {}, 1};
        REQUIRE(controller.SetWorldViewportBinding(canonical, binding).HasValue());
        ProcessSource(controller, Create(binding));
        REQUIRE(controller.HasDirtyWorldDocuments());
        root = canonical.Snapshot().Value();
        auto malformed = Create({root, {}, 1});
        malformed.action = WorldSourceToolAction::Edit;
        malformed.source = root->document.sources[0].id;
        malformed.draft.reset();
        ProcessSource(controller, std::move(malformed));
        CHECK(controller.ViewModel().World().sourceError->code.Value() == "world_document.invalid");
        CHECK(canonical.Snapshot().Value() == root);
        const auto replacement = canonical.Replace(Document(), root->fence, WorldDocumentDisposition::Discard).Value();
        controller.RefreshWorldSourceProjection();
        CHECK_FALSE(controller.ViewModel().World().viewport.snapshot);
        CHECK(controller.SetWorldViewportBinding(canonical, {replacement, {}, 1}).HasError());
        ProcessSource(controller, Create({replacement, {}, 1}));
        CHECK(controller.ViewModel().World().sourceError->code.Value() == "world_document.lifecycle");
        REQUIRE(controller.SetWorldViewportBinding(canonical, {replacement, {}, 2}).HasValue());
        ProcessSource(controller, Create({replacement, {}, 2}));
        CHECK(canonical.Snapshot().Value()->document.sources.size() == 1);
    }

    TEST_CASE("Source bindings reject missing foreign and closed owners without retargeting", "[editor][world_document][viewport]") {
        PartitionedWorldWorkspace world{Owner()};
        const auto root = world.Open(Document()).Value();
        Runtime::RuntimeSceneService runtime;
        EditorWorkspaceController controller{"test-project", runtime};
        const WorldViewportBinding binding{root, {}, 1};
        CHECK(controller.SetWorldViewportBinding(binding).HasError());
        REQUIRE(controller.SetWorldViewportBinding(world, binding).HasValue());
        CHECK(controller.SetWorldViewportBinding(world, {{}, {}, 2}).HasError());
        CHECK(controller.SetWorldViewportBinding(world, {root, {}, 0}).HasError());
        auto bytes = Owner().Bytes();
        bytes[0] = 18;
        PartitionedWorldWorkspace foreign{Assets::AssetId::FromBytes(bytes)};
        const auto foreignRoot = foreign.Open(Document()).Value();
        CHECK(controller.SetWorldViewportBinding(foreign, {foreignRoot, {}, 2}).HasError());
        CHECK(controller.ViewModel().World().viewport.snapshot == root);
        REQUIRE(world.Close(root->fence, WorldDocumentDisposition::Discard).HasValue());
        CHECK(controller.SetWorldViewportBinding(world, binding).HasError());
        controller.RefreshWorldSourceProjection();
        CHECK_FALSE(controller.ViewModel().World().viewport.snapshot);
        CHECK(foreign.Snapshot().Value() == foreignRoot);
    }

    TEST_CASE("Source command rejection preserves root when identity space or semantic action is unavailable",
              "[editor][world_document][viewport]") {
        PartitionedWorldWorkspace world{Owner()};
        auto document = Document();
        document.sources.push_back({.id = WS::StreamingSourceId::Create(std::numeric_limits<std::uint64_t>::max()).Value(),
                                    .revision = WS::StreamingSourceRevision::Create(1).Value(),
                                    .shape = WS::StreamingSourceSphere{{}, 1000},
                                    .priority = WS::StreamingSourcePriority::Create(1).Value()});
        const auto root = world.Open(document).Value();
        Runtime::RuntimeSceneService runtime;
        EditorWorkspaceController controller{"test-project", runtime, {}, {.world = {.partitionedWorld = &world}}};
        const WorldViewportBinding binding{root, {}, 1};
        REQUIRE(controller.SetWorldViewportBinding(binding).HasValue());
        ProcessSource(controller, Create(binding));
        REQUIRE(controller.ViewModel().World().sourceError.has_value());
        CHECK(controller.ViewModel().World().sourceError->code.Value() == "world_document.exhausted");
        CHECK(world.Snapshot().Value() == root);
        auto unsupported = Create(binding);
        unsupported.action = static_cast<WorldSourceToolAction>(255);
        ProcessSource(controller, std::move(unsupported));
        CHECK(controller.ViewModel().World().sourceError->code.Value() == "world_document.unsupported");
        CHECK(world.Snapshot().Value() == root);
        controller.ProcessCommand({.command = EditorWorkspaceViewCommand::WorldSourceTool});
        CHECK(controller.ViewModel().World().sourceError->code.Value() == "world_document.lifecycle");
        CHECK(world.Snapshot().Value() == root);
    }

}  // namespace

TEST_CASE("Registered workspace streaming capture uses its composed bridge and clears on document detach",
          "[editor][viewport][streaming_preview]") {
    using namespace Horo;
    using namespace Horo::Editor;
    PartitionedWorldWorkspace world{Owner()};
    const auto root = world.Open(Document()).Value();
    Runtime::RuntimeSceneService runtime;
    WorldStreamingPreviewHost capture;
    EditorWorkspaceController controller{"test-project",
                                         runtime,
                                         {},
                                         {.world = {.partitionedWorld = &world, .streamingPreview = &capture}}};
    REQUIRE(controller.SetWorldViewportBinding({root, {}, 1}).HasValue());
    controller.RefreshWorldDocumentProjection();
    CHECK_FALSE(controller.ViewModel().World().streamingPreview);
    REQUIRE(controller.ViewModel().World().streamingPreviewError);
    CHECK(controller.ViewModel().World().streamingPreviewError->code.Value() == WorldDocumentErrors::Lifecycle.code.Value());
    REQUIRE(world.Close(root->fence).HasValue());
    controller.RefreshWorldDocumentProjection();
    CHECK_FALSE(controller.ViewModel().World().viewport.snapshot);
    CHECK_FALSE(controller.ViewModel().World().streamingPreview);
    CHECK_FALSE(controller.ViewModel().World().streamingPreviewError);
    controller.DetachWorldSourceOwner();
    CHECK_FALSE(controller.ViewModel().World().streamingPreview);
}
