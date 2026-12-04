#include "../runtime/world_streaming/WorldArtifactCodecTestSupport.h"
#include "Horo/Runtime/Scene/RuntimeScene.h"
#include "Horo/Editor/WorldStreamingPreviewRuntime.h"
#include "Horo/Editor/PartitionedWorldWorkspace.h"
#include "Horo/Platform/NativeProjectReadFiles.h"
#include "OwnedTestDirectory.h"
#include "WorldCompositionSourceTestSupport.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "editor/screens/workspace/screen/EditorWorkspaceDependencies.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/world/WorldWorkspacePresentation.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/viewport/WorldSourceToolCommand.h"

#include <catch2/catch_test_macros.hpp>
#include <fstream>
#include <memory>

namespace Horo::Editor {
    namespace {
        namespace WS = WorldStreaming;

        struct NativeProject {
            Horo::Tests::OwnedTestDirectory directory{"streaming preview ü space"};
            WS::ArtifactCodecTestSupport::Fixture artifact;
            WorldStreamingPreviewRuntimePolicy policy = MakeWorldStreamingPreviewRuntimePolicy().Value();
            WorldStreamingPreviewHost bridge;
            Runtime::RuntimeSceneService scene;
            std::unique_ptr<EditorWorkspaceController> controller;

            NativeProject() {
                const auto owner = WS::TestSupport::Asset(9);
                {
                    std::ofstream file{directory.Path() / "source.horoworld"};
                    file << WorldCompositionTests::WorldSource();
                }
                const auto encoded = artifact.Encode();
                {
                    std::ofstream file{directory.Path() / "world.index", std::ios::binary};
                    file.write(reinterpret_cast<const char *>(encoded.bytes.data()), static_cast<std::streamsize>(encoded.bytes.size()));
                }
                const auto files = Platform::CreateNativeProjectReadFiles(directory.Path(), owner.ToString(), 1).Value();
                controller =
                    std::make_unique<EditorWorkspaceController>(directory.Path(), scene, Assets::AssetRegistrySnapshot{},
                                                                EditorWorkspaceDependencies{.world = {.sourceFiles = files,
                                                                                                      .documentSessionOwner = owner,
                                                                                                      .streamingPreviewPolicy = &policy,
                                                                                                      .streamingPreview = &bridge}});
                REQUIRE(controller->OpenWorldCompositionSource("source.horoworld").HasValue());
                const auto root = controller->WorldDocuments().Snapshot().Value();
                PartitionedWorldSource source{.shape = WS::StreamingSourceBox{Math::WorldCoordinate64::FromMillimeters(-1000, 0, 0),
                                                                              Math::WorldCoordinate64::FromMillimeters(999, 999, 999)},
                                              .target = WS::StreamingDesiredResidency::Activated,
                                              .priority = WS::StreamingSourcePriority::Create(1).Value()};
                EditorWorkspaceViewCommandData edit;
                edit.command = EditorWorkspaceViewCommand::WorldSourceTool;
                edit.worldSource = std::make_shared<const WorldSourceToolCommand>(
                    WorldSourceToolCommand{.action = WorldSourceToolAction::Create,
                                           .expected = root->fence,
                                           .draft = std::make_shared<const PartitionedWorldSource>(source),
                                           .globalOrigin = {},
                                           .viewRevision = controller->ViewModel().World().viewport.viewRevision});
                controller->ProcessCommand(edit);
            }

            void Mount() {
                const auto fence = controller->ViewModel().World().viewport.snapshot->fence;
                REQUIRE(controller->MountWorldStreamingPreview("world.index", fence).HasValue());
                for (unsigned frame = 0; frame < 256 && controller->ViewModel().World().streamingPreparing; ++frame)
                    controller->RefreshWorldDocumentProjection();
                REQUIRE_FALSE(controller->ViewModel().World().streamingPreparing);
                REQUIRE_FALSE(controller->ViewModel().World().streamingMountError);
                REQUIRE(controller->ViewModel().World().streamingPreview);
            }
        };

        TEST_CASE("Native project source-to-index mount reaches the registered viewport projection without fake residency",
                  "[editor][streaming_preview][native_mount]") {
            NativeProject project;
            project.Mount();
            const auto geometry = project.controller->ViewModel().World().streamingPreview;
            REQUIRE(geometry->boxes.size() == 2);
            CHECK(geometry->preview->Cells().front().desired->residency == WS::StreamingDesiredResidency::Activated);
            CHECK(geometry->preview->Cells().front().attempts.empty());
            CHECK(project.controller->ViewModel().World().streamingIndexPath == "world.index");
            project.controller->StopWorldStreamingPreview();
            project.controller->RefreshWorldDocumentProjection();
            CHECK_FALSE(project.controller->ViewModel().World().streamingPreview);
            CHECK(geometry->preview->Cells().size() == 2);
        }

        TEST_CASE("Native mount replacement unbinds the old epoch and failed index capture preserves the current mount",
                  "[editor][streaming_preview][native_mount]") {
            NativeProject project;
            project.Mount();
            const auto first = project.controller->ViewModel().World().streamingPreview;
            const auto originalOwner = first->preview->Fence().registry.owner;
            const auto fence = project.controller->ViewModel().World().viewport.snapshot->fence;
            CHECK(project.controller->MountWorldStreamingPreview("../world.index", fence).HasError());
            CHECK(project.controller->ViewModel().World().streamingPreview == first);
            {
                std::ofstream corrupt{project.directory.Path() / "bad.index", std::ios::binary};
                corrupt << "bad index";
            }
            CHECK(project.controller->MountWorldStreamingPreview("bad.index", fence).HasError());
            CHECK(project.controller->ViewModel().World().streamingPreview == first);
            const auto unsupported =
                WS::EncodeWorldIndexArtifact(project.artifact.manifest, "World", WS::WorldIndexCoordinateSystem::RightHandedZUp, {},
                                             project.policy.artifact);
            REQUIRE(unsupported.HasValue());
            {
                std::ofstream file{project.directory.Path() / "z-up.index", std::ios::binary};
                file.write(reinterpret_cast<const char *>(unsupported.Value().bytes.data()),
                           static_cast<std::streamsize>(unsupported.Value().bytes.size()));
            }
            const auto rejected = project.controller->MountWorldStreamingPreview("z-up.index", fence);
            REQUIRE(rejected.HasError());
            CHECK(rejected.ErrorValue().code.Value() == WorldDocumentErrors::Unsupported.code.Value());
            CHECK(project.controller->ViewModel().World().streamingPreview == first);
            project.Mount();
            const auto second = project.controller->ViewModel().World().streamingPreview;
            CHECK(second->preview->Fence().registry.owner.epoch.Value() > originalOwner.epoch.Value());
            CHECK(project.bridge.UnbindRuntime(originalOwner).HasError());
            project.controller->DetachWorldSourceOwner();
            CHECK_FALSE(project.controller->ViewModel().World().streamingPreview);
            CHECK(project.bridge.Refresh({project.controller->WorldDocuments().Snapshot().Value(), {}, 1}).HasError());
        }
    }  // namespace
}  // namespace Horo::Editor
