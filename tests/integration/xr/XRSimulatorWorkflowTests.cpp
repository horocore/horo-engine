#include "Horo/Application/ProjectCompatibility.h"
#include "Horo/Foundation/Platform.h"
#include "Horo/XR/XRErrors.h"
#include "Horo/XR/XRSessionErrors.h"
#include "SimulatorProjectWorkflow.h"
#include "support/OwnedTestDirectory.h"
#include "support/xr/XRSimulatorSampleProject.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <cstdlib>
#include <fstream>

namespace {
    using namespace Horo;
    using namespace Horo::XR;
    using namespace Horo::Editor;
    using namespace Horo::Application::Internal;

    struct Project final {
        Tests::OwnedTestDirectory owned{"horo-xr-workflow"};
        const std::filesystem::path root{owned.Path() / "project"};

        Project() {
            std::filesystem::copy(std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "examples/xr-simulator", root,
                                  std::filesystem::copy_options::recursive);
        }
    };

    std::unique_ptr<SimulatorProjectWorkflow> Open(const std::filesystem::path &root) {
        auto created = SimulatorProjectWorkflow::Create({.projectRoot = root});
        INFO((created.HasError() ? created.ErrorValue().code.Value() : "success"));
        INFO((created.HasError() ? created.ErrorValue().message : "success"));
        REQUIRE(created.HasValue());
        return std::move(created).Value();
    }

    std::string Describe(const Error &error) {
        std::string result;
        const Error *node = &error;
        for (std::size_t depth = 0; node && depth < 8; ++depth) {
            result += node->domain.Value() + "/" + node->code.Value() + ": " + node->message.substr(0, 512) + "\n";
            node = node->cause.Get();
        }
        return result;
    }

    void Apply(SimulatorProjectWorkflow &workflow, const XRSimulatorCommandKind kind) {
        const auto state = workflow.Model().Snapshot();
        const auto result = workflow.Model().Apply({state.state.session.session, kind, {}});
        INFO((result.HasError() ? Describe(result.ErrorValue()) : std::string{"success"}));
        REQUIRE(result.HasValue());
    }

    void Move(SimulatorProjectWorkflow &workflow, const float x) {
        const auto state = workflow.Model().Snapshot();
        auto controls = state.controls;
        REQUIRE(controls.actionCount == 1);
        controls.actions[0].x = x;
        REQUIRE(workflow.Model().Apply({state.state.session.session, XRSimulatorCommandKind::Controls, controls}).HasValue());
    }

    void Frame(SimulatorProjectWorkflow &workflow) {
        const auto result = workflow.Frame();
        INFO((result.HasError() ? Describe(result.ErrorValue()) : std::string{"success"}));
        REQUIRE(result.HasValue());
    }

    float X(const SimulatorProjectWorkflow &workflow) {
        const auto result = workflow.Position({2});
        REQUIRE(result.HasValue());
        return result.Value().x;
    }

    void Write(const std::filesystem::path &path, std::span<const std::byte> bytes) {
        std::filesystem::create_directories(path.parent_path());
        std::ofstream stream{path, std::ios::binary | std::ios::trunc};
        stream.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        stream.close();
        REQUIRE_FALSE(stream.fail());
    }

    XRSimulatorStep LifecycleEvent(const XRSessionEvent event) {
        return {.event = event, .executeFrame = false, .shouldRender = false, .deltaNanoseconds = 0};
    }

    Result<void> StageControls(SimulatorProjectWorkflow &workflow, const XRSimulatorStep &controls) {
        return workflow.Model().Apply({workflow.Model().Snapshot().state.session.session, XRSimulatorCommandKind::Controls, controls});
    }

    void ArmRunningCapture(SimulatorProjectWorkflow &workflow) {
        Frame(workflow);
        Apply(workflow, XRSimulatorCommandKind::ArmCapture);
        Frame(workflow);
        REQUIRE(StageControls(workflow, LifecycleEvent(XRSessionEvent::VisibilityLost)).HasValue());
        Frame(workflow);
        const auto state = workflow.Model().Snapshot().state;
        REQUIRE(state.session.state == XRSessionState::Running);
        REQUIRE(state.capture.state == XRSimulatorCaptureState::Capturing);
    }

    XRSimulatorScenario FaultScenario(const XRSimulatorStep &ordinary, const XRSimulatorBindingFingerprint &bindings) {
        auto delayed = ordinary;
        delayed.shouldRender = false;
        delayed.failure = XRFakeFailure::Wait;
        delayed.deltaNanoseconds *= 3;
        auto resumed = ordinary;
        resumed.actions[0].x = 0.5F;
        const std::array steps{ordinary,
                               delayed,
                               LifecycleEvent(XRSessionEvent::FocusLost),
                               LifecycleEvent(XRSessionEvent::BecameFocused),
                               resumed,
                               LifecycleEvent(XRSessionEvent::SessionLost)};
        auto scenario = XRSimulatorScenario::Create({.steps = steps, .bindings = bindings});
        REQUIRE(scenario.HasValue());
        return std::move(scenario).Value();
    }

    TEST_CASE("Materialize typed XR simulator project and genuine recorded sample", "[.materialize][xr-simulator-materialize]") {
        const auto *destination = std::getenv("HORO_XR_SAMPLE_OUTPUT");
        REQUIRE(destination != nullptr);
        const std::filesystem::path root{destination};
        Tests::MaterializeXRSimulatorSample(root);
        auto workflow = Open(root);
        Move(*workflow, 0.5F);
        Apply(*workflow, XRSimulatorCommandKind::ArmCapture);
        Frame(*workflow);
        Frame(*workflow);
        Frame(*workflow);
        REQUIRE(X(*workflow) == Catch::Approx(1.5F));
        Apply(*workflow, XRSimulatorCommandKind::StopCapture);
        const auto view = workflow->Model().Snapshot();
        const auto encoded = workflow->Model().Export(view.state.session.session);
        REQUIRE(encoded.HasValue());
        Write(root / "Scenarios/recorded-movement.json", encoded.Value());
        const auto decoded = ParseXRSimulatorScenario(encoded.Value());
        REQUIRE(decoded.HasValue());
        std::vector<XRSimulatorStep> authored(decoded.Value().Steps().begin(), decoded.Value().Steps().end());
        for (auto &step : authored)
            step.actions[0].x = 0.25F;
        const auto synthetic = XRSimulatorScenario::Create({.steps = authored, .bindings = decoded.Value().BindingFingerprint()});
        REQUIRE(synthetic.HasValue());
        const auto syntheticBytes = EncodeXRSimulatorScenario(synthetic.Value());
        REQUIRE(syntheticBytes.HasValue());
        Write(root / "Scenarios/synthetic-movement.json", syntheticBytes.Value());
        const auto fault = EncodeXRSimulatorScenario(FaultScenario(authored.front(), decoded.Value().BindingFingerprint()));
        REQUIRE(fault.HasValue());
        Write(root / "Scenarios/focus-and-session-loss.json", fault.Value());
    }

    TEST_CASE("Simulator sample loads real project Lua Scene and consumed view without authored camera", "[xr][simulator][workflow]") {
        Project project;
        REQUIRE(Application::LoadProjectMetadata(project.root).HasValue());
        auto workflow = Open(project.root);
        REQUIRE(workflow->SceneIdentity().IsValid());
        REQUIRE(workflow->Model().Snapshot().available);
        Move(*workflow, 0.5F);
        Frame(*workflow);
        REQUIRE(X(*workflow) == Catch::Approx(0.5F));
        const auto before = workflow->Preview();
        REQUIRE(before.has_value());
        const auto view = workflow->Model().Snapshot();
        auto controls = view.controls;
        controls.sources[0].pose.position.x += 1;
        for (std::size_t index = 0; index < controls.viewCount; ++index)
            controls.views[index].position.x += 1;
        REQUIRE(workflow->Model().Apply({view.state.session.session, XRSimulatorCommandKind::Controls, controls}).HasValue());
        Frame(*workflow);
        REQUIRE(workflow->Preview().has_value());
        REQUIRE(workflow->Preview()->position.x == Catch::Approx(before->position.x + 1));
    }

    TEST_CASE("Simulator project pause single step resume and reset use genuine owner fences", "[xr][simulator][workflow]") {
        Project project;
        auto workflow = Open(project.root);
        Move(*workflow, 0.5F);
        Frame(*workflow);
        const auto x = X(*workflow);
        const auto scene = workflow->SceneIdentity();
        REQUIRE(workflow->Pause().HasValue());
        Frame(*workflow);
        REQUIRE(X(*workflow) == Catch::Approx(x));
        REQUIRE(workflow->Step().HasValue());
        Frame(*workflow);
        REQUIRE(X(*workflow) == Catch::Approx(x + 0.5F));
        Frame(*workflow);
        REQUIRE(X(*workflow) == Catch::Approx(x + 0.5F));
        REQUIRE(workflow->Resume().HasValue());
        Frame(*workflow);
        REQUIRE(X(*workflow) == Catch::Approx(x + 1));
        const auto prior = workflow->Model().Snapshot();
        Apply(*workflow, XRSimulatorCommandKind::Reset);
        REQUIRE(workflow->Model().Snapshot().state.session.session != prior.state.session.session);
        REQUIRE(workflow->SceneIdentity() == scene);
        REQUIRE(workflow->Model().Apply({prior.state.session.session, XRSimulatorCommandKind::Controls, prior.controls}).HasError());
    }

    TEST_CASE("Simulator project admits one fixed step per pending simulator sample", "[xr][simulator][workflow]") {
        Project project;
        auto workflow = Open(project.root);
        Move(*workflow, 0.5F);
        Frame(*workflow);
        const auto initial = X(*workflow);
        REQUIRE(workflow->Pause().HasValue());
        Frame(*workflow);

        REQUIRE(workflow->Step().HasValue());
        const auto duplicate = workflow->Step();
        CHECK(duplicate.HasError());
        if (duplicate.HasError())
            CHECK(duplicate.ErrorValue().code.Value() == XRErrors::OperationIncompatible.code.Value());
        Frame(*workflow);
        CHECK(X(*workflow) == Catch::Approx(initial + 0.5F));

        REQUIRE(workflow->Step().HasValue());
        Frame(*workflow);
        CHECK(X(*workflow) == Catch::Approx(initial + 1.0F));
        Frame(*workflow);
        CHECK(X(*workflow) == Catch::Approx(initial + 1.0F));
    }

    /** @brief Queues one paused step and retains the project and the pre-step observation for assertions. */
    struct PausedStepFixture final {
        Project project;
        std::unique_ptr<SimulatorProjectWorkflow> workflow{Open(project.root)};
        float initial{};
        XRSimulatorSnapshot before;

        PausedStepFixture() {
            Move(*workflow, 0.5F);
            Frame(*workflow);
            REQUIRE(workflow->Pause().HasValue());
            initial = X(*workflow);
            before = workflow->Model().Snapshot().state;
            REQUIRE(workflow->Step().HasValue());
        }
    };

    TEST_CASE("Simulator project retires a pending paused step when resuming before Input", "[xr][simulator][workflow]") {
        const PausedStepFixture paused;
        auto &workflow = *paused.workflow;
        REQUIRE(workflow.Resume().HasValue());
        Frame(workflow);
        const auto running = workflow.Model().Snapshot().state;
        CHECK(running.session.session == paused.before.session.session);
        CHECK(running.playback == XRSimulatorPlayback::Running);
        CHECK(running.cursor == paused.before.cursor + 1);
        CHECK(X(workflow) == Catch::Approx(paused.initial + 0.5F));
    }

    TEST_CASE("Simulator project retires a pending paused step only on a successful import", "[xr][simulator][workflow]") {
        const PausedStepFixture paused;
        auto &workflow = *paused.workflow;
        const auto asset = workflow.Artifacts()->ReadScenario("Scenarios/focus-and-session-loss.json");
        REQUIRE(asset.HasValue());

        SECTION("the replacement waits for explicit replay") {
            REQUIRE(workflow.Model().Import(paused.before.session.session, asset.Value()).HasValue());
            const auto imported = workflow.Model().Snapshot().state;
            REQUIRE(imported.session.session != paused.before.session.session);
            REQUIRE(imported.playback == XRSimulatorPlayback::Paused);
            Frame(workflow);
            const auto held = workflow.Model().Snapshot().state;
            CHECK(held.session.session == imported.session.session);
            CHECK(held.cursor == 0);
            CHECK(held.relativeNanoseconds == 0);
            CHECK_FALSE(workflow.Preview());
            CHECK(X(workflow) == Catch::Approx(paused.initial));

            Apply(workflow, XRSimulatorCommandKind::Replay);
            REQUIRE(workflow.Resume().HasValue());
            Frame(workflow);
            CHECK(workflow.Model().Snapshot().state.cursor == 1);
            CHECK(X(workflow) == Catch::Approx(paused.initial + 0.25F));
        }

        SECTION("an import addressed to a stale session preserves the authorized step") {
            auto stale = paused.before.session.session;
            ++stale.slot.generation;
            const auto denied = workflow.Model().Import(stale, asset.Value());
            REQUIRE(denied.HasError());
            CHECK(denied.ErrorValue().code.Value() == XRErrors::IdentityStale.code.Value());
            Frame(workflow);
            const auto stepped = workflow.Model().Snapshot().state;
            CHECK(stepped.session.session == paused.before.session.session);
            CHECK(stepped.playback == XRSimulatorPlayback::Paused);
            CHECK(stepped.cursor == paused.before.cursor + 1);
            CHECK(X(workflow) == Catch::Approx(paused.initial + 0.5F));
        }
    }

    /** @brief Publishes and rereads genuine movement captured through the project's Input owner. */
    std::vector<std::byte> RecordAndReadMovement(SimulatorProjectWorkflow &workflow) {
        Apply(workflow, XRSimulatorCommandKind::ArmCapture);
        Move(workflow, 0.25F);
        Frame(workflow);
        Move(workflow, 0.5F);
        Frame(workflow);
        Apply(workflow, XRSimulatorCommandKind::StopCapture);
        const auto state = workflow.Model().Snapshot();
        const auto bytes = workflow.Model().Export(state.state.session.session);
        REQUIRE(bytes.HasValue());
        AtomicFileReplacementReceipt publication;
        REQUIRE(workflow.Artifacts()->WriteCapture("interaction.json", bytes.Value(), publication).HasValue());
        REQUIRE(publication.WasCommitted());
        const auto relative = std::string{workflow.Artifacts()->PublicationNamespace()} + "/interaction.json";
        auto reread = workflow.Artifacts()->ReadScenario(relative);
        REQUIRE(reread.HasValue());
        REQUIRE(reread.Value() == bytes.Value());
        const auto scenario = ParseXRSimulatorScenario(reread.Value());
        REQUIRE(scenario.HasValue());
        REQUIRE(scenario.Value().Steps()[0].actions[0].x == 0.25F);
        REQUIRE(scenario.Value().Steps()[1].actions[0].x == 0.5F);
        return std::move(reread).Value();
    }

    TEST_CASE("Simulator actual recorded Input replays on a fresh project owner and rejects malformed replacement",
              "[xr][simulator][workflow]") {
        Project project;
        auto first = Open(project.root);
        const auto recorded = RecordAndReadMovement(*first);
        const auto sourceSession = first->Model().Snapshot().state.session.session;
        auto second = Open(project.root);
        auto target = second->Model().Snapshot();
        REQUIRE(second->Model().Import(target.state.session.session, recorded).HasValue());
        const auto imported = second->Model().Snapshot();
        REQUIRE(imported.state.playback == XRSimulatorPlayback::Paused);
        const auto premature = second->Model().Apply({imported.state.session.session, XRSimulatorCommandKind::Replay, {}});
        INFO((premature.HasError() ? Describe(premature.ErrorValue()) : std::string{"unexpected success"}));
        REQUIRE(premature.HasError());
        REQUIRE(ErrorChainContains(premature.ErrorValue(), ErrorDomainId{"horo.input"}, ErrorCode{"input.collection.stale"}));
        REQUIRE(second->Model().Snapshot().state.session.session == imported.state.session.session);
        REQUIRE(second->Model().Snapshot().state.cursor == imported.state.cursor);
        const auto neutralX = X(*second);
        Frame(*second);
        REQUIRE(X(*second) == Catch::Approx(neutralX));
        REQUIRE(second->Model().Snapshot().state.cursor == imported.state.cursor);
        Apply(*second, XRSimulatorCommandKind::Replay);
        Frame(*second);
        Frame(*second);
        REQUIRE(X(*second) == Catch::Approx(X(*first)));
        const auto completedX = X(*second);
        Frame(*second);
        Frame(*second);
        REQUIRE(X(*second) == Catch::Approx(completedX));
        REQUIRE_FALSE(second->Preview().has_value());
        REQUIRE(second->Model().Snapshot().state.session.session != sourceSession);
        target = second->Model().Snapshot();
        const std::string malformed = "{\"version\":1,\"version\":1}";
        REQUIRE(
            second->Model().Import(target.state.session.session, std::as_bytes(std::span{malformed.data(), malformed.size()})).HasError());
        REQUIRE(second->Model().Snapshot().state.session.session == target.state.session.session);
    }

    TEST_CASE("Shipped simulator hand scenario publishes both samples without moving gameplay", "[xr][simulator][workflow][hand-sample]") {
        Project project;
        auto workflow = Open(project.root);
        const auto asset = workflow->Artifacts()->ReadScenario("Scenarios/hand-tracking.json");
        REQUIRE(asset.HasValue());
        const auto decoded = ParseXRSimulatorScenario(asset.Value());
        REQUIRE(decoded.HasValue());
        REQUIRE(decoded.Value().Provenance() == XRSimulatorProvenance::SyntheticScenario);
        const auto steps = decoded.Value().Steps();
        REQUIRE(steps.size() == 2);
        REQUIRE(steps[0].jointCount == 2);
        CHECK(steps[0].joints[0].joint == XRHandJoint::Palm);
        CHECK(steps[0].joints[1].joint == XRHandJoint::IndexTip);
        CHECK(steps[0].joints[1].hand == XRHandedness::Left);
        CHECK(steps[0].joints[1].radiusMeters.value_or(0.0F) == Catch::Approx(0.008F));
        REQUIRE(steps[1].jointCount == 1);
        CHECK(steps[1].joints[0].joint == XRHandJoint::Palm);
        CHECK(steps[1].joints[0].pose.position.y > steps[0].joints[0].pose.position.y);

        const auto before = workflow->Model().Snapshot().state.session.session;
        REQUIRE(workflow->Model().Import(before, asset.Value()).HasValue());
        Frame(*workflow);
        Apply(*workflow, XRSimulatorCommandKind::Replay);
        const auto origin = X(*workflow);
        for (std::size_t index = 0; index < steps.size(); ++index) {
            CAPTURE(index);
            Frame(*workflow);
            CHECK(workflow->Model().Snapshot().state.cursor == index + 1);
            REQUIRE(workflow->Preview().has_value());
            CHECK(X(*workflow) == origin);
        }
        Frame(*workflow);
        CHECK(workflow->Model().Snapshot().state.playback == XRSimulatorPlayback::Paused);
        CHECK_FALSE(workflow->Preview().has_value());
        CHECK(X(*workflow) == origin);
    }

    TEST_CASE("Shipped XR fault scenario replays wait, focus loss and terminal retirement on fresh owners", "[xr][simulator][workflow]") {
        Project project;
        auto workflow = Open(project.root);
        const auto asset = workflow->Artifacts()->ReadScenario("Scenarios/focus-and-session-loss.json");
        REQUIRE(asset.HasValue());
        const auto decoded = ParseXRSimulatorScenario(asset.Value());
        REQUIRE(decoded.HasValue());
        const auto regenerated =
            EncodeXRSimulatorScenario(FaultScenario(decoded.Value().Steps().front(), decoded.Value().BindingFingerprint()));
        REQUIRE(regenerated.HasValue());
        CHECK(regenerated.Value() == asset.Value());

        const auto before = workflow->Model().Snapshot().state.session.session;
        REQUIRE(workflow->Model().Import(before, asset.Value()).HasValue());
        Frame(*workflow);  // Publish the outgoing Input collection's neutral state before replay.
        Apply(*workflow, XRSimulatorCommandKind::Replay);
        const auto replay = workflow->Model().Snapshot().state.session.session;
        CHECK(replay != before);
        const auto stale = workflow->Model().Apply({before, XRSimulatorCommandKind::Reset, {}});
        CHECK(stale.HasError());
        const auto origin = X(*workflow);

        struct Expected final {
            XRSessionState state;
            float offset;
            bool preview;
        };

        const std::array timeline{
            Expected{XRSessionState::Focused, 0.25F, true},  Expected{XRSessionState::Focused, 0.25F, false},
            Expected{XRSessionState::Visible, 0.25F, false}, Expected{XRSessionState::Focused, 0.25F, false},
            Expected{XRSessionState::Focused, 0.75F, true},  Expected{XRSessionState::Lost, 0.75F, false},
        };
        std::uint64_t elapsed{};
        for (std::size_t index = 0; index < timeline.size(); ++index) {
            CAPTURE(index);
            Frame(*workflow);
            const auto snapshot = workflow->Model().Snapshot().state;
            const auto &expected = timeline[index];
            elapsed += decoded.Value().Steps()[index].deltaNanoseconds;
            CHECK(snapshot.cursor == index + 1);
            CHECK(snapshot.relativeNanoseconds == elapsed);
            CHECK(snapshot.session.state == expected.state);
            CHECK(X(*workflow) == Catch::Approx(origin + expected.offset));
            CHECK(workflow->Preview().has_value() == expected.preview);
        }
        CHECK(workflow->Model().Snapshot().state.playback == XRSimulatorPlayback::Failed);
        Apply(*workflow, XRSimulatorCommandKind::Reset);
        CHECK(workflow->Model().Snapshot().state.session.session != replay);
    }

    TEST_CASE("Simulator focus tracking loss and session failure clear consumed preview and permit explicit recovery",
              "[xr][simulator][workflow]") {
        Project project;
        auto workflow = Open(project.root);
        REQUIRE(workflow->Preview().has_value());
        auto view = workflow->Model().Snapshot();
        XRSimulatorStep event;
        event.executeFrame = false;
        event.shouldRender = false;
        event.deltaNanoseconds = 0;
        event.event = XRSessionEvent::FocusLost;
        REQUIRE(workflow->Model().Apply({view.state.session.session, XRSimulatorCommandKind::Controls, event}).HasValue());
        Frame(*workflow);
        REQUIRE_FALSE(workflow->Preview().has_value());
        event.event = XRSessionEvent::BecameFocused;
        REQUIRE(workflow->Model().Apply({view.state.session.session, XRSimulatorCommandKind::Controls, event}).HasValue());
        Frame(*workflow);
        Frame(*workflow);
        REQUIRE(workflow->Preview().has_value());
        auto controls = workflow->Model().Snapshot().controls;
        controls.sources[0].state = XRTrackedDeviceState::TrackingLost;
        controls.sources[0].pose.positionValid = false;
        controls.sources[0].pose.orientationValid = false;
        REQUIRE(workflow->Model().Apply({view.state.session.session, XRSimulatorCommandKind::Controls, controls}).HasValue());
        Frame(*workflow);
        REQUIRE_FALSE(workflow->Preview().has_value());
        event.event = XRSessionEvent::SessionLost;
        REQUIRE(workflow->Model().Apply({view.state.session.session, XRSimulatorCommandKind::Controls, event}).HasValue());
        Frame(*workflow);
        REQUIRE_FALSE(workflow->Preview().has_value());
        REQUIRE(workflow->Model().Snapshot().state.playback == XRSimulatorPlayback::Failed);
        Apply(*workflow, XRSimulatorCommandKind::Reset);
        REQUIRE(workflow->Model().Snapshot().state.session.session != view.state.session.session);
    }

    TEST_CASE("Simulator project preserves the prior Play state when a failed session refuses a transition",
              "[xr][simulator][workflow]") {
        Project project;
        auto workflow = Open(project.root);
        bool paused = false;
        SECTION("failed Pause must leave the project running") {}
        SECTION("failed Resume must leave the project paused") {
            paused = true;
            REQUIRE(workflow->Pause().HasValue());
            Frame(*workflow);
        }

        const auto session = workflow->Model().Snapshot().state.session.session;
        const auto loss = LifecycleEvent(XRSessionEvent::SessionLost);
        REQUIRE(workflow->Model().Apply({session, XRSimulatorCommandKind::Controls, loss}).HasValue());
        if (paused)
            REQUIRE(workflow->Step().HasValue());
        Frame(*workflow);
        REQUIRE(workflow->Model().Snapshot().state.playback == XRSimulatorPlayback::Failed);
        const auto rejected = paused ? workflow->Resume() : workflow->Pause();
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == XRErrors::OperationUnavailable.code.Value());

        Apply(*workflow, XRSimulatorCommandKind::Reset);
        CHECK(workflow->Model().Snapshot().state.playback == (paused ? XRSimulatorPlayback::Paused : XRSimulatorPlayback::Running));
        const auto initial = X(*workflow);
        Move(*workflow, 0.5F);
        if (paused) {
            Frame(*workflow);
            CHECK(X(*workflow) == Catch::Approx(initial));
            REQUIRE(workflow->Resume().HasValue());
        }
        Frame(*workflow);
        CHECK(X(*workflow) > initial);
    }

    TEST_CASE("Simulator project does not advance gameplay after a refused single step", "[xr][simulator][workflow]") {
        Project project;
        {
            std::ofstream script{project.root / "Assets/Scripts/SimulatorMovement.horo_script"};
            script << R"(return horo.behavior {
    type_id = "game.xr_simulator.movement",
    display_name = "Count fixed steps",
    category = "Simulator",
    schema_version = 1,
    fields = {},
    on_fixed_update = function(ctx, dt)
        local x, y, z = ctx.transform.position()
        ctx.transform.set_position(x + 1, y, z)
    end
})";
            script.close();
            REQUIRE_FALSE(script.fail());
        }
        auto workflow = Open(project.root);
        REQUIRE(workflow->Pause().HasValue());
        Frame(*workflow);
        const auto initial = X(*workflow);
        const auto session = workflow->Model().Snapshot().state.session.session;
        const auto loss = LifecycleEvent(XRSessionEvent::SessionLost);
        REQUIRE(workflow->Model().Apply({session, XRSimulatorCommandKind::Controls, loss}).HasValue());
        REQUIRE(workflow->Step().HasValue());
        Frame(*workflow);
        REQUIRE(X(*workflow) == Catch::Approx(initial + 1.0F));
        REQUIRE(workflow->Model().Snapshot().state.playback == XRSimulatorPlayback::Failed);

        const auto rejected = workflow->Step();
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == XRErrors::OperationUnavailable.code.Value());
        Frame(*workflow);
        CHECK(X(*workflow) == Catch::Approx(initial + 1.0F));

        Apply(*workflow, XRSimulatorCommandKind::Reset);
        Frame(*workflow);
        REQUIRE(workflow->Step().HasValue());
        Frame(*workflow);
        CHECK(X(*workflow) == Catch::Approx(initial + 2.0F));
    }

    TEST_CASE("Simulator project refuses illegal live transitions before consuming or recording them",
              "[xr][simulator][workflow][events]") {
        const bool pendingVisible = GENERATE(false, true);
        CAPTURE(pendingVisible);
        Project project;
        auto workflow = Open(project.root);
        ArmRunningCapture(*workflow);
        const auto before = workflow->Model().Snapshot();
        const auto visible = LifecycleEvent(XRSessionEvent::BecameVisible);
        auto invalid = LifecycleEvent(XRSessionEvent::BecameFocused);
        if (pendingVisible) {
            REQUIRE(StageControls(*workflow, visible).HasValue());
            invalid = before.controls;
            invalid.event = XRSessionEvent::Started;
        }
        const auto refused = StageControls(*workflow, invalid);
        REQUIRE(refused.HasError());
        CHECK(refused.ErrorValue().code.Value() == XRSessionErrors::TransitionInvalid.code.Value());
        const auto unchanged = workflow->Model().Snapshot().state;
        CHECK(unchanged.session.session == before.state.session.session);
        CHECK(unchanged.session.state == XRSessionState::Running);
        CHECK(unchanged.playback == XRSimulatorPlayback::Running);
        CHECK(unchanged.cursor == before.state.cursor);
        CHECK(unchanged.capture.state == XRSimulatorCaptureState::Capturing);
        CHECK(unchanged.capture.steps == before.state.capture.steps);

        if (!pendingVisible)
            REQUIRE(StageControls(*workflow, visible).HasValue());
        Frame(*workflow);
        CHECK(workflow->Model().Snapshot().state.session.state == XRSessionState::Visible);
        REQUIRE(StageControls(*workflow, LifecycleEvent(XRSessionEvent::BecameFocused)).HasValue());
        Frame(*workflow);
        Frame(*workflow);
        const auto progressed = workflow->Model().Snapshot().state;
        CHECK(progressed.session.session == before.state.session.session);
        CHECK(progressed.session.state == XRSessionState::Focused);
        CHECK(progressed.cursor == before.state.cursor + 3);
        CHECK(progressed.capture.state == XRSimulatorCaptureState::Capturing);
        CHECK(progressed.capture.steps == before.state.capture.steps + 3);
        REQUIRE(workflow->Preview().has_value());
    }

    TEST_CASE("Simulator project keeps a staged frame when a new event would make it illegal", "[xr][simulator][workflow][events]") {
        Project project;
        auto workflow = Open(project.root);
        ArmRunningCapture(*workflow);
        const auto before = workflow->Model().Snapshot();
        auto frame = before.controls;
        frame.event = XRSessionEvent::Started;
        REQUIRE(StageControls(*workflow, frame).HasValue());
        const auto refused = StageControls(*workflow, LifecycleEvent(XRSessionEvent::BecameVisible));
        REQUIRE(refused.HasError());
        CHECK(refused.ErrorValue().code.Value() == XRSessionErrors::TransitionInvalid.code.Value());
        Frame(*workflow);
        const auto consumed = workflow->Model().Snapshot().state;
        CHECK(consumed.session.state == XRSessionState::Running);
        CHECK(consumed.cursor == before.state.cursor + 1);
        Apply(*workflow, XRSimulatorCommandKind::StopCapture);
        const auto exported = workflow->Model().Export(consumed.session.session);
        REQUIRE(exported.HasValue());
        const auto recorded = ParseXRSimulatorScenario(exported.Value());
        REQUIRE(recorded.HasValue());
        REQUIRE(recorded.Value().Steps().size() == before.state.capture.steps + 1);
        CHECK(recorded.Value().Steps().back().event == XRSessionEvent::Started);
        CHECK(recorded.Value().Steps().back().executeFrame);
    }

    TEST_CASE("Simulator project still consumes and records explicit terminal loss before a staged frame",
              "[xr][simulator][workflow][events]") {
        Project project;
        auto workflow = Open(project.root);
        ArmRunningCapture(*workflow);
        const auto before = workflow->Model().Snapshot();
        auto frame = before.controls;
        frame.event = XRSessionEvent::BecameVisible;
        REQUIRE(StageControls(*workflow, frame).HasValue());
        REQUIRE(StageControls(*workflow, LifecycleEvent(XRSessionEvent::SessionLost)).HasValue());
        Frame(*workflow);
        const auto terminal = workflow->Model().Snapshot().state;
        CHECK(terminal.playback == XRSimulatorPlayback::Failed);
        CHECK(terminal.session.state == XRSessionState::Lost);
        CHECK(terminal.cursor == before.state.cursor + 1);
        CHECK(terminal.capture.state == XRSimulatorCaptureState::Partial);
        const auto exported = workflow->Model().Export(terminal.session.session);
        REQUIRE(exported.HasValue());
        const auto recorded = ParseXRSimulatorScenario(exported.Value());
        REQUIRE(recorded.HasValue());
        REQUIRE(recorded.Value().Steps().size() == before.state.capture.steps + 1);
        CHECK(recorded.Value().Steps().back().event == XRSessionEvent::SessionLost);
    }

    TEST_CASE("Simulator project rejects live edits while replay owns the stream", "[xr][simulator][workflow]") {
        enum class Replay {
            Running,
            Paused,
            Exhausted
        };
        const auto mode = GENERATE(Replay::Running, Replay::Paused, Replay::Exhausted);
        Project project;
        auto workflow = Open(project.root);
        const auto asset = workflow->Artifacts()->ReadScenario("Scenarios/recorded-movement.json");
        REQUIRE(asset.HasValue());
        const auto scenario = ParseXRSimulatorScenario(asset.Value());
        REQUIRE(scenario.HasValue());
        REQUIRE(workflow->Model().Import(workflow->Model().Snapshot().state.session.session, asset.Value()).HasValue());
        Frame(*workflow);
        Apply(*workflow, XRSimulatorCommandKind::Replay);
        Frame(*workflow);
        if (mode == Replay::Paused)
            REQUIRE(workflow->Pause().HasValue());
        if (mode == Replay::Exhausted)
            for (std::size_t step = 0; step < scenario.Value().Steps().size(); ++step)
                Frame(*workflow);

        const auto before = workflow->Model().Snapshot();
        REQUIRE(before.state.playback == (mode == Replay::Running ? XRSimulatorPlayback::Replaying : XRSimulatorPlayback::Paused));
        auto edited = before.controls;
        edited.sources.front().pose.position.x += 1.0F;
        for (const auto &controls : {edited, LifecycleEvent(XRSessionEvent::SessionLost)}) {
            const auto refused = workflow->Model().Apply({before.state.session.session, XRSimulatorCommandKind::Controls, controls});
            CHECK(refused.HasError());
            if (refused.HasError())
                CHECK(refused.ErrorValue().code.Value() == XRErrors::OperationIncompatible.code.Value());
        }
        const auto retained = workflow->Model().Snapshot();
        CHECK(retained.state.session.session == before.state.session.session);
        CHECK(retained.state.cursor == before.state.cursor);
        CHECK(retained.state.relativeNanoseconds == before.state.relativeNanoseconds);
        CHECK(retained.controls.sources.front().pose.position == before.controls.sources.front().pose.position);

        Apply(*workflow, XRSimulatorCommandKind::Reset);
        const auto live = workflow->Model().Snapshot();
        REQUIRE(live.state.session.session != before.state.session.session);
        auto controls = live.controls;
        controls.sources.front().pose.position.x += 1.0F;
        REQUIRE(workflow->Model().Apply({live.state.session.session, XRSimulatorCommandKind::Controls, controls}).HasValue());
        CHECK(workflow->Model().Snapshot().controls.sources.front().pose.position == controls.sources.front().pose.position);
    }

    TEST_CASE("Simulator weak model and project artifact capability revoke on actual parent retirement", "[xr][simulator][workflow]") {
        Project project;
        auto workflow = Open(project.root);
        auto model = workflow->Model();
        const auto view = model.Snapshot();
        auto artifacts = workflow->Artifacts();
        workflow.reset();
        REQUIRE_FALSE(model.Snapshot().available);
        REQUIRE(model.Apply({view.state.session.session, XRSimulatorCommandKind::Reset, {}}).HasError());
        REQUIRE(artifacts->ReadScenario("Scenarios/recorded-movement.json").HasError());
    }
}  // namespace
