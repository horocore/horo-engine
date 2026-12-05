#include "AgentTurnMcp.h"
#include "EditorCommandMcpSession.h"
#include "EditorInspectionMcpTools.h"
#include "EditorWorkspaceControllerFilesystemTestSupport.h"
#include "Horo/Editor/ProjectMutation.h"
#include "Horo/Foundation/Platform.h"
#include "Horo/Runtime/Scene/RuntimeScene.h"
#include "Horo/Scene/SceneSource.h"
#include "ImmersiveSpeechTestSupport.h"
#include "McpAuthorizationTestSupport.h"
#include "../../support/OwnedTestDirectory.h"
#include "editor/core/document/SceneDocumentPersistence.h"
#include "editor/core/project_model/SceneObjectPresentation.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/assets/AssetSceneDropFence.h"
#include "editor/screens/workspace/panels/viewport/ViewportSceneReview.h"
#include "editor/screens/workspace/screen/EditorWorkspaceDependencies.h"

#include <catch2/generators/catch_generators.hpp>
#include <filesystem>
#include <fstream>
#include <optional>

namespace Horo::Editor {
    namespace {
        using namespace Tests::ImmersiveSpeech;

        TEST_CASE("Immersive replay stages and approves exactly one real Scene change", "[agent][immersive][replay][scene-review]") {
            enum class TrackingLoss {
                None,
                BeforePlanning,
                DuringPlanning,
                BeforeStaging
            };
            const auto trackingLoss =
                GENERATE(TrackingLoss::None, TrackingLoss::BeforePlanning, TrackingLoss::DuringPlanning, TrackingLoss::BeforeStaging);
            constexpr std::string_view Project = "project-one";
            Horo::Tests::OwnedTestDirectory directory{"immersive-replay-scene"};
            const auto root = std::filesystem::canonical(directory.Path());
            const auto scenePath = root / "assets/scenes/main.horo";
            HoroEditorWorkspaceControllerFilesystemTests::PrepareEmptyDefaultScene(root, scenePath);
            const SceneSource::SceneObjectSnapshot authored{.id = {7},
                                                            .name = "Original",
                                                            .primitiveMesh = Runtime::PrimitiveMeshDescriptor::Defaults(
                                                                Runtime::PrimitiveMeshType::Box)};
            const auto encoded = SceneSource::EncodeSceneSource({.objects = std::span{&authored, 1}});
            REQUIRE(static_cast<bool>(std::ofstream{scenePath, std::ios::binary} << encoded));

            NativeDurableFileSystem files;
            ProjectMutationCoordinator mutations(files);
            Runtime::RuntimeSceneService scenes;
            CancellationSource process;
            EditorWorkspaceDependencies dependencies;
            dependencies.world.documentSessionOwner = Assets::AssetId::FromBytes({1});
            dependencies.mutations = &mutations;
            dependencies.durableFiles = &files;
            std::optional<EditorWorkspaceController> workspaceOwner;
            auto &workspace = workspaceOwner.emplace(root, scenes, Assets::AssetRegistrySnapshot{}, dependencies);
            REQUIRE(scenes.Startup(process.Token()).HasValue());
            const Runtime::FrameContext frame{.frameNumber = 1, .cancellation = process.Token()};
            REQUIRE(scenes.OnPhase(Runtime::RuntimePhase::CommitDeferredLifecycleChanges, frame).HasValue());
            workspace.SynchronizeRuntimeScenePreview();
            REQUIRE(workspace.ViewModel().objects.size() == 1);
            const auto original = workspace.ViewModel().objects.front();
            const auto fence = workspace.ViewModel().AssetDropFence();
            const auto endpoint = workspace.BindSceneInspection(std::string{Project}, 3);
            auto opened = EditorCommandMcpSession::Create({.inspection = endpoint},
                {"immersive-replay", std::string{Project}, 3, {std::string{EditorSceneProposalGrant}}}, Mcp::Test::Authorization());
            REQUIRE(opened.HasValue());
            auto &session = *opened.Value();

            SpeechFixture fixture;
            fixture.mode = ImmersiveAuthoringMode::Simulate;
            const auto seed = fixture.Context();
            auto identity = seed.Identity();
            identity.documentOpening = fence.replacementEpoch;
            identity.documentRevision = fence.revision.value;
            identity.commandSession = session.SessionKey();
            fixture.workspaceIdentity = identity;
            const auto speech = FinalEvidence(fixture);
            const auto &source = speech.Context();
            auto ray = SpatialObservation(source, 1, 1'010'000, 1'012'000);
            ray.candidate.shape = Math::Ray{{}, {0, 0, -1}, 0, 5};
            ray.controllerPress = ImmersiveControllerPress{{5, 1'009'000}, {5, 1'012'000}};
            ray.pointing = ImmersivePointingHits{.worldGeneration = identity.worldGeneration,
                                                 .structuralRevision = 1,
                                                 .hits = {{{original.id, 2, {0, 0, -2}}}},
                                                 .count = 1};
            ImmersiveSpatialCapture spatial;
            spatial.Begin(source);
            REQUIRE(spatial.RecordPointing(ray) == ImmersiveSpatialCaptureStatus::Recorded);
            spatial.Seal();
            const auto aligned = spatial.Assemble(speech, ray.cutoff);
            REQUIRE(aligned.status == ImmersiveCommandStatus::Aligned);
            REQUIRE(aligned.envelope);
            const auto hits = CollectImmersivePointingHits(aligned.envelope->Spatial(), identity.worldGeneration,
                                                           ImmersivePointingReviewKind::Objects);
            REQUIRE(hits);
            REQUIRE(hits->count == 1);
            const auto object = hits->hits.front().object.value;

            const std::array tools{std::string{"scene.propose_edits"}};
            CancellationSource permission;
            const auto catalog = fixture.owner.CaptureMcpCatalog(source, session, Project, tools, permission.Token());
            REQUIRE(catalog);
            Agent::ModelRequest prompt{.model = "replay", .messages = {{.role = Agent::ModelRole::User,
                .text = std::string{speech.PreviewText(Kind::Final)}}}};
            auto cutoff = ray.cutoff;
            cutoff.origin = XR::XRWorldOriginRevision::Create(2).Value();
            CHECK_FALSE(fixture.owner.CaptureMcpPlan(source, prompt, *catalog, *aligned.envelope, cutoff));
            const auto unowned =
                ImmersiveCommandEnvelope::Assemble(source, speech, ImmersiveSpatialHistoryView{source, ray.cutoff, std::span{&ray, 1}});
            REQUIRE(unowned.envelope);
            CHECK_FALSE(fixture.owner.CaptureMcpPlan(source, prompt, *catalog, *unowned.envelope, ray.cutoff));
            auto request = fixture.owner.CaptureMcpPlan(source, std::move(prompt), *catalog, *aligned.envelope, ray.cutoff);
            REQUIRE(request);
            Platform::ProjectReadContext project{std::string{Project}, identity.projectOpening, {},
                                                  std::chrono::steady_clock::now() + std::chrono::seconds{10}, {}};
            Agent::AgentContextReaders readers;
            readers.isCurrent = [](const auto &) { return true; };
            readers.redact = [](const auto &, std::string_view value) { return Result<std::string>::Success(std::string{value}); };
            const std::array<Agent::AgentContextSelection, 1> attachment{
                Agent::AgentContextAttachment{Agent::AgentContextAttachmentKind::Selection, "selection", "r1", "replayed object"}};
            const auto consent =
                Agent::AgentContextPreview::Capture(attachment, readers, project, Security::AgentProviderResidence::Local, 1, 1);
            REQUIRE(consent.HasValue());
            Security::AgentPolicy policy;
            REQUIRE(policy.SetProjectTrust(true, 1));
            REQUIRE(consent.Value().Grant(policy).Allowed());
            const Agent::AgentTurnContext approved{consent.Value(), policy, project, readers.isCurrent,
                                                   Security::AgentProviderResidence::Local};
            auto desired = original.localTransform;
            desired.translation.x += 3.0F;
            const nlohmann::json transform{{"object", object},
                                           {"translation", {desired.translation.x, desired.translation.y, desired.translation.z}},
                                           {"rotationXYZW", {desired.rotation.x, desired.rotation.y,
                                                             desired.rotation.z, desired.rotation.w}},
                                           {"scale", {desired.scale.x, desired.scale.y, desired.scale.z}}};
            const nlohmann::json arguments{{"scene", {{"epoch", identity.documentOpening}, {"revision", identity.documentRevision}}},
                                            {"transforms", nlohmann::json::array({transform})},
                                            {"renames", {{{"object", object}, {"name", "Replayed name"}}}}};
            ReplayModel model;
            model.intent = {"replay-rename", tools.front(), arguments.dump()};
            if (trackingLoss == TrackingLoss::BeforePlanning) {
                spatial.RetirePointingSource();
                CHECK_FALSE(request->IsCurrent());
                CHECK(request->Plan(model, 1, {}, {}, {}, &approved).Status() == Agent::AgentTurnStatus::ContextDenied);
                CHECK(model.calls == 0);
                CHECK_FALSE(workspace.ViewModel().SceneReview());
                CHECK_FALSE(workspace.ViewModel().isDirty);
                return;
            }
            if (trackingLoss == TrackingLoss::DuringPlanning)
                model.beforeEvents = [&] {
                    spatial.RetirePointingSource();
                };
            const auto review = request->Plan(model, 1, {}, {}, {}, &approved);
            if (trackingLoss == TrackingLoss::DuringPlanning) {
                CHECK(model.calls == 1);
                CHECK_FALSE(request->IsCurrent());
                CHECK(review.Status() != Agent::AgentTurnStatus::Completed);
                CHECK_FALSE(review.RetainSceneCandidate(source));
                CHECK_FALSE(workspace.ViewModel().SceneReview());
                CHECK_FALSE(workspace.ViewModel().isDirty);
                return;
            }
            REQUIRE(review.Status() == Agent::AgentTurnStatus::Completed);
            const auto candidate = review.RetainSceneCandidate(source);
            REQUIRE(candidate);
            CHECK_FALSE(workspace.ViewModel().SceneReview());
            CHECK_FALSE(workspace.ViewModel().canUndo);
            identity.mode = ImmersiveAuthoringMode::Edit;
            identity.worldGeneration = 0;
            const auto edit = fixture.owner.TransitionToEdit(source, identity, {});
            REQUIRE(edit);
            CancellationSource editPermission;
            const auto editCatalog = fixture.owner.CaptureMcpCatalog(*edit, session, Project, tools, editPermission.Token());
            REQUIRE(editCatalog);
            if (trackingLoss == TrackingLoss::BeforeStaging) {
                spatial.RetirePointingSource();
                CHECK(edit->IsCurrent());
                CHECK(fixture.owner.StageSceneCandidate(*edit, *editCatalog, *candidate).HasError());
                CHECK_FALSE(workspace.ViewModel().SceneReview());
                CHECK_FALSE(workspace.ViewModel().isDirty);
                return;
            }
            const auto staged = fixture.owner.StageSceneCandidate(*edit, *editCatalog, *candidate);
            REQUIRE(staged.HasValue());
            REQUIRE(workspace.ViewModel().SceneReview());
            CHECK(workspace.ViewModel().SceneReview()->hasSpatialPreview);
            CHECK(workspace.ViewModel().objects.front().name == original.name);
            CHECK(workspace.ViewModel().objects.front().localTransform == original.localTransform);
            CHECK_FALSE(workspace.ViewModel().canUndo);

            SECTION("local approval commits a recoverable Scene change") {
                using Action = AgentSceneReviewDecision::Action;
                const auto workspaceIdentity = workspace.ViewModel().SceneReview()->workspaceIdentity;
                EditorWorkspaceViewCommandData decision{.command = EditorWorkspaceViewCommand::ResolveAgentSceneReview};
                decision.agentSceneReviewDecision = {staged.Value(), Action::ConfirmImpact, workspaceIdentity};
                CHECK(workspace.ApproveAgentSceneReview(staged.Value()).HasError());
                CHECK_FALSE(workspace.ViewModel().canUndo);
                workspace.ProcessCommand(decision);
                REQUIRE(workspace.ViewModel().SceneReview());
                REQUIRE(workspace.ViewModel().SceneReview()->impactConfirmed);
                decision.agentSceneReviewDecision->action = Action::Apply;
                workspace.ProcessCommand(decision);
                CHECK(workspace.ViewModel().objects.front().name == "Replayed name");
                CHECK(workspace.ViewModel().objects.front().localTransform == desired);
                CHECK(workspace.ViewModel().isDirty);
                CHECK(workspace.ViewModel().canUndo);
                CHECK(workspace.ApproveAgentSceneReview(staged.Value()).HasError());
                workspace.UpdateAutosave(1.0F, 10);
                const auto recovered = InspectProjectSceneRecovery(root, scenePath);
                REQUIRE(recovered.HasValue());
                REQUIRE(recovered.Value());
                REQUIRE(recovered.Value()->approval);
                CHECK(recovered.Value()->approval->reviewId == staged.Value());
                CHECK(recovered.Value()->approval->baseRevision.value == fence.revision.value);
                CHECK(recovered.Value()->approval->spatialImpactConfirmed);
                REQUIRE(recovered.Value()->objects.size() == 1);
                CHECK(recovered.Value()->objects.front().name == "Replayed name");
                CHECK(recovered.Value()->objects.front().localTransform == desired);

                const auto canonical = LoadProjectScene(root, scenePath);
                REQUIRE(canonical.HasValue());
                REQUIRE(canonical.Value().objects.size() == 1);
                CHECK(canonical.Value().objects.front().name == original.name);
                CHECK(canonical.Value().objects.front().localTransform == original.localTransform);

                SECTION("undo restores the original object and retires the checkpoint") {
                    workspace.ProcessCommand({.command = EditorWorkspaceViewCommand::UndoScene});
                    CHECK(workspace.ViewModel().objects.front().name == original.name);
                    CHECK(workspace.ViewModel().objects.front().localTransform == original.localTransform);
                    CHECK_FALSE(workspace.ViewModel().canUndo);
                    workspace.FlushAutosave();
                    const auto retired = InspectProjectSceneRecovery(root, scenePath);
                    REQUIRE(retired.HasValue());
                    CHECK_FALSE(retired.Value());
                }

                SECTION("a new workspace restores only Scene data after an explicit recovery request") {
                    REQUIRE(session.Close().HasValue());
                    workspaceOwner.reset();
                    NativeDurableFileSystem reopenedFiles;
                    ProjectMutationCoordinator reopenedMutations(reopenedFiles);
                    Runtime::RuntimeSceneService reopenedScenes;
                    REQUIRE(reopenedScenes.Startup(process.Token()).HasValue());
                    auto reopenedDependencies = dependencies;
                    reopenedDependencies.world.documentSessionOwner = Assets::AssetId::FromBytes({2});
                    reopenedDependencies.mutations = &reopenedMutations;
                    reopenedDependencies.durableFiles = &reopenedFiles;
                    EditorWorkspaceController reopened{root, reopenedScenes, {}, reopenedDependencies};
                    REQUIRE(reopened.ViewModel().recoveryAvailable);
                    REQUIRE(reopened.ViewModel().objects.size() == 1);
                    CHECK(reopened.ViewModel().objects.front().name == original.name);
                    CHECK_FALSE(reopened.ViewModel().isDirty);
                    CHECK(reopened.ApproveAgentSceneReview(staged.Value()).HasError());

                    reopened.ProcessCommand({.command = EditorWorkspaceViewCommand::RestoreSceneRecovery});
                    REQUIRE(reopened.ViewModel().objects.size() == 1);
                    const auto &restored = reopened.ViewModel().objects.front();
                    CHECK(restored.id == original.id);
                    CHECK(restored.name == "Replayed name");
                    CHECK(restored.localTransform == desired);
                    CHECK(reopened.ViewModel().isDirty);
                    CHECK_FALSE(reopened.ViewModel().recoveryAvailable);
                    CHECK_FALSE(reopened.ViewModel().SceneReview());
                    CHECK_FALSE(reopened.ViewModel().canUndo);
                    CHECK(reopened.ApproveAgentSceneReview(staged.Value()).HasError());

                    reopened.ProcessCommand({.command = EditorWorkspaceViewCommand::SaveScene});
                    CHECK_FALSE(reopened.ViewModel().isDirty);
                    const auto saved = LoadProjectScene(root, scenePath);
                    REQUIRE(saved.HasValue());
                    REQUIRE(saved.Value().objects.size() == 1);
                    CHECK(saved.Value().objects.front().name == "Replayed name");
                    CHECK(saved.Value().objects.front().localTransform == desired);
                    const auto retired = InspectProjectSceneRecovery(root, scenePath);
                    REQUIRE(retired.HasValue());
                    CHECK_FALSE(retired.Value());
                }
            }
            SECTION("a decision from a different workspace cannot affect the current review") {
                using Action = AgentSceneReviewDecision::Action;
                const auto foreignWorkspace = Assets::AssetId::FromBytes({2}).ToString();
                EditorWorkspaceViewCommandData decision{.command = EditorWorkspaceViewCommand::ResolveAgentSceneReview};
                decision.agentSceneReviewDecision = {staged.Value(), Action::ConfirmImpact, foreignWorkspace};
                workspace.ProcessCommand(decision);
                REQUIRE(workspace.ViewModel().SceneReview());
                CHECK_FALSE(workspace.ViewModel().SceneReview()->impactConfirmed);

                REQUIRE(workspace.ConfirmAgentSceneReviewImpact(staged.Value()).HasValue());
                decision.agentSceneReviewDecision->action = Action::Apply;
                workspace.ProcessCommand(decision);
                decision.agentSceneReviewDecision->action = Action::Discard;
                workspace.ProcessCommand(decision);
                REQUIRE(workspace.ViewModel().SceneReview());
                CHECK(workspace.ViewModel().SceneReview()->impactConfirmed);
                CHECK(workspace.ViewModel().objects.front().name == original.name);
                CHECK_FALSE(workspace.ViewModel().isDirty);
                CHECK_FALSE(workspace.ViewModel().canUndo);
            }
            SECTION("revoked source consent withdraws the preview without a history entry") {
                permission.RequestCancellation();
                CHECK(workspace.ApproveAgentSceneReview(staged.Value()).HasError());
                CHECK_FALSE(workspace.ViewModel().SceneReview());
                CHECK(workspace.ViewModel().objects.front().name == original.name);
                CHECK_FALSE(workspace.ViewModel().isDirty);
                CHECK_FALSE(workspace.ViewModel().canUndo);
            }
            SECTION("dismissing the preview does not restore the consumed Edit handoff") {
                const auto inspection = endpoint.lock();
                REQUIRE(inspection);
                REQUIRE(inspection->isSceneReviewPending);
                const auto pending = inspection->isSceneReviewPending(staged.Value());
                REQUIRE(pending.HasValue());
                CHECK(pending.Value());
                const auto wrong = inspection->isSceneReviewPending(staged.Value() + 1);
                REQUIRE(wrong.HasValue());
                CHECK_FALSE(wrong.Value());

                EditorWorkspaceViewCommandData decision{.command = EditorWorkspaceViewCommand::ResolveAgentSceneReview};
                decision.agentSceneReviewDecision = {staged.Value(), AgentSceneReviewDecision::Action::Discard,
                                                     workspace.ViewModel().SceneReview()->workspaceIdentity};
                workspace.ProcessCommand(decision);
                const auto discarded = inspection->isSceneReviewPending(staged.Value());
                REQUIRE(discarded.HasValue());
                CHECK_FALSE(discarded.Value());
                const auto unchanged = workspace.ViewModel().AssetDropFence();
                CHECK(unchanged.replacementEpoch == fence.replacementEpoch);
                CHECK(unchanged.revision == fence.revision);
                CHECK(fixture.owner.StageSceneCandidate(*edit, *editCatalog, *candidate).HasError());
                CHECK_FALSE(workspace.ViewModel().SceneReview());
                CHECK(workspace.ViewModel().objects.front().name == original.name);
                CHECK_FALSE(workspace.ViewModel().canUndo);
            }
            SECTION("disconnect after impact confirmation revokes the pending approval") {
                REQUIRE(workspace.ConfirmAgentSceneReviewImpact(staged.Value()).HasValue());
                REQUIRE(session.Close().HasValue());
                CHECK(workspace.ApproveAgentSceneReview(staged.Value()).HasError());
                CHECK_FALSE(workspace.ViewModel().SceneReview());
                CHECK(workspace.ViewModel().objects.front().name == original.name);
                CHECK_FALSE(workspace.ViewModel().canUndo);
            }
            SECTION("withdrawal of the captured phrase or tracking revokes the pending approval") {
                REQUIRE(workspace.ConfirmAgentSceneReviewImpact(staged.Value()).HasValue());
                SECTION("the pointer source retires") {
                    spatial.RetirePointingSource();
                }
                SECTION("the speech owner cancels the final transcript") {
                    fixture.stream->Cancel();
                }
                CHECK(edit->IsCurrent());
                CHECK(workspace.ApproveAgentSceneReview(staged.Value()).HasError());
                CHECK_FALSE(workspace.ViewModel().SceneReview());
                CHECK(workspace.ViewModel().objects.front().name == original.name);
                CHECK_FALSE(workspace.ViewModel().isDirty);
                CHECK_FALSE(workspace.ViewModel().canUndo);
            }
            SECTION("another authored change supersedes the pending approval") {
                REQUIRE(workspace.ConfirmAgentSceneReviewImpact(staged.Value()).HasValue());
                EditorWorkspaceViewCommandData editName;
                editName.command = EditorWorkspaceViewCommand::UpdateObjectName;
                editName.objectPayload = original.id;
                editName.stringPayload = "Local edit";
                workspace.ProcessCommand(editName);
                CHECK(workspace.ApproveAgentSceneReview(staged.Value()).HasError());
                CHECK_FALSE(workspace.ViewModel().SceneReview());
                CHECK(workspace.ViewModel().objects.front().name == "Local edit");
                CHECK(workspace.ViewModel().objects.front().localTransform == original.localTransform);
            }
        }
    }  // namespace
}  // namespace Horo::Editor
