#include "../../helpers/editor_ui/HeadlessEditorGuiFixture.h"
#include "../../support/AllocationProbe.h"
#include "../../support/OwnedTestDirectory.h"
#include "AgentTurnMcp.h"
#include "EditorCommandMcpSession.h"
#include "EditorInspectionMcpTools.h"
#include "EditorMcpCommandTestSupport.h"
#include "EditorWorkspaceControllerFilesystemTestSupport.h"
#include "Horo/Editor/GuiContentRegion.h"
#include "Horo/Editor/Localization/LocalizationService.h"
#include "Horo/Editor/NotificationService.h"
#include "Horo/Editor/ProjectMutation.h"
#include "Horo/Foundation/Platform.h"
#include "Horo/Runtime/RuntimeHost.h"
#include "Horo/Runtime/Scene/LightComponent.h"
#include "Horo/Runtime/Scene/RuntimeScene.h"
#include "Horo/Scene/SceneSource.h"
#include "ImmersiveSpeechTestSupport.h"
#include "McpAuthorizationTestSupport.h"
#include "SimulatorPlayHost.h"
#include "editor/core/document/SceneDocumentPersistence.h"
#include "editor/core/project_model/SceneObjectPresentation.h"
#include "editor/document/EditorViewportSceneSnapshot.h"
#include "editor/gameplay/EditorPlaySceneHost.h"
#include "editor/renderer/xr/EditorXrSceneSourcePort.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "editor/screens/workspace/EditorWorkspaceView.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/assets/AssetSceneDropFence.h"
#include "editor/screens/workspace/panels/viewport/ViewportPanel.h"
#include "editor/screens/workspace/panels/viewport/ViewportSceneReview.h"
#include "editor/screens/workspace/screen/EditorWorkspaceDependencies.h"

#include <algorithm>
#include <catch2/generators/catch_generators.hpp>
#include <filesystem>
#include <format>
#include <fstream>
#include <imgui_internal.h>
#include <iterator>
#include <memory>
#include <optional>
#include <vector>

namespace Horo::Editor {
    namespace {
        using namespace Tests::ImmersiveSpeech;

        /** @brief Step the real scheduler without wall-clock sleeps. */
        struct SimulatorReplayClock final : Clock {
            Duration time;

            Duration MonotonicNow() const override {
                return time;
            }
        };

        /** @brief Supplies the isolated Play Scene service and its real simulator activation participant. */
        class SimulatorReplayScene final : public EditorPlaySceneHost {
        public:
            SimulatorReplayScene(Application::Internal::SimulatorPlayHost &simulator, const Runtime::SceneRuntimeId identity)
                : simulator_(simulator), scenes_(identity) {
                REQUIRE(scenes_.AddActivationParticipant(simulator_.MakeSceneParticipant()).HasValue());
            }

            const IEditorPlayXrHost *SelectedXrHost() const noexcept override {
                return &simulator_;
            }

            Runtime::RuntimeSceneService &Scenes() noexcept override {
                return scenes_;
            }

            Result<void> FixedUpdate(Gameplay::FixedDeltaTime) override {
                return Result<void>::Success();
            }

            void Shutdown() noexcept override {
                scenes_.Shutdown();
            }

        private:
            Application::Internal::SimulatorPlayHost &simulator_;
            Runtime::RuntimeSceneService scenes_;
        };

        /** @brief Drives the actual input and workspace Scene cutoffs for the synthetic replay. */
        class SimulatorReplayInput final : public Runtime::RuntimeLifecycleParticipant {
        public:
            SimulatorReplayInput(Application::Internal::SimulatorPlayHost &simulator, EditorWorkspaceController &workspace)
                : simulator_(simulator), workspace_(workspace) {}

            Result<void> Startup(const CancellationToken &) override {
                return Result<void>::Success();
            }

            Result<void> OnPhase(const Runtime::RuntimePhase phase, const Runtime::FrameContext &context) override {
                if (phase == Runtime::RuntimePhase::BeginFrame)
                    raw_.BeginFrame(context.frameNumber);
                else if (phase == Runtime::RuntimePhase::BuildInputSnapshot)
                    return simulator_.BuildInputSnapshot(context, raw_.Commit());
                else if (phase == Runtime::RuntimePhase::CommitDeferredLifecycleChanges)
                    workspace_.UpdatePlaySceneCutoff(context);
                return Result<void>::Success();
            }

            Result<void> OnFixedUpdate(const Runtime::FixedStepContext &) override {
                return Result<void>::Success();
            }

            void Shutdown() noexcept override {}

        private:
            Application::Internal::SimulatorPlayHost &simulator_;
            EditorWorkspaceController &workspace_;
            Input::RawInputCollector raw_;
        };

        /** @brief Borrows the shipped movement map identity for an Aim-only synthetic scenario. */
        XR::XRSimulatorBindingFingerprint ReplayBindingFingerprint() {
            const auto path = std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "examples/xr-simulator/Scenarios/synthetic-movement.json";
            std::ifstream input{path, std::ios::binary};
            REQUIRE(input.good());
            const std::string bytes{std::istreambuf_iterator<char>{input}, std::istreambuf_iterator<char>{}};
            const auto scenario = XR::ParseXRSimulatorScenario(std::as_bytes(std::span{bytes.data(), bytes.size()}));
            REQUIRE(scenario.HasValue());
            return scenario.Value().BindingFingerprint();
        }

        /** @brief Drives the real simulator and Scene owner without retaining setup data in the test frame. */
        struct SimulatorReplayDriver final {
            Runtime::RuntimeHost &runtime;
            SimulatorReplayClock &clock;
            const Runtime::FrameSchedulerConfig &scheduler;
            EditorWorkspaceController &workspace;
            Application::Internal::SimulatorPlayHost &simulator;

            void Frame() const;
            void StartPlay() const;
            void Replay(XRSimulatorModel &model, std::span<const std::byte> bytes) const;
        };

        /** @brief Steps the real scheduler by one fixed interval. */
        void SimulatorReplayDriver::Frame() const {
            clock.time += scheduler.fixedStep;
            REQUIRE(runtime.RunFrame().HasValue());
        }

        /** @brief Keeps the complete workspace command temporary off the scheduler's call stack. */
        void DispatchReplayPlayCommand(EditorWorkspaceController &workspace, const EditorWorkspaceViewCommand command) {
            workspace.ProcessCommand(HoroEditorWorkspaceControllerFilesystemTests::SceneCommand(command));
        }

        /** @brief Starts the Scene through its ordinary owner and commits the first simulator sample. */
        void SimulatorReplayDriver::StartPlay() const {
            DispatchReplayPlayCommand(workspace, EditorWorkspaceViewCommand::StartPlay);
            for (std::size_t tick = 0; tick < 4 && workspace.ViewModel().playState == EditorPlayState::Starting; ++tick) {
                Frame();
                workspace.UpdatePlayPresentation(0.0F);
            }
            INFO(workspace.ViewModel().playError);
            REQUIRE(workspace.ViewModel().playState == EditorPlayState::Playing);
            REQUIRE(simulator.SetPlayState(EditorPlayState::Playing).HasValue());
            Frame();
        }

        /** @brief Extracts only the session lifecycle from the simulator's full view. */
        XR::XRSessionSnapshot ReadReplaySession(const XRSimulatorModel &model) {
            const auto view = model.Snapshot();
            REQUIRE(view.available);
            return view.state.session;
        }

        /** @brief Imports the same serialized artifact through the simulator controls. */
        void SimulatorReplayDriver::Replay(XRSimulatorModel &model, const std::span<const std::byte> bytes) const {
            REQUIRE(model.Import(ReadReplaySession(model).session, bytes).HasValue());
            Frame();  // Commits the outgoing Input owners before Replay replaces the imported runtime.
            const auto command = std::make_unique<XRSimulatorCommand>();
            command->expectedSession = ReadReplaySession(model).session;
            command->kind = XRSimulatorCommandKind::Replay;
            REQUIRE(model.Apply(*command).HasValue());
            Frame();
        }

        /** @brief Serializes a native simulator fixture outside the scheduler call stack. */
        std::vector<std::byte> EncodeAimReplay(const XRSimulatorModel &model, const XR::XRTrackedDeviceRole controller) {
            using enum XR::XRSessionEvent;
            using enum XR::XRTrackedDeviceRole;
            const auto initial = model.Snapshot();
            REQUIRE(initial.available);
            auto aim = initial.controls;
            aim.actionCount = 0;
            if (controller == LeftController)
                aim.sources[3] = aim.sources[2];
            aim.sources[controller == LeftController ? 2U : 3U] = {controller,
                                                                   XR::XRTrackedPoseKind::Aim,
                                                                   XR::XRTrackedDeviceState::Tracked,
                                                                   {.position = {0, 0, 3}}};
            aim.sourceCount = 4;
            const std::array
                steps{aim, aim,
                      XR::XRSimulatorStep{.event = FocusLost, .executeFrame = false, .shouldRender = false, .deltaNanoseconds = 0},
                      XR::XRSimulatorStep{.event = BecameFocused, .executeFrame = false, .shouldRender = false, .deltaNanoseconds = 0},
                      aim};
            const auto scenario = XR::XRSimulatorScenario::Create({.steps = steps, .bindings = ReplayBindingFingerprint()});
            REQUIRE(scenario.HasValue());
            auto bytes = XR::EncodeXRSimulatorScenario(scenario.Value());
            REQUIRE(bytes.HasValue());
            return std::move(bytes).Value();
        }

        /** @brief Sends measured Aim hits to the existing owner with the exact Scene and selection witnesses. */
        std::optional<AgentSceneReferenceReview> ReviewReplayAim(const EditorWorkspaceController &workspace,
                                                                 const Application::Internal::SimulatorAimSample &sample,
                                                                 const AgentSceneSelectionSnapshot &scope,
                                                                 const std::span<const std::uint64_t> objectIds) {
            return workspace.ReviewAgentSceneReferences({.documentEpoch = scope.documentEpoch,
                                                         .documentRevision = scope.documentRevision,
                                                         .worldGeneration = sample.scene.value,
                                                         .objects = objectIds,
                                                         .source = AgentSceneReferenceSource::Pointing,
                                                         .structuralRevision = sample.structuralRevision,
                                                         .lifetime = scope.lifetime});
        }

        /** @brief Verifies exact Aim and Scene scope retirement across a real Stop and fresh Start. */
        void VerifyAimReplayRestart(const SimulatorReplayDriver &driver, XRSimulatorModel &model, const std::span<const std::byte> bytes,
                                    const XR::XRTrackedDeviceRole controller,
                                    const std::span<const SceneSource::SceneObjectSnapshot> objects) {
            auto &workspace = driver.workspace;
            auto &simulator = driver.simulator;
            const std::array expected{Runtime::SceneObjectId{2}, Runtime::SceneObjectId{3}};
            const std::array identities{expected[0].value, expected[1].value};
            std::array<Runtime::SceneObjectId, 2> hits{};
            const auto beforeStop = simulator.ReadSimulatorAim(controller);
            REQUIRE(beforeStop);
            const auto stoppingHits = simulator.QuerySimulatorAim(*beforeStop, hits);
            REQUIRE(stoppingHits.HasValue());
            CHECK(stoppingHits.Value() == hits.size());
            CHECK(hits == expected);
            const auto stoppingSelection = workspace.CaptureAgentSceneSelection(AgentSceneSelectionPurpose::ImmersivePlay);
            REQUIRE(stoppingSelection);
            const auto stoppingReview = ReviewReplayAim(workspace, *beforeStop, *stoppingSelection, identities);
            REQUIRE(stoppingReview);
            REQUIRE(workspace.AgentSceneReferencesCurrent(*stoppingReview));
            DispatchReplayPlayCommand(workspace, EditorWorkspaceViewCommand::StopPlay);
            CHECK_FALSE(workspace.AgentSceneReferencesCurrent(*stoppingReview));
            CHECK(stoppingReview->lifetime.IsCancellationRequested());
            CHECK_FALSE(simulator.ReadSimulatorAim(controller));
            CHECK(simulator.QuerySimulatorAim(*beforeStop, hits).HasError());

            REQUIRE(workspace.ViewModel().playState == EditorPlayState::Idle);
            // The next editor frame commits the retired XR input source's neutral cutoff before a new Play action.
            driver.Frame();
            CHECK_FALSE(workspace.AgentSceneReferencesCurrent(*stoppingReview));
            driver.StartPlay();
            CHECK_FALSE(workspace.AgentSceneReferencesCurrent(*stoppingReview));
            driver.Replay(model, bytes);
            const auto restarted = simulator.ReadSimulatorAim(controller);
            REQUIRE(restarted);
            CHECK(restarted->scene != beforeStop->scene);
            CHECK(restarted->cutoff.session != beforeStop->cutoff.session);
            CHECK_FALSE(restarted->SharesSource(*beforeStop));
            CHECK(simulator.QuerySimulatorAim(*beforeStop, hits).HasError());
            CHECK(hits == expected);
            const auto restartedHits = simulator.QuerySimulatorAim(*restarted, hits);
            REQUIRE(restartedHits.HasValue());
            CHECK(restartedHits.Value() == hits.size());
            CHECK(hits == expected);
            const auto restartedSelection = workspace.CaptureAgentSceneSelection(AgentSceneSelectionPurpose::ImmersivePlay);
            REQUIRE(restartedSelection);
            CHECK(restartedSelection->documentEpoch == stoppingSelection->documentEpoch);
            CHECK(restartedSelection->documentRevision == stoppingSelection->documentRevision);
            CHECK_FALSE(ReviewReplayAim(workspace, *restarted, *stoppingSelection, identities));
            CHECK_FALSE(ReviewReplayAim(workspace, *beforeStop, *restartedSelection, identities));
            const auto restartedReview = ReviewReplayAim(workspace, *restarted, *restartedSelection, identities);
            REQUIRE(restartedReview);
            REQUIRE(restartedReview->Candidates().size() == identities.size());
            CHECK(restartedReview->Candidates()[0].displayName == objects[1].name);
            CHECK(restartedReview->Candidates()[1].displayName == objects[2].name);
            CHECK(workspace.AgentSceneReferencesCurrent(*restartedReview));
            CHECK_FALSE(workspace.AgentSceneReferencesCurrent(*stoppingReview));
            DispatchReplayPlayCommand(workspace, EditorWorkspaceViewCommand::StopPlay);
            CHECK_FALSE(workspace.AgentSceneReferencesCurrent(*restartedReview));
        }

        TEST_CASE("Serialized simulator Aim replays through the real workspace reference review",
                  "[agent][immersive][replay][scene-review]") {
            using Application::Internal::SimulatorPlayHost;
            using enum XR::XRTrackedDeviceRole;
            const auto controller = GENERATE(LeftController, RightController);
            const bool renameTarget = GENERATE(false, true);
            const Horo::Tests::OwnedTestDirectory directory{"immersive-simulator-workspace"};
            const auto root = std::filesystem::canonical(directory.Path());
            const auto scene = root / "Assets/Scenes/main.horo";
            REQUIRE(std::filesystem::create_directories(scene.parent_path()));
            REQUIRE(std::filesystem::create_directory(root / ".horo"));
            const auto sample = std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "examples/xr-simulator/.horo/project.json";
            REQUIRE(std::filesystem::copy_file(sample, root / ".horo/project.json"));
            constexpr auto MaximumSelection = AgentSceneSelectionSnapshot::MaximumObjects;
            std::array<SceneSource::SceneObjectSnapshot, MaximumSelection + 2> objects{{
                {.id = {1}, .name = "Tracking root", .localTransform = {.translation = {5, 0, 0}}},
                {.id = {2},
                 .name = "Near box ##literal {x} %s",
                 .localTransform = {.translation = {5, 0, 0}},
                 .primitiveMesh = Runtime::PrimitiveMeshDescriptor{}},
                {.id = {3},
                 .name = "Locked box",
                 .localTransform = {.translation = {5, 0, -2}},
                 .primitiveMesh = Runtime::PrimitiveMeshDescriptor{},
                 .editorState = {.locked = true}},
            }};
            for (std::size_t index = 3; index < objects.size(); ++index) {
                objects[index].id = {index + 1};
                objects[index].name = "Selection subject " + std::to_string(index + 1);
            }
            objects.back().editorState.visible = false;
            const auto saved = SceneSource::EncodeSceneSource({.objects = objects});
            REQUIRE(static_cast<bool>(std::ofstream{scene, std::ios::binary} << saved));

            SimulatorReplayClock clock;
            Runtime::FrameSchedulerConfig scheduler;
            auto runtime = Runtime::RuntimeHost::Create(clock, scheduler);
            REQUIRE(runtime.HasValue());
            const auto routerOwner = std::make_unique<Input::InputRouter>();
            auto &router = *routerOwner;
            const auto inputContext =
                router.PushContext(Input::InputContextId{"editor.workspace"}, Input::InputContextKind::EditorWorkspace);
            REQUIRE(router
                        .SetActionMap({Input::ActionDescriptor{Input::ActionId{"gameplay.move"}, Input::ActionValueType::Axis2D,
                                                               Input::InputContextId{"editor.workspace"}}})
                        .HasValue());
            auto simulator = SimulatorPlayHost::Create({router, runtime.Value()->DispatchSource(), scheduler.fixedStep, {1}});
            REQUIRE(simulator.HasValue());
            Runtime::RuntimeSceneService authoredPreview;
            EditorWorkspaceDependencies dependencies;
            dependencies.gameplay.sceneFactory = [&](const Runtime::SceneRuntimeId identity, const Runtime::RuntimeSceneDefinition &) {
                return Result<std::unique_ptr<EditorPlaySceneHost>>::Success(
                    std::make_unique<SimulatorReplayScene>(*simulator.Value(), identity));
            };
            const CancellationSource lifetime;
            REQUIRE(authoredPreview.Startup(lifetime.Token()).HasValue());
            const auto workspaceOwner =
                std::make_unique<EditorWorkspaceController>(root, authoredPreview, Assets::AssetRegistrySnapshot{}, dependencies);
            auto &workspace = *workspaceOwner;
            REQUIRE_FALSE(workspace.InitializationError());
            workspace.SelectXrPlayHost(simulator.Value().get());
            const auto port = router.ActionCollection(inputContext);
            REQUIRE(port.HasValue());
            REQUIRE(simulator.Value()->AttachInput(port.Value(), workspace.XrSceneSource()).HasValue());
            REQUIRE(workspace.BindPlayRuntimeDispatch(runtime.Value()->DispatchSource()).HasValue());
            REQUIRE(runtime.Value()->AddParticipant(std::make_unique<SimulatorReplayInput>(*simulator.Value(), workspace)).HasValue());
            REQUIRE(runtime.Value()->Startup().HasValue());
            const SimulatorReplayDriver driver{*runtime.Value(), clock, scheduler, workspace, *simulator.Value()};
            driver.StartPlay();
            XRSimulatorModel model{simulator.Value()};
            const auto originalSession = ReadReplaySession(model).session;
            const auto bytes = EncodeAimReplay(model, controller);
            driver.Replay(model, bytes);
            const auto source = simulator.Value()->ReadSimulatorAim(controller);
            REQUIRE(source);
            CHECK(source->role == controller);
            CHECK(source->cutoff.session != originalSession);
            std::array<Runtime::SceneObjectId, 2> hits;
            const auto queried = simulator.Value()->QuerySimulatorAim(*source, hits);
            REQUIRE(queried.HasValue());
            REQUIRE(queried.Value() == hits.size());
            CHECK(hits == std::array{Runtime::SceneObjectId{2}, Runtime::SceneObjectId{3}});
            bool warmReadsStable = true;
            Horo::Tests::AllocationProbe::Measurement allocations;
            {
                const Horo::Tests::AllocationProbe::ScopedMeasurement warm;
                for (std::size_t sample = 0; sample < 32; ++sample) {
                    const auto current = simulator.Value()->ReadSimulatorAim(controller);
                    const auto count = simulator.Value()->QuerySimulatorAim(*source, hits);
                    warmReadsStable &= current == source && count.HasValue() && count.Value() == hits.size();
                }
                allocations = warm.Snapshot();
            }
            CHECK(warmReadsStable);
            CHECK(allocations.requests == 0);

            const auto selection = workspace.CaptureAgentSceneSelection(AgentSceneSelectionPurpose::ImmersivePlay);
            REQUIRE(selection);
            const std::array identities{hits[0].value, hits[1].value};
            const auto review = ReviewReplayAim(workspace, *source, *selection, identities);
            REQUIRE(review);
            REQUIRE(review->Candidates().size() == identities.size());
            CHECK(review->RequiresClarification());
            CHECK(review->Candidates()[0].state == AgentSceneReferenceState::Available);
            CHECK(review->Candidates()[1].state == AgentSceneReferenceState::Locked);
            CHECK(review->Candidates()[0].displayName == objects[1].name);
            CHECK(review->Candidates()[1].displayName == objects[2].name);
            CHECK(workspace.AgentSceneReferencesCurrent(*review));

            const std::array omitted{objects.back().id.value, std::uint64_t{99999}};
            const auto unavailable = workspace.ReviewAgentSceneReferences({.documentEpoch = selection->documentEpoch,
                                                                           .documentRevision = selection->documentRevision,
                                                                           .worldGeneration = source->scene.value,
                                                                           .objects = omitted,
                                                                           .source = AgentSceneReferenceSource::Pointing,
                                                                           .structuralRevision = source->structuralRevision,
                                                                           .lifetime = selection->lifetime});
            REQUIRE(unavailable);
            REQUIRE(unavailable->Candidates().size() == omitted.size());
            CHECK(unavailable->Candidates()[0].state == AgentSceneReferenceState::Hidden);
            CHECK(unavailable->Candidates()[0].displayName.empty());
            CHECK(unavailable->Candidates()[1].state == AgentSceneReferenceState::Deleted);
            CHECK(unavailable->Candidates()[1].displayName.empty());
            const auto outOfScope = workspace.ReviewAgentSceneReferences({.documentEpoch = selection->documentEpoch,
                                                                          .documentRevision = selection->documentRevision,
                                                                          .worldGeneration = source->scene.value,
                                                                          .objects = std::span{identities}.first(1),
                                                                          .lifetime = selection->lifetime});
            REQUIRE(outOfScope);
            REQUIRE(outOfScope->Candidates().size() == 1);
            CHECK(outOfScope->Candidates().front().state == AgentSceneReferenceState::OutOfScope);
            CHECK(outOfScope->Candidates().front().displayName.empty());

            if (renameTarget) {
                workspace.ProcessCommand({.command = EditorWorkspaceViewCommand::UpdateObjectName,
                                          .objectPayload = objects[1].id,
                                          .stringPayload = "Renamed target"});
                REQUIRE(workspace.ViewModel().documentRevision.value > selection->documentRevision);
                CHECK_FALSE(workspace.AgentSceneReferencesCurrent(*review));
                CHECK(selection->lifetime.IsCancellationRequested());
                CHECK(review->Candidates()[0].displayName == objects[1].name);
                DispatchReplayPlayCommand(workspace, EditorWorkspaceViewCommand::StopPlay);
                runtime.Value()->Shutdown();
                return;
            }

            driver.Frame();
            const auto continuous = simulator.Value()->ReadSimulatorAim(controller);
            REQUIRE(continuous);
            CHECK(continuous->inputFrame > source->inputFrame);
            CHECK(continuous->SharesSource(*source));

            // The simulator observes focus changes while the Agent dock is not reading its Aim receipt.
            driver.Frame();
            const auto unfocused = ReadReplaySession(model);
            CHECK(unfocused.state == XR::XRSessionState::Visible);
            CHECK_FALSE(unfocused.admitsActions);
            driver.Frame();
            CHECK(ReadReplaySession(model).state == XR::XRSessionState::Focused);
            driver.Frame();
            const auto focused = simulator.Value()->ReadSimulatorAim(controller);
            REQUIRE(focused);
            CHECK(focused->cutoff.session == source->cutoff.session);
            CHECK(focused->cutoff.bindingRevision == source->cutoff.bindingRevision);
            CHECK(focused->scene == source->scene);
            CHECK_FALSE(focused->SharesSource(*source));
            CHECK(simulator.Value()->QuerySimulatorAim(*source, hits).HasError());
            CHECK(hits == std::array{Runtime::SceneObjectId{2}, Runtime::SceneObjectId{3}});
            std::array<Runtime::SceneObjectId, 2> freshHits{};
            const auto fresh = simulator.Value()->QuerySimulatorAim(*focused, freshHits);
            REQUIRE(fresh.HasValue());
            CHECK(fresh.Value() == freshHits.size());
            CHECK(freshHits == hits);

            EditorWorkspaceViewCommandData select{.command = EditorWorkspaceViewCommand::SelectObject,
                                                  .objectSelection = ObjectSelectionRequest{}};
            for (const auto &object : std::span{objects}.first(MaximumSelection))
                select.objectSelection->objects.push_back(object.id);
            select.objectSelection->primary = objects.front().id;
            workspace.ProcessCommand(select);
            const auto full = workspace.ReadSelectedPlayReferences();
            REQUIRE(full);
            CHECK(full->outcome == AgentSceneReferenceReview::Outcome::Candidates);
            CHECK(full->Candidates().size() == MaximumSelection);
            CHECK(workspace.AgentSceneReferencesCurrent(*full));

            select.objectSelection->objects.push_back(objects[MaximumSelection].id);
            workspace.ProcessCommand(select);
            const auto oversized = workspace.CaptureAgentSceneSelection(AgentSceneSelectionPurpose::ImmersivePlay);
            REQUIRE(oversized);
            REQUIRE(oversized->truncated);
            CHECK_FALSE(workspace.AgentSceneReferencesCurrent(*full));
            const auto clarification = workspace.ReadSelectedPlayReferences();
            REQUIRE(clarification);
            CHECK(clarification->outcome == AgentSceneReferenceReview::Outcome::SelectionLimitExceeded);
            CHECK(clarification->Candidates().empty());
            CHECK(clarification->candidates.front().object == 0);
            CHECK(clarification->RequiresClarification());
            CHECK(clarification->lifetime == oversized->lifetime);
            CHECK(workspace.AgentSceneReferencesCurrent(*clarification));

            const auto prefix = workspace.ReviewAgentSceneReferences({.documentEpoch = oversized->documentEpoch,
                                                                      .documentRevision = oversized->documentRevision,
                                                                      .worldGeneration = focused->scene.value,
                                                                      .objects = std::span{oversized->objects}.first(1),
                                                                      .lifetime = oversized->lifetime});
            REQUIRE(prefix);
            CHECK(prefix->outcome == AgentSceneReferenceReview::Outcome::SelectionLimitExceeded);
            CHECK(prefix->Candidates().empty());
            CHECK(prefix->RequiresClarification());
            CHECK(workspace.AgentSceneReferencesCurrent(*prefix));

            const auto pointed = ReviewReplayAim(workspace, *focused, *oversized, identities);
            REQUIRE(pointed);
            CHECK(pointed->outcome == AgentSceneReferenceReview::Outcome::Candidates);
            CHECK(pointed->Candidates().size() == identities.size());

            select.objectSelection->objects.pop_back();
            workspace.ProcessCommand(select);
            CHECK_FALSE(workspace.AgentSceneReferencesCurrent(*clarification));
            CHECK(clarification->lifetime.IsCancellationRequested());
            const auto narrowed = workspace.ReadSelectedPlayReferences();
            REQUIRE(narrowed);
            CHECK(narrowed->outcome == AgentSceneReferenceReview::Outcome::Candidates);
            CHECK(narrowed->Candidates().size() == MaximumSelection);

            select.objectSelection->objects.push_back(objects[MaximumSelection].id);
            workspace.ProcessCommand(select);
            const auto finalClarification = workspace.ReadSelectedPlayReferences();
            REQUIRE(finalClarification);
            REQUIRE(finalClarification->outcome == AgentSceneReferenceReview::Outcome::SelectionLimitExceeded);
            REQUIRE(workspace.AgentSceneReferencesCurrent(*finalClarification));

            VerifyAimReplayRestart(driver, model, bytes, controller, objects);
            CHECK_FALSE(workspace.AgentSceneReferencesCurrent(*review));
            CHECK_FALSE(workspace.AgentSceneReferencesCurrent(*finalClarification));
            CHECK(finalClarification->lifetime.IsCancellationRequested());
            CHECK(selection->lifetime.IsCancellationRequested());
            CHECK_FALSE(simulator.Value()->ReadSimulatorAim(controller));
            CHECK(workspace.ViewModel().documentRevision.value == selection->documentRevision);
            CHECK_FALSE(workspace.ViewModel().isDirty);
            CHECK_FALSE(workspace.ViewModel().canUndo);
            CHECK_FALSE(workspace.ViewModel().SceneReview());
            const auto disk = LoadProjectScene(root, scene);
            REQUIRE(disk.HasValue());
            CHECK(SceneSource::EncodeSceneSource({.objects = disk.Value().objects}) == saved);
            runtime.Value()->Shutdown();
        }

        TEST_CASE("XR Edit impact recognizes a camera affected by an ancestor transform", "[agent][immersive][scene-review]") {
            const Horo::Tests::OwnedTestDirectory directory{"immersive-camera-ancestry"};
            const auto root = std::filesystem::canonical(directory.Path());
            const auto scene = root / "assets/scenes/main.horo";
            HoroEditorWorkspaceControllerFilesystemTests::PrepareEmptyDefaultScene(root, scene);
            const std::array<SceneSource::SceneObjectSnapshot, 4> objects{{
                {.id = {1}, .name = "Camera rig", .localTransform = {.translation = {1, 0, 0}}},
                {.id = {2}, .parent = SceneSource::SceneObjectId{1}, .name = "Camera mount"},
                {.id = {3},
                 .parent = SceneSource::SceneObjectId{2},
                 .name = "Camera",
                 .localTransform = {.translation = {1, 0, 0}},
                 .components = {.camera = Runtime::CameraComponent{}}},
                {.id = {4}, .name = "Independent prop"},
            }};
            const auto originalDisk = SceneSource::EncodeSceneSource({.objects = objects});
            REQUIRE(static_cast<bool>(std::ofstream{scene, std::ios::binary} << originalDisk));
            Runtime::RuntimeSceneService scenes;
            const CancellationSource lifetime;
            REQUIRE(scenes.Startup(lifetime.Token()).HasValue());
            EditorWorkspaceDependencies dependencies;
            dependencies.world.documentSessionOwner = Assets::AssetId::FromBytes({1});
            EditorWorkspaceController workspace{root, scenes, {}, dependencies};
            REQUIRE_FALSE(workspace.InitializationError());
            const Runtime::FrameContext frame{.frameNumber = 1, .cancellation = lifetime.Token()};
            REQUIRE(scenes.OnPhase(Runtime::RuntimePhase::CommitDeferredLifecycleChanges, frame).HasValue());
            workspace.SynchronizeRuntimeScenePreview();
            const auto fence = workspace.ViewModel().AssetDropFence();
            const InspectionSceneRevision revision{fence.replacementEpoch, fence.revision.value};
            const auto endpoint = workspace.BindSceneInspection("ancestor-camera", 1).lock();
            REQUIRE(endpoint);
            const ObjectInspectionRequest camera{.objects = {3}, .expected = revision};
            const auto before = endpoint->readTransforms(camera);
            REQUIRE(before.HasValue());
            REQUIRE(before.Value().records.size() == 1);
            CHECK(before.Value().records.front().worldPivot == std::array{2.0F, 0.0F, 0.0F});

            const auto transform = [](const std::uint64_t object) {
                return nlohmann::json{{"object", object}, {"translation", {3, 0, 0}}, {"rotationXYZW", {0, 0, 0, 1}}, {"scale", {1, 1, 1}}};
            };
            const auto inspect = [&](nlohmann::json edits, const InspectionSceneRevision expected) {
                edits["scene"] = {{"epoch", expected.epoch}, {"revision", expected.revision}};
                return InspectEditorScenePlanImpact(*endpoint, EditorSceneEditsTool, edits);
            };
            SECTION("moving the rig warns about a camera below its intermediate mount") {
                const auto impact = inspect({{"transforms", nlohmann::json::array({transform(1)})}}, revision);
                REQUIRE(impact.HasValue());
                CHECK(impact.Value().changesPlacementOrRemovesObjects);
                CHECK(impact.Value().changesCamera);
                REQUIRE(impact.Value().entries.size() == 1);
                const auto &entry = impact.Value().entries.front();
                CHECK(entry.object == 1);
                CHECK(entry.proposedLocalPose == Math::Transform{.translation = {3, 0, 0}});
                CHECK_FALSE(entry.primitive);
            }
            SECTION("removing the camera still warns") {
                const auto impact = inspect({{"removals", {3}}}, revision);
                REQUIRE(impact.HasValue());
                CHECK(impact.Value().changesCamera);
            }
            SECTION("moving an unrelated object does not warn about cameras") {
                const auto impact = inspect({{"transforms", nlohmann::json::array({transform(4)})}}, revision);
                REQUIRE(impact.HasValue());
                CHECK_FALSE(impact.Value().changesCamera);
            }
            SECTION("renaming the rig does not change placement") {
                const auto impact = inspect({{"renames", {{{"object", 1}, {"name", "Renamed rig"}}}}}, revision);
                REQUIRE(impact.HasValue());
                CHECK_FALSE(impact.Value().changesPlacementOrRemovesObjects);
                CHECK_FALSE(impact.Value().changesCamera);
            }
            SECTION("creation evidence keeps the exact proposed local placement and mesh") {
                const auto creation = nlohmann::json{{"name", "Marker"},
                                                     {"primitive", "primitive.mesh.sphere"},
                                                     {"translation", {4, -5, 6}},
                                                     {"rotationXYZW", {0.8F, 0, 0, 0.6F}},
                                                     {"scale", {1.5F, 0.5F, 2}}};
                const auto impact = inspect({{"creations", nlohmann::json::array({creation})}}, revision);
                REQUIRE(impact.HasValue());
                REQUIRE(impact.Value().entries.size() == 1);
                const auto &entry = impact.Value().entries.front();
                CHECK(entry.name == "Marker");
                CHECK(entry.object == 0);
                CHECK(entry.primitive == "primitive.mesh.sphere");
                REQUIRE(entry.proposedLocalPose);
                CHECK(entry.proposedLocalPose->translation == Math::Vec3{4, -5, 6});
                CHECK(entry.proposedLocalPose->rotation == Math::Quaternion{0.8F, 0, 0, 0.6F});
                CHECK(entry.proposedLocalPose->scale == Math::Vec3{1.5F, 0.5F, 2});
            }
            SECTION("a different revision cannot supply camera impact evidence") {
                const auto stale =
                    inspect({{"transforms", nlohmann::json::array({transform(1)})}}, {revision.epoch, revision.revision + 1});
                CHECK_FALSE((stale.HasValue() && stale.Value().changesCamera));
            }
            SECTION("the final authored viewport singles out actual camera effects") {
                enum class Change {
                    Ancestor,
                    CameraRemoval,
                    Unrelated,
                    Creation
                };
                const auto change = GENERATE(Change::Ancestor, Change::CameraRemoval, Change::Unrelated, Change::Creation);
                const auto *locale = GENERATE("en-US", "tr-TR");
                CAPTURE(static_cast<int>(change), locale);
                const std::array moves{AgentViewportTransform{.object = change == Change::Ancestor ? 1U : 4U,
                                                              .translation = {3, 0, 0},
                                                              .rotation = {0, 0, 0, 1},
                                                              .scale = {1, 1, 1}}};
                const std::array removals{AgentSceneObjectRemoval{3}};
                const std::array creations{AgentSceneObjectCreation{"Independent marker", std::string{"primitive.mesh.sphere"}, {}}};
                const auto authorize = [] {
                    return true;
                };
                const bool movesObject = change == Change::Ancestor || change == Change::Unrelated;
                const auto staged = endpoint->proposeEdits(revision, std::span{moves}.first(movesObject ? 1 : 0), {}, {},
                                                           std::span{removals}.first(change == Change::CameraRemoval ? 1 : 0),
                                                           std::span{creations}.first(change == Change::Creation ? 1 : 0), authorize);
                REQUIRE(staged.HasValue());
                const auto &model = workspace.ViewModel();
                REQUIRE(model.SceneReview());
                CHECK(model.SceneReview()->id == staged.Value());
                CHECK(model.SceneReview()->requiresSpatialWarning);
                CHECK_FALSE(model.SceneReview()->impactConfirmed);

                auto gui = std::make_unique<Tests::EditorGuiContextFixture>(ImVec2{1280, 1100});
                ImGui::GetIO().IniFilename = nullptr;
                gui->settings.settings = DefaultEditorSettings();
                Theme::ApplyCurrentTheme();
                const auto catalog =
                    std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor" / (std::string{locale} + ".json");
                REQUIRE(gui->localization.LoadCatalogFile(catalog));
                REQUIRE(gui->localization.Prepare(LocaleTag{locale}));
                REQUIRE(gui->localization.ActivatePrepared());
                WorkspacePanelRegistry panels;
                panels.RegisterPanel(std::make_shared<ViewportPanel>());
                auto input = gui->input.PushContext(Input::InputContextId{"scene-camera-review"}, Input::InputContextKind::EditorWorkspace);
                EditorWorkspaceView view{gui->context, panels, 0, gui->input, input};
                const auto compact = [](std::string value) {
                    std::erase_if(value, [](const char byte) {
                        return byte == ' ' || byte == '\n' || byte == '\r';
                    });
                    return value;
                };
                const auto draw = [&] {
                    gui->imgui.BeginFrame();
                    EditorWorkspaceViewCommandData command;
                    ImGui::LogToBuffer();
                    view.Draw(model, command, {.width = 1280, .height = 1100});
                    const std::string log{ImGui::GetCurrentContext()->LogBuffer.c_str()};
                    ImGui::LogFinish();
                    gui->imgui.EndFrame();
                    CHECK(command.command == EditorWorkspaceViewCommand::None);
                    CHECK_FALSE(command.agentSceneReviewDecision);
                    return compact(log);
                };
                const auto genericWarning = compact(gui->localization.Get("editor", "workspace.viewport.agent_review.spatial_warning"));
                const auto cameraWarning = compact(gui->localization.Get("editor", "workspace.local_agent.xr_edit_plan_camera_warning"));
                const bool cameraAffected = change == Change::Ancestor || change == Change::CameraRemoval;
                const auto action = [&](const char *key) {
                    return "[" + compact(gui->localization.GetScoped("editor", "workspace.viewport.agent_review", key)) + "]";
                };
                const auto apply = action(cameraAffected ? "apply_camera_changes" : "apply");
                const auto confirm = action(cameraAffected ? "confirm_camera_impact" : "confirm_spatial_impact");
                static_cast<void>(draw());
                const auto pending = draw();
                CHECK(pending.find(genericWarning) != std::string::npos);
                CHECK((pending.find(cameraWarning) != std::string::npos) == cameraAffected);
                CHECK(pending.find(confirm) != std::string::npos);
                CHECK(pending.find(apply) == std::string::npos);

                REQUIRE(workspace.ConfirmAgentSceneReviewImpact(staged.Value()).HasValue());
                const auto confirmed = draw();
                CHECK(confirmed.find(apply) != std::string::npos);
                CHECK(confirmed.find(confirm) == std::string::npos);
                REQUIRE(workspace.CancelAgentSceneReview(staged.Value()));
                CHECK_FALSE(model.SceneReview());
                const auto cancelled = draw();
                CHECK(cancelled.find(cameraWarning) == std::string::npos);
                CHECK(cancelled.find(genericWarning) == std::string::npos);
                std::ifstream inputFile{scene, std::ios::binary};
                REQUIRE(inputFile.good());
                CHECK(std::string(std::istreambuf_iterator<char>{inputFile}, {}) == originalDisk);
            }

            const auto after = endpoint->readTransforms(camera);
            REQUIRE(after.HasValue());
            REQUIRE(after.Value().records.size() == 1);
            CHECK(after.Value().records.front().worldPivot == before.Value().records.front().worldPivot);
            CHECK(workspace.ViewModel().AssetDropFence().revision == fence.revision);
            CHECK_FALSE(workspace.ViewModel().isDirty);
            CHECK_FALSE(workspace.ViewModel().canUndo);
            CHECK_FALSE(workspace.ViewModel().SceneReview());
        }

        TEST_CASE("Staged Scene review reports a competing authored revision", "[agent][immersive][scene-review]") {
            using HoroEditorWorkspaceControllerFilesystemTests::SceneCommand;
            using Action = EditorWorkspaceViewCommandData::AgentSceneReviewDecision::Action;
            const auto *locale = GENERATE("en-US", "tr-TR");
            LocalizationService localization{LocaleTag{locale}};
            const auto catalog =
                std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor" / (std::string{locale} + ".json");
            REQUIRE(localization.LoadCatalogFile(catalog));
            REQUIRE(localization.Prepare(LocaleTag{locale}));
            REQUIRE(localization.ActivatePrepared());

            const Horo::Tests::OwnedTestDirectory directory{"immersive-staged-conflict"};
            const auto root = std::filesystem::canonical(directory.Path());
            const auto scene = root / "assets/scenes/main.horo";
            HoroEditorWorkspaceControllerFilesystemTests::PrepareEmptyDefaultScene(root, scene);
            const std::array<SceneSource::SceneObjectSnapshot, 2> authored{{
                {.id = {1}, .name = "Proposal object", .primitiveMesh = Runtime::PrimitiveMeshDescriptor{}},
                {.id = {2}, .name = "Other object"},
            }};
            REQUIRE(static_cast<bool>(std::ofstream{scene, std::ios::binary} << SceneSource::EncodeSceneSource({.objects = authored})));

            Runtime::RuntimeSceneService scenes;
            const CancellationSource lifetime;
            REQUIRE(scenes.Startup(lifetime.Token()).HasValue());
            EditorWorkspaceDependencies dependencies;
            dependencies.localization = &localization;
            dependencies.world.documentSessionOwner = Assets::AssetId::FromBytes({1});
            EditorWorkspaceController workspace{root, scenes, {}, dependencies};
            REQUIRE_FALSE(workspace.InitializationError());
            const Runtime::FrameContext frame{.frameNumber = 1, .cancellation = lifetime.Token()};
            REQUIRE(scenes.OnPhase(Runtime::RuntimePhase::CommitDeferredLifecycleChanges, frame).HasValue());
            workspace.SynchronizeRuntimeScenePreview();

            std::vector<NotificationEvent> conflicts;
            const auto subscription = workspace.DataBus().Subscribe<NotificationEvent>([&](const NotificationEvent &event) {
                if (event.deduplicationKey == "scene::agent_scene_review_revision_conflict")
                    conflicts.push_back(event);
            });
            const auto fence = workspace.ViewModel().AssetDropFence();
            const InspectionSceneRevision base{fence.replacementEpoch, fence.revision.value};
            const Math::Transform proposed{.translation = {3, 0, 0}};
            const std::array updates{SceneObjectTransformUpdate{authored.front().id, proposed}};
            CancellationSource proposal;
            const auto staged = workspace.PreviewAgentSceneEdits(base, updates, {}, proposal.Token());
            REQUIRE(staged.HasValue());
            const auto *review = workspace.ViewModel().SceneReview();
            REQUIRE(review);
            REQUIRE(review->hasSpatialPreview);
            REQUIRE(workspace.ViewportScene().instances.size() == 2);
            const auto identity = review->workspaceIdentity;
            const auto decide = [&](const Action action) {
                EditorWorkspaceViewCommandData command{.command = EditorWorkspaceViewCommand::ResolveAgentSceneReview};
                command.agentSceneReviewDecision = {staged.Value(), action, identity};
                workspace.ProcessCommand(command);
            };

            SECTION("a committed edit withdraws the ghost and discloses both revisions once") {
                workspace.ProcessCommand({.command = EditorWorkspaceViewCommand::UpdateObjectName,
                                          .objectPayload = authored.back().id,
                                          .stringPayload = "Renamed independently"});
                const auto current = workspace.ViewModel().AssetDropFence().revision.value;
                REQUIRE(current > base.revision);
                CHECK_FALSE(workspace.ViewModel().SceneReview());
                CHECK(workspace.ViewportScene().instances.size() == 1);
                CHECK(workspace.ViewModel().objects.front().localTransform == authored.front().localTransform);
                CHECK(workspace.ViewModel().objects.back().name == "Renamed independently");
                CHECK(workspace.ApproveAgentSceneReview(staged.Value()).HasError());
                workspace.SynchronizeRuntimeScenePreview();
                REQUIRE(conflicts.size() == 1);
                CHECK(conflicts.front().severity == NotificationSeverity::Warning);
                const auto &pattern = localization.Get("editor", "workspace.viewport.agent_review.revision_conflict");
                CHECK(conflicts.front().message == std::vformat(pattern, std::make_format_args(base.revision, current)));
                workspace.ProcessCommand(SceneCommand(EditorWorkspaceViewCommand::UndoScene));
                CHECK(workspace.ViewModel().objects.back().name == authored.back().name);
                CHECK_FALSE(workspace.ViewModel().canUndo);
                CHECK(conflicts.size() == 1);
            }
            SECTION("applying the staged review does not report a conflict") {
                decide(Action::ConfirmImpact);
                decide(Action::Apply);
                CHECK(workspace.ViewModel().objects.front().localTransform == proposed);
                CHECK(workspace.ViewModel().AssetDropFence().revision.value > base.revision);
                CHECK_FALSE(workspace.ViewModel().SceneReview());
                CHECK(conflicts.empty());
            }
            SECTION("discarding the staged review does not report a conflict") {
                decide(Action::Discard);
                CHECK_FALSE(workspace.ViewModel().SceneReview());
                CHECK(workspace.ViewModel().AssetDropFence().revision.value == base.revision);
                CHECK(conflicts.empty());
            }
            SECTION("an invalid independent edit does not report a revision conflict") {
                workspace.ProcessCommand(
                    {.command = EditorWorkspaceViewCommand::UpdateObjectName, .objectPayload = authored.back().id, .stringPayload = ""});
                CHECK(workspace.ViewModel().objects.back().name == authored.back().name);
                CHECK(workspace.ViewModel().AssetDropFence().revision.value == base.revision);
                CHECK(conflicts.empty());
            }
            SECTION("an already revoked review does not report a revision conflict") {
                proposal.RequestCancellation();
                workspace.ProcessCommand({.command = EditorWorkspaceViewCommand::UpdateObjectName,
                                          .objectPayload = authored.back().id,
                                          .stringPayload = "Renamed once the review ended"});
                CHECK(workspace.ViewModel().AssetDropFence().revision.value > base.revision);
                CHECK_FALSE(workspace.ViewModel().SceneReview());
                CHECK(conflicts.empty());
            }
        }

        TEST_CASE("The viewport light brush stages only its exact approved authored Scene targets", "[agent][scene-review][magic-tool]") {
            using namespace McpCommandTests;
            constexpr auto Project = "project-one";
            constexpr auto Tool = "viewport.propose_light_state";
            const Horo::Tests::OwnedTestDirectory directory{"workspace-light-brush"};
            const auto root = std::filesystem::canonical(directory.Path());
            const auto scene = root / "assets/scenes/main.horo";
            HoroEditorWorkspaceControllerFilesystemTests::PrepareEmptyDefaultScene(root, scene);
            const Runtime::LightComponent light{.kind = Runtime::LightKind::Point};
            const std::array<SceneSource::SceneObjectSnapshot, 3> objects{{
                {.id = {7}, .name = "Inside light", .localTransform = {.translation = {0.25F, 0, 0}}, .components = {.light = light}},
                {.id = {8}, .name = "Outside light", .localTransform = {.translation = {3, 0, 0}}, .components = {.light = light}},
                {.id = {9}, .name = "Inside prop", .localTransform = {.translation = {-0.25F, 0, 0}}},
            }};
            const auto originalDisk = SceneSource::EncodeSceneSource({.objects = objects});
            REQUIRE(static_cast<bool>(std::ofstream{scene, std::ios::binary} << originalDisk));

            Runtime::RuntimeSceneService scenes;
            const CancellationSource lifetime;
            REQUIRE(scenes.Startup(lifetime.Token()).HasValue());
            EditorWorkspaceDependencies dependencies;
            dependencies.world.documentSessionOwner = Assets::AssetId::FromBytes({1});
            EditorWorkspaceController workspace{root, scenes, {}, dependencies};
            REQUIRE_FALSE(workspace.InitializationError());
            const Runtime::FrameContext frame{.frameNumber = 1, .cancellation = lifetime.Token()};
            REQUIRE(scenes.OnPhase(Runtime::RuntimePhase::CommitDeferredLifecycleChanges, frame).HasValue());
            workspace.SynchronizeRuntimeScenePreview();
            const auto &view = workspace.ViewModel();
            const auto fence = view.AssetDropFence();
            const auto endpoint = workspace.BindSceneInspection(Project, 3);
            EditorCommandMcpAdmission admission{
                .client = "light-brush-test",
                .project = Project,
                .trustRevision = 3,
                .grants = {std::string{EditorSceneInspectionGrant}, std::string{EditorSceneProposalGrant}},
            };
            const auto opened = EditorCommandMcpSession::Create({.inspection = endpoint}, std::move(admission), Mcp::Test::Authorization());
            REQUIRE(opened.HasValue());
            auto &session = *opened.Value();
            const auto brushRequest = [&](std::string name, Json targets) {
                return Command(std::move(name), Tool,
                               {{"scene", {{"epoch", fence.replacementEpoch}, {"revision", fence.revision.value}}},
                                {"objects", std::move(targets)},
                                {"enabled", false},
                                {"brush", {{"pointsMeters", {{0, -1, 0}, {0, 1, 0}}}, {"radiusMeters", 1}}}});
            };
            const auto authoredUnchanged = [&] {
                CHECK(view.documentRevision == fence.revision);
                CHECK_FALSE(view.isDirty);
                CHECK_FALSE(view.canUndo);
                for (const auto id : {objects[0].id, objects[1].id}) {
                    const auto object = std::ranges::find(view.objects, id, &SceneObject::id);
                    REQUIRE(object != view.objects.end());
                    REQUIRE(object->components.light);
                    CHECK(object->components.light->enabled);
                }
            };

            const auto unapproved = brushRequest("unapproved-brush", {7});
            CHECK(session.Client()->Call(unapproved).HasError());
            CHECK_FALSE(view.SceneReview());
            const std::array invalidTargets{std::pair{8, "mcp.tool_input_invalid"}, std::pair{9, "scene_transaction.invalid"}};
            for (const auto &[target, reason] : invalidTargets) {
                const auto mixed = brushRequest("mixed-brush-" + std::to_string(target), {7, target});
                Approve(session, mixed);
                const auto rejected = Execute(session, mixed);
                CHECK(rejected.at("status") == "failed");
                CHECK(rejected.at("error").at("code") == reason);
                CHECK_FALSE(view.SceneReview());
                authoredUnchanged();
            }

            const auto single = brushRequest("inside-light", {7});
            Approve(session, single);
            const auto staged = Execute(session, single);
            REQUIRE(staged.at("status") == "succeeded");
            REQUIRE(view.SceneReview());
            const auto &review = *view.SceneReview();
            CHECK(staged.at("result").at("reviewId") == std::to_string(review.id));
            REQUIRE(review.lights.size() == 1);
            CHECK(review.lights.front().object == objects[0].id.value);
            CHECK(review.lights.front().name == objects[0].name);
            CHECK_FALSE(review.lights.front().enabled);
            authoredUnchanged();

            REQUIRE(session.Close().HasValue());
            workspace.SynchronizeRuntimeScenePreview();
            CHECK_FALSE(view.SceneReview());
            authoredUnchanged();
            std::ifstream disk{scene, std::ios::binary};
            REQUIRE(disk.good());
            CHECK(std::string(std::istreambuf_iterator<char>{disk}, {}) == originalDisk);
        }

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
            auto opened =
                EditorCommandMcpSession::Create({.inspection = endpoint},
                                                {"immersive-replay", std::string{Project}, 3, {std::string{EditorSceneProposalGrant}}},
                                                Mcp::Test::Authorization());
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
            const auto hits =
                CollectImmersivePointingHits(aligned.envelope->Spatial(), identity.worldGeneration, ImmersivePointingReviewKind::Objects);
            REQUIRE(hits);
            REQUIRE(hits->count == 1);
            const auto object = hits->hits.front().object.value;

            const std::array tools{std::string{"scene.propose_edits"}};
            CancellationSource permission;
            const auto catalog = fixture.owner.CaptureMcpCatalog(source, session, Project, tools, permission.Token());
            REQUIRE(catalog);
            Agent::ModelRequest prompt{.model = "replay",
                                       .messages = {
                                           {.role = Agent::ModelRole::User, .text = std::string{speech.PreviewText(Kind::Final)}}}};
            auto cutoff = ray.cutoff;
            cutoff.origin = XR::XRWorldOriginRevision::Create(2).Value();
            CHECK_FALSE(fixture.owner.CaptureMcpPlan(source, prompt, *catalog, *aligned.envelope, cutoff));
            const auto unowned =
                ImmersiveCommandEnvelope::Assemble(source, speech, ImmersiveSpatialHistoryView{source, ray.cutoff, std::span{&ray, 1}});
            REQUIRE(unowned.envelope);
            CHECK_FALSE(fixture.owner.CaptureMcpPlan(source, prompt, *catalog, *unowned.envelope, ray.cutoff));
            auto request = fixture.owner.CaptureMcpPlan(source, std::move(prompt), *catalog, *aligned.envelope, ray.cutoff);
            REQUIRE(request);
            Platform::ProjectReadContext project{std::string{Project},
                                                 identity.projectOpening,
                                                 {},
                                                 std::chrono::steady_clock::now() + std::chrono::seconds{10},
                                                 {}};
            Agent::AgentContextReaders readers;
            readers.isCurrent = [](const auto &) {
                return true;
            };
            readers.redact = [](const auto &, std::string_view value) {
                return Result<std::string>::Success(std::string{value});
            };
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
                                           {"rotationXYZW",
                                            {desired.rotation.x, desired.rotation.y, desired.rotation.z, desired.rotation.w}},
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

                SECTION("an authored branch after Undo replaces the approval before the regular autosave interval") {
                    workspace.ProcessCommand({.command = EditorWorkspaceViewCommand::UndoScene});
                    REQUIRE_FALSE(workspace.ViewModel().isDirty);
                    workspace.ProcessCommand({.command = EditorWorkspaceViewCommand::UpdateObjectName,
                                              .objectPayload = original.id,
                                              .stringPayload = "User branch"});
                    REQUIRE(workspace.ViewModel().isDirty);
                    REQUIRE(workspace.ViewModel().objects.front().name == "User branch");
                    workspace.UpdateAutosave(1.0F, 10);
                    const auto branch = InspectProjectSceneRecovery(root, scenePath);
                    REQUIRE(branch.HasValue());
                    REQUIRE(branch.Value());
                    CHECK_FALSE(branch.Value()->approval);
                    REQUIRE(branch.Value()->objects.size() == 1);
                    CHECK(branch.Value()->objects.front().name == "User branch");
                    CHECK(branch.Value()->objects.front().localTransform == original.localTransform);
                }

                SECTION("Redo before branching keeps the approved checkpoint on its normal interval") {
                    workspace.ProcessCommand({.command = EditorWorkspaceViewCommand::UndoScene});
                    REQUIRE_FALSE(workspace.ViewModel().isDirty);
                    workspace.ProcessCommand({.command = EditorWorkspaceViewCommand::RedoScene});
                    REQUIRE(workspace.ViewModel().objects.front().localTransform == desired);
                    workspace.ProcessCommand({.command = EditorWorkspaceViewCommand::UpdateObjectName,
                                              .objectPayload = original.id,
                                              .stringPayload = "User edit"});
                    REQUIRE(workspace.ViewModel().objects.front().name == "User edit");
                    workspace.UpdateAutosave(1.0F, 10);
                    const auto retained = InspectProjectSceneRecovery(root, scenePath);
                    REQUIRE(retained.HasValue());
                    REQUIRE(retained.Value());
                    CHECK(retained.Value()->approval == recovered.Value()->approval);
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
