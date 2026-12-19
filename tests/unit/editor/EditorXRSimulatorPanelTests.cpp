#include "../../helpers/editor_ui/HeadlessEditorGuiFixture.h"
#include "editor/xr/EditorXRSimulatorPanelView.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <filesystem>
#include <imgui_internal.h>
#include <memory>
#include <string>
#include <vector>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;

    constexpr GuiLocalizationScope textScope{"workspace.xr_simulator"};

    /** @brief Provides copied simulator state and records fenced control requests. */
    class RecordingSimulator final : public IXRSimulatorControl {
    public:
        XRSimulatorView snapshot;
        std::vector<XRSimulatorCommand> commands;
        bool reject{};

        XRSimulatorView QuerySimulator() const noexcept override {
            return snapshot;
        }

        Result<void> ApplySimulator(const XRSimulatorCommand &command) override {
            commands.push_back(command);
            return reject ? Result<void>::Failure(Rejection()) : Result<void>::Success();
        }

        Result<void> LoadSimulator(const XR::XRSessionId &, const XR::XRSimulatorScenario &) override {
            return Result<void>::Failure(Rejection());
        }

        Result<XR::XRSimulatorScenario> CaptureSimulator(const XR::XRSessionId &) const override {
            return Result<XR::XRSimulatorScenario>::Failure(Rejection());
        }

    private:
        /** @brief Rejects a command with typed evidence and intentionally empty display text. */
        static Error Rejection() {
            auto error = MakeError(XR::XRSimulatorErrors::CaptureUnavailable);
            error.message.clear();
            return error;
        }
    };

    /** @brief Routes a localized control through a real offscreen ImGui frame. */
    struct SimulatorPanelFixture final {
        Tests::EditorGuiContextFixture gui{{640, 760}};
        XRSimulatorPanelView view{textScope};
        bool hasSelection{};
        EditorPlayViewSource source{EditorPlayViewSource::AuthoredCamera};

        SimulatorPanelFixture() {
            REQUIRE(
                gui.localization.LoadCatalogFile(std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor/en-US.json"));
        }

        XRSimulatorPlayAction Draw(const EditorPlayState playState, std::string *drawnText = nullptr) {
            gui.imgui.BeginFrame();
            ImGui::SetNextWindowSize({580, 720});
            ImGui::Begin("XR Simulator Panel", nullptr, ImGuiWindowFlags_NoSavedSettings);
            if (drawnText)
                ImGui::LogToBuffer();
            const auto action = view.Draw(playState, gui.context, hasSelection, source);
            if (drawnText) {
                *drawnText = ImGui::GetCurrentContext()->LogBuffer.c_str();
                ImGui::LogFinish();
            }
            ImGui::End();
            gui.imgui.EndFrame();
            return action;
        }

        void Activate(const char *key) {
            auto *window = ImGui::FindWindowByName("XR Simulator Panel");
            REQUIRE(window);
            ImGui::FocusWindow(window);
            ImGui::ActivateItemByID(window->GetID(textScope.Text(gui.localization, key).c_str()));
        }
    };
}  // namespace

TEST_CASE("XR sidebar routes setup and headset Play only through the selected workspace host", "[editor][xr][render]") {
    SimulatorPanelFixture fixture;
    using enum XRSimulatorPlayAction;
    REQUIRE(fixture.Draw(EditorPlayState::Idle) == None);
    fixture.Activate("headset_setup");
    CHECK(fixture.Draw(EditorPlayState::Idle) == Setup);
    fixture.Activate("headset_play");
    CHECK(fixture.Draw(EditorPlayState::Idle) == None);
    fixture.source = EditorPlayViewSource::SelectedXr;
    fixture.Activate("headset_play");
    CHECK(fixture.Draw(EditorPlayState::Idle) == Start);
    fixture.Activate("headset_setup");
    CHECK(fixture.Draw(EditorPlayState::Playing) == None);
    fixture.Activate("pause");
    CHECK(fixture.Draw(EditorPlayState::Playing) == Pause);
    fixture.Activate("run");
    CHECK(fixture.Draw(EditorPlayState::Paused) == Resume);
    fixture.Activate("headset_stop");
    CHECK(fixture.Draw(EditorPlayState::Paused) == Stop);
    fixture.Activate("headset_play");
    CHECK(fixture.Draw(EditorPlayState::Stopping) == None);
    const auto port = std::make_shared<RecordingSimulator>();
    XRSimulatorModel model{port};
    fixture.view.Attach(&model, {});
    fixture.Activate("headset_play");
    CHECK(fixture.Draw(EditorPlayState::Idle) == None);
}

TEST_CASE("Desktop XR activation needs a selection and stopped Play", "[editor][xr][simulator][render]") {
    SimulatorPanelFixture fixture;
    const auto port = std::make_shared<RecordingSimulator>();
    XRSimulatorModel model{port};
    fixture.view.Attach(&model, {});
    port->snapshot.binding = XRSimulatorBinding::Unbound;
    REQUIRE(fixture.Draw(EditorPlayState::Idle) == XRSimulatorPlayAction::None);
    fixture.Activate("bind");
    CHECK(fixture.Draw(EditorPlayState::Idle) == XRSimulatorPlayAction::None);
    fixture.hasSelection = true;
    fixture.Activate("bind");
    CHECK(fixture.Draw(EditorPlayState::Playing) == XRSimulatorPlayAction::None);
    fixture.Activate("bind");
    CHECK(fixture.Draw(EditorPlayState::Idle) == XRSimulatorPlayAction::Bind);
    port->snapshot.binding = XRSimulatorBinding::Bound;
    fixture.Activate("start");
    CHECK(fixture.Draw(EditorPlayState::Idle) == XRSimulatorPlayAction::Start);
    fixture.Activate("release");
    CHECK(fixture.Draw(EditorPlayState::Paused) == XRSimulatorPlayAction::None);
    fixture.Activate("release");
    CHECK(fixture.Draw(EditorPlayState::Failed) == XRSimulatorPlayAction::Release);
}

TEST_CASE("A mounted XR simulator without a session can request Play", "[editor][xr][simulator][render]") {
    SimulatorPanelFixture fixture;
    const auto port = std::make_shared<RecordingSimulator>();
    XRSimulatorModel model{port};
    fixture.view.Attach(&model, {});
    REQUIRE(fixture.Draw(EditorPlayState::Idle) == XRSimulatorPlayAction::None);
    fixture.Activate("start");
    CHECK(fixture.Draw(EditorPlayState::Idle) == XRSimulatorPlayAction::Start);
    CHECK(port->commands.empty());
    fixture.view.Detach();
    fixture.Activate("start");
    CHECK(fixture.Draw(EditorPlayState::Idle) == XRSimulatorPlayAction::None);
}

TEST_CASE("XR simulator requests a Play step only after the current session accepts it", "[editor][xr][simulator][render]") {
    SimulatorPanelFixture fixture;
    const auto runtime = XR::XRRuntimeGeneration::Create(1);
    REQUIRE(runtime.HasValue());
    const XR::XRSessionId session{{runtime.Value(), {2, 1}}, {3, 5}};
    REQUIRE(session.IsValid());
    const auto port = std::make_shared<RecordingSimulator>();
    port->snapshot.available = true;
    port->snapshot.state.session.session = session;
    XRSimulatorModel model{port};
    fixture.view.Attach(&model, {});

    REQUIRE(fixture.Draw(EditorPlayState::Paused) == XRSimulatorPlayAction::None);
    port->reject = true;
    fixture.Activate("step");
    CHECK(fixture.Draw(EditorPlayState::Paused) == XRSimulatorPlayAction::None);
    port->reject = false;
    fixture.Activate("step");
    CHECK(fixture.Draw(EditorPlayState::Paused) == XRSimulatorPlayAction::Step);

    REQUIRE(port->commands.size() == 2);
    for (const auto &command : port->commands) {
        CHECK(command.kind == XRSimulatorCommandKind::Step);
        CHECK(command.expectedSession == session);
    }
}

TEST_CASE("XR simulator preserves localized feedback for a rejected control without detail", "[editor][xr][simulator][render]") {
    SimulatorPanelFixture fixture;
    REQUIRE(fixture.gui.localization.Prepare(LocaleTag{"en-US"}));
    REQUIRE(fixture.gui.localization.ActivatePrepared());
    const auto port = std::make_shared<RecordingSimulator>();
    port->snapshot.available = true;
    port->snapshot.state.session.session = {{XR::XRRuntimeGeneration::Create(1).Value(), {2, 1}}, {3, 5}};
    XRSimulatorModel model{port};
    fixture.view.Attach(&model, {});
    REQUIRE(fixture.Draw(EditorPlayState::Paused) == XRSimulatorPlayAction::None);
    port->reject = true;
    fixture.Activate("step");
    REQUIRE(fixture.Draw(EditorPlayState::Paused) == XRSimulatorPlayAction::None);
    REQUIRE(port->commands.size() == 1);

    std::string text;
    fixture.Draw(EditorPlayState::Paused, &text);
    CHECK(text.find("XR Simulator reported an error.") != std::string::npos);
    const auto &code = XR::XRSimulatorErrors::CaptureUnavailable.code.Value();
    CHECK(text.find(code) != std::string::npos);
    REQUIRE(
        fixture.gui.localization.LoadCatalogFile(std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor/tr-TR.json"));
    REQUIRE(fixture.gui.localization.Prepare(LocaleTag{"tr-TR"}));
    REQUIRE(fixture.gui.localization.ActivatePrepared());
    fixture.Draw(EditorPlayState::Paused, &text);
    CHECK(text.find("XR Simülatörü bir hata bildirdi.") != std::string::npos);
    CHECK(text.find(code) != std::string::npos);

    SECTION("a successful retry clears the rejection") {
        port->reject = false;
        fixture.Activate("step");
        REQUIRE(fixture.Draw(EditorPlayState::Paused) == XRSimulatorPlayAction::Step);
    }
    SECTION("a replacement session does not inherit the rejection") {
        ++port->snapshot.state.session.session.slot.generation;
    }
    fixture.Draw(EditorPlayState::Paused, &text);
    CHECK(text.find("XR Simülatörü bir hata bildirdi.") == std::string::npos);
    CHECK(text.find(code) == std::string::npos);
}

TEST_CASE("XR simulator authors Aim separately from the controller Grip", "[editor][xr][simulator][render]") {
    const bool right = GENERATE(false, true);
    CAPTURE(right);
    SimulatorPanelFixture fixture;
    const XR::XRSessionId session{{XR::XRRuntimeGeneration::Create(1).Value(), {2, 1}}, {3, 5}};
    const auto port = std::make_shared<RecordingSimulator>();
    port->snapshot.available = true;
    port->snapshot.state.session.session = session;
    auto &controls = port->snapshot.controls;
    controls.sourceCount = 3;
    controls.sources[1] = {XR::XRTrackedDeviceRole::LeftController,
                           XR::XRTrackedPoseKind::Grip,
                           XR::XRTrackedDeviceState::Tracked,
                           {.position = {-1, 0, 0}}};
    controls.sources[2] = {XR::XRTrackedDeviceRole::RightController, XR::XRTrackedPoseKind::Grip, XR::XRTrackedDeviceState::Tracked, {}};
    XRSimulatorModel model{port};
    fixture.view.Attach(&model, {});
    REQUIRE(fixture.Draw(EditorPlayState::Paused) == XRSimulatorPlayAction::None);
    CHECK(port->commands.empty());

    fixture.Activate(right ? "enable_right_aim" : "enable_left_aim");
    CHECK(fixture.Draw(EditorPlayState::Paused) == XRSimulatorPlayAction::None);
    REQUIRE(port->commands.size() == 1);
    const auto &command = port->commands.front();
    CHECK(command.kind == XRSimulatorCommandKind::Controls);
    CHECK(command.expectedSession == session);
    REQUIRE(command.controls.sourceCount == 4);
    CHECK(command.controls.sources[1].kind == XR::XRTrackedPoseKind::Grip);
    CHECK(command.controls.sources[1].pose.position == controls.sources[1].pose.position);
    const auto &aim = command.controls.sources[right ? 3U : 2U];
    const auto &rightGrip = command.controls.sources[right ? 2U : 3U];
    CHECK(aim.role == (right ? XR::XRTrackedDeviceRole::RightController : XR::XRTrackedDeviceRole::LeftController));
    CHECK(aim.kind == XR::XRTrackedPoseKind::Aim);
    CHECK(rightGrip.role == XR::XRTrackedDeviceRole::RightController);
    CHECK(rightGrip.kind == XR::XRTrackedPoseKind::Grip);
    CHECK(rightGrip.pose.position == controls.sources[2].pose.position);
    CHECK(command.controls.actionCount == controls.actionCount);
}

TEST_CASE("XR simulator offers hand seeding again after tracking loss", "[editor][xr][simulator][render]") {
    SimulatorPanelFixture fixture;
    const XR::XRSessionId session{{XR::XRRuntimeGeneration::Create(1).Value(), {2, 1}}, {3, 5}};
    const auto port = std::make_shared<RecordingSimulator>();
    port->snapshot.available = true;
    port->snapshot.state.session.session = session;
    auto &controls = port->snapshot.controls;
    controls.sourceCount = 2;
    controls.sources[1] = {XR::XRTrackedDeviceRole::LeftHand, XR::XRTrackedPoseKind::Palm, XR::XRTrackedDeviceState::Tracked, {}};
    controls.jointCount = 1;
    controls.joints[0] = {XR::XRHandedness::Left, XR::XRHandJoint::IndexTip, {}, 0.012F};
    XRSimulatorModel model{port};
    fixture.view.Attach(&model, {});

    REQUIRE(fixture.Draw(EditorPlayState::Paused) == XRSimulatorPlayAction::None);
    fixture.Activate("enable_hands");
    CHECK(fixture.Draw(EditorPlayState::Paused) == XRSimulatorPlayAction::None);
    CHECK(port->commands.empty());

    fixture.Activate("tracking_lost");
    CHECK(fixture.Draw(EditorPlayState::Paused) == XRSimulatorPlayAction::None);
    REQUIRE(port->commands.size() == 1);
    CHECK(port->commands.back().expectedSession == session);
    REQUIRE(port->commands.back().controls.jointCount == 0);
    controls = port->commands.back().controls;

    fixture.Activate("enable_hands");
    CHECK(fixture.Draw(EditorPlayState::Paused) == XRSimulatorPlayAction::None);
    REQUIRE(port->commands.size() == 2);
    const auto &seed = port->commands.back();
    CHECK(seed.kind == XRSimulatorCommandKind::Controls);
    CHECK(seed.expectedSession == session);
    CHECK(seed.controls.jointCount == XR::XRHandTrackingHardLimits::MaximumJoints);
}
