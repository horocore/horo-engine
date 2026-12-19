#include "EditorSimulatorSceneSource.h"
#include "EditorXrSceneGeometry.h"
#include "Horo/Runtime/RuntimeHost.h"
#include "Horo/Scene/SceneSource.h"
#include "SimulatorPlayHost.h"
#include "support/AllocationProbe.h"

#include <catch2/catch_test_macros.hpp>

namespace {
    using namespace Horo;
    using namespace Horo::XR;
    using namespace Horo::Editor;
    using namespace Horo::Application::Internal;

    template <class T> void Require(const Result<T> &result) {
        INFO((result.HasError() ? result.ErrorValue().domain.Value() : "success"));
        INFO((result.HasError() ? result.ErrorValue().code.Value() : "success"));
        INFO((result.HasError() ? result.ErrorValue().message : "success"));
        REQUIRE(result.HasValue());
    }

    class HostClock final : public Clock {
    public:
        Duration elapsed;

        Duration MonotonicNow() const override {
            return elapsed;
        }
    };

    class InputAndScene final : public Runtime::RuntimeLifecycleParticipant {
    public:
        SimulatorPlayHost &simulator;
        const Input::WindowInputState &window;
        Input::RawInputCollector raw;
        Runtime::RuntimeSceneService scenes;

        InputAndScene(SimulatorPlayHost &value, const Input::WindowInputState &state) : simulator(value), window(state) {}

        Result<void> Startup(const CancellationToken &cancellation) override {
            return scenes.Startup(cancellation);
        }

        Result<void> OnPhase(Runtime::RuntimePhase phase, const Runtime::FrameContext &context) override {
            if (phase == Runtime::RuntimePhase::BeginFrame) {
                raw.BeginFrame(context.frameNumber);
                raw.SetWindowState(window);
            }
            if (phase == Runtime::RuntimePhase::BuildInputSnapshot) {
                if (auto built = simulator.BuildInputSnapshot(context, raw.Commit()); built.HasError())
                    return built;
            }
            return scenes.OnPhase(phase, context);
        }

        Result<void> OnFixedUpdate(const Runtime::FixedStepContext &context) override {
            return scenes.OnFixedUpdate(context);
        }

        void Shutdown() noexcept override {
            scenes.Shutdown();
            simulator.RevokeInput();
        }
    };

    struct Fixture final {
        HostClock clock;
        Input::WindowInputState window;
        Input::InputRouter router;
        Input::InputContextToken context;
        std::unique_ptr<EditorSimulatorSceneSource> source;
        std::shared_ptr<SimulatorPlayHost> simulator;
        std::unique_ptr<XRSimulatorModel> model;
        Runtime::RuntimeSceneService *scenes{};
        std::unique_ptr<Runtime::RuntimeHost> host;

        explicit Fixture(const float rootX = 0, const std::optional<Input::PlayerId> player = std::nullopt,
                         const bool pointingTarget = false) {
            SceneSource::SceneSourceDocument authored;
            authored.objects.push_back({.id = {1}, .name = "Tracking origin", .localTransform = {.translation = {rootX, 0, 0}}});
            if (pointingTarget)
                authored.objects.push_back({.id = {2},
                                            .name = "Aim target",
                                            .localTransform = {.translation = {rootX, 0, 0}},
                                            .primitiveMesh = Runtime::PrimitiveMeshDescriptor{}});
            auto document = EditorSimulatorSceneSource::Create(std::move(authored), {1});
            Require(document);
            source = std::move(document).Value();
            context = router.PushContext(Input::InputContextId{"editor.workspace"}, Input::InputContextKind::EditorWorkspace);
            Require(router.SetActionMap({Input::ActionDescriptor{Input::ActionId{"gameplay.move"}, Input::ActionValueType::Axis2D,
                                                                 Input::InputContextId{"editor.workspace"}}}));
            auto created = Runtime::RuntimeHost::Create(clock);
            Require(created);
            host = std::move(created).Value();
            auto play = SimulatorPlayHost::Create({router, host->DispatchSource(), Runtime::FrameSchedulerConfig{}.fixedStep, {1}});
            Require(play);
            simulator = std::move(play).Value();
            model = std::make_unique<XRSimulatorModel>(simulator);
            auto port = player ? router.ActionCollectionForPlayer(context, *player) : router.ActionCollection(context);
            Require(port);
            Require(simulator->AttachInput(port.Value(), source->Port()));
            auto participant = std::make_unique<InputAndScene>(*simulator, window);
            scenes = &participant->scenes;
            Require(participant->scenes.AddActivationParticipant(simulator->MakeSceneParticipant()));
            Require(participant->scenes.QueuePreparation(source->Definition()));
            Require(host->AddParticipant(std::move(participant)));
            Require(host->Startup());
            Frame();
            Require(simulator->SetPlayState(EditorPlayState::Playing));
            Frame();
            REQUIRE(model->Snapshot().available);
            REQUIRE(simulator->Preview().has_value());
        }

        ~Fixture() {
            host->Shutdown();
            simulator->ReleaseInputOwner();
        }

        void Frame() {
            clock.elapsed += Runtime::FrameSchedulerConfig{}.fixedStep;
            Require(host->RunFrame());
        }
    };

    TEST_CASE("Desktop simulator binds only an explicit origin and releases it on detach", "[xr][simulator][lifecycle]") {
        Fixture fixture;
        auto created = SimulatorPlayHost::Create({fixture.router, fixture.host->DispatchSource(),
                                                  Runtime::FrameSchedulerConfig{}.fixedStep, {}, true});
        Require(created);
        auto &host = *created.Value();
        auto port = fixture.router.ActionCollection(fixture.context);
        Require(port);
        CHECK(host.QuerySimulator().binding == XRSimulatorBinding::Unbound);
        CHECK(host.AttachInput(port.Value(), fixture.source->Port()).HasError());
        CHECK(host.BindTrackingRoot({}).HasError());
        Require(host.BindTrackingRoot({1}));
        Require(host.AttachInput(port.Value(), fixture.source->Port()));
        CHECK(host.QuerySimulator().binding == XRSimulatorBinding::Bound);
        CHECK(host.BindTrackingRoot({2}).HasError());
        Require(host.DetachInput());
        CHECK(host.QuerySimulator().binding == XRSimulatorBinding::Unbound);
        CHECK(host.AttachInput(port.Value(), fixture.source->Port()).HasError());
        CHECK(fixture.simulator->BindTrackingRoot({1}).HasError());
    }

    TEST_CASE("Shared simulator readqueries revoke when the genuine document source owner retires", "[xr][simulator][lifecycle]") {
        Fixture fixture;
        const auto before = fixture.model->Snapshot();
        fixture.source.reset();
        REQUIRE_FALSE(fixture.simulator->Preview().has_value());
        REQUIRE_FALSE(fixture.model->Snapshot().available);
        REQUIRE(fixture.model->Apply({before.state.session.session, XRSimulatorCommandKind::Reset, {}}).HasError());
    }

    TEST_CASE("Shared simulator inspects Scene geometry only from the current committed Aim", "[xr][simulator][lifecycle][pointing]") {
        constexpr auto left = XRTrackedDeviceRole::LeftController;
        Fixture fixture{5.0F, std::nullopt, true};
        const auto initial = fixture.model->Snapshot();
        const auto session = initial.state.session.session;
        CHECK_FALSE(fixture.simulator->ReadSimulatorAim(left));

        auto controls = initial.controls;
        controls.sources[3] = controls.sources[2];
        controls.sources[2] = {XRTrackedDeviceRole::LeftController,
                               XRTrackedPoseKind::Aim,
                               XRTrackedDeviceState::Tracked,
                               {.position = {0, 0, 3}}};
        controls.sourceCount = 4;
        Require(fixture.model->Apply({session, XRSimulatorCommandKind::Controls, controls}));
        CHECK_FALSE(fixture.simulator->ReadSimulatorAim(left));
        fixture.Frame();

        const auto aim = fixture.simulator->ReadSimulatorAim(left);
        REQUIRE(aim);
        CHECK(aim->cutoff.session == session);
        CHECK(aim->inputFrame == fixture.router.Snapshot().frame);
        std::array<Runtime::SceneObjectId, 2> hits{};
        const auto inspected = fixture.simulator->QuerySimulatorAim(*aim, hits);
        Require(inspected);
        REQUIRE(inspected.Value() == 1);
        CHECK(hits.front().value == 2);
        const auto count = fixture.simulator->QuerySimulatorAim(*aim, {});
        Require(count);
        CHECK(count.Value() == 1);

        fixture.Frame();
        const auto next = fixture.simulator->ReadSimulatorAim(left);
        REQUIRE(next);
        CHECK(next->SharesSource(*aim));
        const auto previous = hits;
        CHECK(fixture.simulator->QuerySimulatorAim(*aim, hits).HasError());
        CHECK(hits == previous);

        controls.sources[2].state = XRTrackedDeviceState::TrackingLost;
        controls.sources[2].pose.positionValid = false;
        controls.sources[2].pose.orientationValid = false;
        Require(fixture.model->Apply({session, XRSimulatorCommandKind::Controls, controls}));
        fixture.Frame();
        CHECK_FALSE(fixture.simulator->ReadSimulatorAim(left));
        CHECK(fixture.simulator->QuerySimulatorAim(*aim, hits).HasError());

        Require(fixture.model->Apply({session, XRSimulatorCommandKind::Reset, {}}));
        fixture.Frame();
        CHECK(fixture.model->Snapshot().state.session.session != session);
        CHECK_FALSE(fixture.simulator->ReadSimulatorAim(left));
    }

    TEST_CASE("Simulator Aim stays bound to the exact live Scene topology", "[xr][simulator][lifecycle][pointing]") {
        constexpr auto left = XRTrackedDeviceRole::LeftController;
        Fixture fixture{5.0F, std::nullopt, true};
        const auto initial = fixture.model->Snapshot();
        auto controls = initial.controls;
        controls.sources[3] = controls.sources[2];
        controls.sources[2] = {left, XRTrackedPoseKind::Aim, XRTrackedDeviceState::Tracked, {.position = {0, 0, 3}}};
        controls.sourceCount = 4;
        Require(fixture.model->Apply({initial.state.session.session, XRSimulatorCommandKind::Controls, controls}));
        fixture.Frame();

        const auto aim = fixture.simulator->ReadSimulatorAim(left);
        REQUIRE(aim);
        std::array<Runtime::SceneObjectId, 1> hits{};
        Require(fixture.simulator->QuerySimulatorAim(*aim, hits));
        REQUIRE(hits.front().value == 2);
        SECTION("a different owner cannot rebind the same numeric Scene and entity IDs") {
            auto other = Runtime::RuntimeScene::Create(fixture.source->Definition(), aim->scene);
            Require(other);
            CHECK(fixture.simulator->UpdateScene(other.Value()->View()).HasError());
            CHECK(fixture.simulator->ReadSimulatorAim(left) == aim);
            Require(fixture.simulator->QuerySimulatorAim(*aim, hits));
        }
        SECTION("destroyed targets are unavailable even before the next geometry update") {
            const auto view = fixture.scenes->ActiveScene();
            REQUIRE(view);
            const auto target = view->Find(hits.front());
            REQUIRE(target);
            Runtime::SceneCommandBuffer removal;
            removal.Destroy(*target);
            Require(fixture.scenes->QueueStructuralCommands(std::move(removal)));
            fixture.Frame();
            REQUIRE_FALSE(view->IsCurrent());
            CHECK_FALSE(fixture.simulator->ReadSimulatorAim(left));
            hits.front() = {99};
            CHECK(fixture.simulator->QuerySimulatorAim(*aim, hits).HasError());
            CHECK(hits.front().value == 99);
        }
    }

    TEST_CASE("Shared simulator retires both Aim reviews across input gaps", "[xr][simulator][lifecycle][pointing][aim-gap]") {
        using enum XRTrackedDeviceRole;
        Fixture fixture{5.0F, std::nullopt, true};
        const auto initial = fixture.model->Snapshot();
        const auto session = initial.state.session.session;
        auto controls = initial.controls;
        REQUIRE(controls.sourceCount == 3);
        controls.sources[3] = controls.sources[2];
        controls.sources[2] = {LeftController, XRTrackedPoseKind::Aim, XRTrackedDeviceState::Tracked, {.position = {0, 0, 3}}};
        controls.sources[4] = {RightController, XRTrackedPoseKind::Aim, XRTrackedDeviceState::Tracked, {.position = {0, 0, 3}}};
        controls.sourceCount = 5;
        Require(fixture.model->Apply({session, XRSimulatorCommandKind::Controls, controls}));
        fixture.Frame();

        const std::array reviewed{fixture.simulator->ReadSimulatorAim(LeftController),
                                  fixture.simulator->ReadSimulatorAim(RightController)};
        for (const auto &prior : reviewed) {
            REQUIRE(prior);
            std::array<Runtime::SceneObjectId, 1> hits{};
            const auto result = fixture.simulator->QuerySimulatorAim(*prior, hits);
            Require(result);
            REQUIRE(result.Value() == 1);
            CHECK(hits.front().value == 2);
        }

        const auto cursorBeforePause = fixture.model->Snapshot().state.cursor;
        Require(fixture.simulator->SetPlayState(EditorPlayState::Paused));
        fixture.Frame();
        CHECK(fixture.model->Snapshot().state.cursor == cursorBeforePause);
        CHECK_FALSE(fixture.simulator->ReadSimulatorAim(LeftController));
        Require(fixture.simulator->SetPlayState(EditorPlayState::Playing));
        fixture.Frame();
        for (const auto &prior : reviewed) {
            const auto resumed = fixture.simulator->ReadSimulatorAim(prior->role);
            REQUIRE(resumed);
            CHECK(resumed->SharesSource(*prior));
        }

        SECTION("window focus loss retires both reviews even when the Agent dock misses the gap") {
            SECTION("the simulator keeps tracking") {}
            SECTION("the simulator is paused") {
                Require(fixture.simulator->SetPlayState(EditorPlayState::Paused));
            }
            fixture.window.focused = false;
            fixture.Frame();
            const auto gapFrame = fixture.router.Snapshot().frame;
            CHECK(fixture.model->Snapshot().state.session.admitsActions);
            fixture.window.focused = true;
            Require(fixture.simulator->SetPlayState(EditorPlayState::Playing));
            fixture.Frame();
            for (const auto &prior : reviewed) {
                const auto recovered = fixture.simulator->ReadSimulatorAim(prior->role);
                REQUIRE(recovered);
                CHECK(recovered->device == prior->device);
                CHECK(recovered->lastUnfocusedInputFrame == gapFrame);
                CHECK_FALSE(recovered->SharesSource(*prior));
                std::array<Runtime::SceneObjectId, 1> hits{};
                Require(fixture.simulator->QuerySimulatorAim(*recovered, hits));
                CHECK(hits.front().value == 2);
            }
        }
        SECTION("a modal takes workspace input while the window and simulator stay focused") {
            SECTION("the simulator keeps tracking") {}
            SECTION("the simulator is paused") {
                Require(fixture.simulator->SetPlayState(EditorPlayState::Paused));
            }
            {
                const auto modal = fixture.router.PushContext(Input::InputContextId{"modal"}, Input::InputContextKind::ModalRoot);
                fixture.Frame();
                CHECK(fixture.router.Snapshot().window.focused);
                CHECK(fixture.model->Snapshot().state.session.admitsActions);
                CHECK_FALSE(fixture.simulator->ReadSimulatorAim(LeftController));
                CHECK_FALSE(fixture.simulator->ReadSimulatorAim(RightController));
            }
            const auto gapFrame = fixture.router.Snapshot().frame;
            Require(fixture.simulator->SetPlayState(EditorPlayState::Playing));
            fixture.Frame();
            for (const auto &prior : reviewed) {
                const auto resumed = fixture.simulator->ReadSimulatorAim(prior->role);
                REQUIRE(resumed);
                CHECK(resumed->lastUnfocusedInputFrame == gapFrame);
                CHECK_FALSE(resumed->SharesSource(*prior));
            }
        }
        SECTION("a focused Wait gap invalidates both tracked sources") {
            auto missed = controls;
            missed.shouldRender = false;
            missed.failure = XRFakeFailure::Wait;
            Require(fixture.model->Apply({session, XRSimulatorCommandKind::Controls, missed}));
            fixture.Frame();
            const auto gapFrame = fixture.router.Snapshot().frame;
            CHECK(fixture.model->Snapshot().state.session.admitsActions);
            CHECK(fixture.model->Snapshot().state.cursor == cursorBeforePause + 2);

            Require(fixture.model->Apply({session, XRSimulatorCommandKind::Controls, controls}));
            fixture.Frame();
            for (const auto &prior : reviewed) {
                const auto recovered = fixture.simulator->ReadSimulatorAim(prior->role);
                REQUIRE(recovered);
                CHECK(recovered->device == prior->device);
                CHECK(recovered->inputFrame > gapFrame);
                CHECK(recovered->lastUnavailableAimInputFrame == gapFrame);
                CHECK_FALSE(recovered->SharesSource(*prior));
            }
        }
    }

    TEST_CASE("Shared simulator inspects Scene geometry from a right-only committed Aim", "[xr][simulator][lifecycle][pointing]") {
        using enum XRTrackedDeviceRole;
        Fixture fixture{5.0F, std::nullopt, true};
        const auto initial = fixture.model->Snapshot();
        const auto session = initial.state.session.session;
        auto controls = initial.controls;
        REQUIRE(controls.sourceCount == 3);
        controls.sources[controls.sourceCount++] = {XRTrackedDeviceRole::RightController,
                                                    XRTrackedPoseKind::Aim,
                                                    XRTrackedDeviceState::Tracked,
                                                    {.position = {0, 0, 3}}};
        Require(fixture.model->Apply({session, XRSimulatorCommandKind::Controls, controls}));
        CHECK_FALSE(fixture.simulator->ReadSimulatorAim(RightController));
        fixture.Frame();

        CHECK_FALSE(fixture.simulator->ReadSimulatorAim(LeftController));
        CHECK_FALSE(fixture.simulator->ReadSimulatorAim(Head));
        const auto aim = fixture.simulator->ReadSimulatorAim(RightController);
        REQUIRE(aim);
        CHECK(aim->role == RightController);
        CHECK(aim->cutoff.session == session);
        CHECK(aim->inputFrame == fixture.router.Snapshot().frame);
        std::array<Runtime::SceneObjectId, 2> hits{};
        const auto result = fixture.simulator->QuerySimulatorAim(*aim, hits);
        Require(result);
        REQUIRE(result.Value() == 1);
        CHECK(hits.front().value == 2);

        controls.sources[4] = controls.sources[3];
        controls.sources[3] = controls.sources[2];
        controls.sources[2] = {LeftController, XRTrackedPoseKind::Aim, XRTrackedDeviceState::Tracked, {.position = {2, 0, 3}}};
        controls.sourceCount = 5;
        Require(fixture.model->Apply({session, XRSimulatorCommandKind::Controls, controls}));
        fixture.Frame();
        const auto right = fixture.simulator->ReadSimulatorAim(RightController);
        const auto left = fixture.simulator->ReadSimulatorAim(LeftController);
        REQUIRE(right);
        REQUIRE(left);
        CHECK(right->SharesSource(*aim));
        CHECK_FALSE(left->SharesSource(*right));
        CHECK(left->device != right->device);
        const auto leftHits = fixture.simulator->QuerySimulatorAim(*left, hits);
        Require(leftHits);
        CHECK(leftHits.Value() == 0);
        const auto rightHits = fixture.simulator->QuerySimulatorAim(*right, hits);
        Require(rightHits);
        REQUIRE(rightHits.Value() == 1);
        CHECK(hits.front().value == 2);

        auto wrongRole = *right;
        wrongRole.role = LeftController;
        const auto previous = hits;
        CHECK(fixture.simulator->QuerySimulatorAim(wrongRole, hits).HasError());
        CHECK(hits == previous);

        REQUIRE(controls.sources[3].role == RightController);
        REQUIRE(controls.sources[3].kind == XRTrackedPoseKind::Grip);
        REQUIRE(controls.sources[3].state == XRTrackedDeviceState::Tracked);
        const auto trackedRightAim = controls.sources[4];
        controls.sources[4].state = XRTrackedDeviceState::TrackingLost;
        controls.sources[4].pose.positionValid = false;
        controls.sources[4].pose.orientationValid = false;
        Require(fixture.model->Apply({session, XRSimulatorCommandKind::Controls, controls}));
        fixture.Frame();
        CHECK(fixture.model->Snapshot().state.session.admitsActions);
        CHECK(fixture.simulator->ReadSimulatorAim(LeftController));
        CHECK_FALSE(fixture.simulator->ReadSimulatorAim(RightController));
        CHECK(fixture.simulator->QuerySimulatorAim(*right, hits).HasError());
        CHECK(hits == previous);

        controls.sources[4] = trackedRightAim;
        Require(fixture.model->Apply({session, XRSimulatorCommandKind::Controls, controls}));
        fixture.Frame();
        const auto recovered = fixture.simulator->ReadSimulatorAim(RightController);
        const auto uninterrupted = fixture.simulator->ReadSimulatorAim(LeftController);
        REQUIRE(recovered);
        REQUIRE(uninterrupted);
        CHECK(recovered->device == right->device);
        CHECK(recovered->cutoff.session == right->cutoff.session);
        CHECK(recovered->scene == right->scene);
        CHECK_FALSE(recovered->SharesSource(*right));
        CHECK(uninterrupted->SharesSource(*left));
        CHECK(fixture.simulator->QuerySimulatorAim(*right, hits).HasError());
        CHECK(hits == previous);
        const auto freshLeft = fixture.simulator->QuerySimulatorAim(*uninterrupted, hits);
        Require(freshLeft);
        CHECK(freshLeft.Value() == 0);
        const auto freshRight = fixture.simulator->QuerySimulatorAim(*recovered, hits);
        Require(freshRight);
        CHECK(freshRight.Value() == 1);
        CHECK(hits.front().value == 2);
    }

    TEST_CASE("Shared simulator rebinds assigned input after a live map change without replacing the session",
              "[xr][simulator][lifecycle]") {
        constexpr Input::PlayerId player = 7;
        Fixture fixture{0, player};
        const auto published = fixture.model->Snapshot();
        const auto session = published.state.session.session;
        auto controls = published.controls;
        controls.actionCount = 1;
        controls.actions[0] = {0, XRTrackedDeviceRole::LeftController, XRTrackedActionKind::Vector2, true, 0.5F, -0.25F};
        Require(fixture.model->Apply({session, XRSimulatorCommandKind::Controls, controls}));
        const Input::ActionId move{"gameplay.move"};
        fixture.Frame();
        CHECK(fixture.router.ReadAction(fixture.context, move, player).x == 0.5F);
        CHECK_FALSE(fixture.router.ReadAction(fixture.context, move, Input::PlayerId{2}).down);

        const auto current = fixture.router.Actions();
        const std::vector<Input::ActionDescriptor> actions(current.begin(), current.end());
        Require(fixture.router.SetActionMap(actions));
        fixture.Frame();
        CHECK_FALSE(fixture.router.ReadAction(fixture.context, move, player).down);
        fixture.Frame();
        CHECK(fixture.router.ReadAction(fixture.context, move, player).x == 0.5F);
        CHECK(fixture.model->Snapshot().state.session.session == session);
    }

    struct QueryObservation final {
        XRSimulatorModel &model;
        SimulatorPlayHost &simulator;
        std::size_t calls{};
        bool unavailable{true};

        static void Observe(std::size_t, void *context) noexcept {
            auto &self = *static_cast<QueryObservation *>(context);
            ++self.calls;
            self.unavailable &= !self.model.Snapshot().available;
            self.unavailable &= !self.simulator.Preview().has_value();
        }
    };

    TEST_CASE("Shared simulator busy readqueries never expose partially prepared replacement", "[xr][simulator][lifecycle]") {
        Fixture fixture;
        const auto before = fixture.model->Snapshot();
        QueryObservation observation{*fixture.model, *fixture.simulator};
        const XRSimulatorCommand command{before.state.session.session, XRSimulatorCommandKind::Reset, {}};
        auto reset = Result<void>::Success();
        {
            Tests::AllocationProbe::ScopedObserver observer{QueryObservation::Observe, &observation};
            reset = fixture.model->Apply(command);
        }
        Require(reset);
        REQUIRE(observation.calls > 0);
        REQUIRE(observation.unavailable);
        const auto after = fixture.model->Snapshot();
        REQUIRE(after.available);
        REQUIRE(after.state.session.session != before.state.session.session);
    }

    TEST_CASE("Shared simulator rejects nonfinite World preview from finite admitted local values", "[xr][simulator][lifecycle]") {
        Fixture fixture{3.0e38F};
        const auto before = fixture.model->Snapshot();
        auto controls = before.controls;
        for (std::size_t index = 0; index < controls.viewCount; ++index)
            controls.views[index].position.x = 3.0e38F;
        Require(ValidateXRSimulatorStep(controls));
        Require(fixture.model->Apply({before.state.session.session, XRSimulatorCommandKind::Controls, controls}));
        fixture.Frame();
        REQUIRE_FALSE(fixture.simulator->Preview().has_value());
        REQUIRE(fixture.model->Snapshot().available);
    }

    TEST_CASE("Rejected simulator candidate cannot neutralize the prior active session preview", "[xr][simulator][lifecycle]") {
        Fixture fixture;
        auto current = fixture.model->Snapshot();
        Require(fixture.model->Apply({current.state.session.session, XRSimulatorCommandKind::ArmCapture, {}}));
        fixture.Frame();
        Require(fixture.model->Apply({current.state.session.session, XRSimulatorCommandKind::StopCapture, {}}));
        const auto captured = fixture.model->Export(current.state.session.session);
        Require(captured);
        const auto parsed = ParseXRSimulatorScenario(captured.Value());
        Require(parsed);
        auto fingerprint = parsed.Value().BindingFingerprint();
        fingerprint.front() ^= std::byte{1};
        const auto incompatible = XRSimulatorScenario::Create({.steps = parsed.Value().Steps(), .bindings = fingerprint});
        Require(incompatible);
        const auto bytes = EncodeXRSimulatorScenario(incompatible.Value());
        Require(bytes);
        current = fixture.model->Snapshot();
        const auto preview = fixture.simulator->Preview();
        REQUIRE(preview.has_value());
        const auto rejected = fixture.model->Import(current.state.session.session, bytes.Value());
        REQUIRE(rejected.HasError());
        REQUIRE(ErrorChainContains(rejected.ErrorValue(), XRErrors::OperationIncompatible.domain, XRErrors::OperationIncompatible.code));
        REQUIRE(fixture.model->Snapshot().state.session.session == current.state.session.session);
        REQUIRE(fixture.simulator->Preview().has_value());
        REQUIRE(fixture.simulator->Preview()->position == preview->position);
        fixture.Frame();
        REQUIRE(fixture.model->Snapshot().available);
    }
}  // namespace
