#include "Horo/Application/NetworkDebugger.h"
#include "Horo/Debug/ConsoleBuiltins.h"
#include "Horo/Debug/ConsoleConfiguration.h"
#include "Horo/Debug/ConsoleVariableSet.h"
#include "Horo/Editor/Localization/LocalizationService.h"
#include "Horo/Foundation/OperationStore.h"
#include "Horo/Runtime/Scene/RuntimeScene.h"
#include "RuntimeConsoleRecordList.h"
#include "RuntimeConsoleView.h"
#include "helpers/editor_ui/ComponentImGuiFixture.h"

#include <algorithm>
#include <array>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <imgui_internal.h>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

namespace {
    using Horo::Editor::Tests::ImGuiTestContext;
    using Horo::Editor::Tests::RenderImGuiFrame;

    /** @brief Composes the same canonical console schema as the actual Editor root. */
    Horo::ConfigurationSchema ConsoleViewSchema() {
        auto descriptors = Horo::Debug::ConsoleConfigurationDescriptors(Horo::Debug::ProductProfile::Editor);
        REQUIRE(descriptors.HasValue());
        Horo::ConfigurationSchema schema;
        for (const auto &descriptor : descriptors.Value())
            REQUIRE(schema.Register(descriptor).HasValue());
        REQUIRE(schema.Seal().HasValue());
        return schema;
    }

    /** @brief Counts queries over the real bounded log authority. */
    struct ConsoleObservedLogs final : Horo::Log::IStructuredLogQuery {
        Horo::Log::StructuredLogStore store{512};
        mutable std::size_t queries{};

        std::optional<Horo::Log::StructuredLogSnapshot> SnapshotIfChanged(std::uint64_t revision) const override {
            ++queries;
            return store.SnapshotIfChanged(revision);
        }
    };

    /** @brief Counts reads of the actual immutable application network query, without an alternate producer/store. */
    struct ConsoleObservedNetwork final : Horo::Application::INetworkDebuggerQuery {
        std::shared_ptr<Horo::Application::NetworkDebuggerService> service{
            std::make_shared<Horo::Application::NetworkDebuggerService>(std::chrono::hours{1})};
        mutable std::size_t queries{};

        Horo::Application::NetworkDebuggerProjection Query() const override {
            ++queries;
            return service->Query();
        }
    };

    /** @brief Counts reads of the same operation authority used by the executor. */
    struct ConsoleObservedOperations final : Horo::IOperationQuery {
        const Horo::OperationStore &store;
        mutable std::size_t queries{};

        explicit ConsoleObservedOperations(const Horo::OperationStore &value) : store(value) {}

        std::optional<Horo::OperationStoreSnapshot> SnapshotIfChanged(std::uint64_t revision) const override {
            ++queries;
            return store.SnapshotIfChanged(revision);
        }
    };

    /** @brief Real core/configuration/input/operation authorities; only native window/font realization is omitted. */
    struct ConsoleViewFixture final {
        Horo::JobSystem jobs{Horo::JobSystemConfig{.workerCount = 0}};
        std::shared_ptr<Horo::Debug::ConsoleHistory> history{std::make_shared<Horo::Debug::ConsoleHistory>()};
        std::shared_ptr<Horo::OperationStore> operations{std::make_shared<Horo::OperationStore>(8, 8)};
        ConsoleObservedOperations operationQuery{*operations};
        ConsoleObservedLogs logs;
        Horo::Input::InputService input;
        std::shared_ptr<Horo::ConfigurationService> configurationOwner{std::make_shared<Horo::ConfigurationService>(ConsoleViewSchema())};
        Horo::ConfigurationService &configuration{*configurationOwner};
        std::shared_ptr<Horo::Debug::CommandRegistry> registry;
        std::shared_ptr<Horo::Debug::ConsoleVariableSet> variables;
        std::unique_ptr<Horo::Debug::CommandExecutor> executor;
        std::unique_ptr<Horo::Editor::RuntimeConsoleView> view;

        explicit ConsoleViewFixture(const bool terminal = true, const bool overlays = false,
                                    std::span<const Horo::Debug::OverlaySource> panels = {},
                                    Horo::Debug::DebugCommandContext principal = {3, false, false}, const bool sceneInspection = false,
                                    std::shared_ptr<const Horo::Application::INetworkDebuggerQuery> network = {}) {
            Horo::Debug::RegistryPolicy policy;
            policy.profile = Horo::Debug::ProductProfile::Editor;
            auto created = Horo::Debug::CommandRegistry::Create(Horo::Debug::CoreConsoleDescriptors(), policy);
            REQUIRE(created.HasValue());
            registry = std::make_shared<Horo::Debug::CommandRegistry>(std::move(created).Value());
            std::vector descriptors{Horo::Debug::ConsoleHistoryVariableDescriptor(), Horo::Debug::ConsoleVisibilityVariableDescriptor(),
                                    Horo::Debug::ConsoleLogOverlayVariableDescriptor(),
                                    Horo::Debug::ConsoleJobsOverlayVariableDescriptor()};
            if (sceneInspection)
                descriptors.push_back(Horo::Debug::ConsoleSceneOverlayVariableDescriptor());
            if (network)
                descriptors.push_back(Horo::Debug::ConsoleNetworkOverlayVariableDescriptor());
            auto inventory =
                Horo::Debug::ConsoleVariableSet::Create(descriptors, Horo::Debug::CoreConsoleDescriptors(), policy, configurationOwner);
            REQUIRE(inventory.HasValue());
            variables = std::make_shared<Horo::Debug::ConsoleVariableSet>(std::move(inventory).Value());
            REQUIRE(variables->Set(Horo::Debug::ConsoleVisibleVariableName, terminal, {}).HasValue());
            for (const auto source : {Horo::Debug::OverlaySource::Logs, Horo::Debug::OverlaySource::Jobs}) {
                const auto name = source == Horo::Debug::OverlaySource::Logs ? Horo::Debug::ConsoleLogOverlayVariableName
                                                                             : Horo::Debug::ConsoleJobsOverlayVariableName;
                REQUIRE(variables->Set(name, std::ranges::find(panels, source) != panels.end(), {3, false, false}).HasValue());
            }
            if (network)
                REQUIRE(variables
                            ->Set(Horo::Debug::ConsoleNetworkOverlayVariableName,
                                  std::ranges::find(panels, Horo::Debug::OverlaySource::Network) != panels.end(), {3, false, false})
                            .HasValue());
            auto bound = Horo::Debug::BindCoreConsoleCommands(registry, history, "Product Editor", variables);
            if (sceneInspection) {
                REQUIRE(variables
                            ->Set(Horo::Debug::ConsoleSceneOverlayVariableName,
                                  std::ranges::find(panels, Horo::Debug::OverlaySource::Scene) != panels.end(), {3, false, false})
                            .HasValue());
                REQUIRE(variables->Apply(Horo::Debug::ConsoleVariableApplyPolicy::NextFrame).HasValue());
            }
            REQUIRE(bound.HasValue());
            auto dispatched = Horo::Debug::CommandExecutor::Create(registry, bound.Value(), jobs, operations, std::this_thread::get_id(),
                                                                   std::this_thread::get_id(), 128, nullptr, variables);
            REQUIRE(dispatched.HasValue());
            executor = std::move(dispatched).Value();
            AdvanceInputFrame();
            view =
                std::make_unique<Horo::Editor::RuntimeConsoleView>(Horo::Editor::RuntimeConsoleViewPorts{input.Router(), *executor,
                                                                                                         *history, *registry,
                                                                                                         operationQuery, configuration,
                                                                                                         logs, principal, variables.get(),
                                                                                                         sceneInspection, network},
                                                                   Horo::Editor::RuntimeConsoleViewPresentation{terminal, overlays,
                                                                                                                panels});
        }

        /** @brief Advances the real router across a presentation-frame input barrier. */
        void AdvanceInputFrame() {
            input.BeginFrame(nextFrame++);
            static_cast<void>(input.CommitFrame());
        }

    private:
        Horo::Input::FrameNumber nextFrame{1};
    };
}  // namespace

TEST_CASE("Runtime console record gallery clips long Unicode rows and bounds painting across a full history",
          "[editor][gui][console][design-system]") {
    using namespace Horo::Editor;
    Horo::Debug::ConsoleLimits limits;
    limits.historyEntries = 10000;
    Horo::Debug::ConsoleHistory history(limits);
    const std::string command = "find \"" + std::string(128, 'x') + "\xc3\xb6\"";
    for (std::size_t index = 0; index < 10000; ++index)
        history.Append({Horo::Debug::FindCommandId, {}, command}, "Tamamlandi\nAyrintili sonuc");
    REQUIRE(history.Entries().size() == 10000);
    auto revision = history.Revision();
    ImGuiTestContext imgui{{640, 400}};
    for (const bool enabled : {true, false}) {
        Ui::RuntimeConsoleRecordListResult painted;
        const auto draw = [&] {
            ImGui::SetNextWindowPos({20, 20});
            ImGui::SetNextWindowSize({260, 300});
            ImGui::Begin("RuntimeConsoleRecordGallery");
            painted = Ui::RuntimeConsoleRecordList({.rows = history.Entries(),
                                                    .revision = history.Revision(),
                                                    .empty = "Bos",
                                                    .pending = "Bekleniyor",
                                                    .unavailable = "Artik saklanmiyor",
                                                    .selected = history.Entries().size() - 1,
                                                    .height = 170,
                                                    .enabled = enabled},
                                                   imgui.fonts);
            ImGui::End();
        };
        RenderImGuiFrame(draw);
        RenderImGuiFrame(draw);
        CHECK(painted.painted > 0);
        CHECK(painted.painted <= 128);
        CHECK(painted.painted < history.Entries().size());
        CHECK(history.Revision() == revision);
        CHECK_FALSE(painted.activated);
        bool checkedChild{};
        ImVec2 rowTarget{};
        for (const auto *window : ImGui::GetCurrentContext()->Windows) {
            if (window->Active && std::string_view(window->Name).find("##RuntimeConsoleRecords") != std::string_view::npos) {
                CHECK(window->ScrollMax.x == 0);
                CHECK(window->ScrollMax.y > 0);
                CHECK(window->Scroll.y == Catch::Approx(window->ScrollMax.y).margin(1));
                rowTarget = window->InnerRect.GetCenter();
                checkedChild = true;
            }
        }
        CHECK(checkedChild);
        if (enabled && checkedChild) {
            imgui.io->AddMousePosEvent(rowTarget.x, rowTarget.y);
            RenderImGuiFrame(draw);
            imgui.io->AddMouseButtonEvent(0, true);
            RenderImGuiFrame(draw);
            history.Append({Horo::Debug::FindCommandId, {}, "find changed"}, "changed");
            revision = history.Revision();
            imgui.io->AddMouseButtonEvent(0, false);
            RenderImGuiFrame(draw);
            CHECK_FALSE(painted.activated);
        }
    }
}

TEST_CASE("Runtime console view does not steal existing or newer modal leases and releases input on host barriers",
          "[editor][console][input]") {
    ConsoleViewFixture console;
    auto gameplay = console.input.Router().PushContext(Horo::Input::InputContextId("gameplay"), Horo::Input::InputContextKind::Gameplay);
    auto modal =
        console.input.Router().PushContext(Horo::Input::InputContextId("existing.modal"), Horo::Input::InputContextKind::ModalRoot);
    console.view->SynchronizeFocus(false);
    CHECK_FALSE(console.view->Interactive());
    CHECK(console.input.Router().IsContextActive(modal));
    modal.Reset();
    console.view->SynchronizeFocus(false);
    CHECK_FALSE(console.view->Interactive());
    console.AdvanceInputFrame();
    console.view->SynchronizeFocus(false);
    CHECK(console.view->Interactive());
    CHECK_FALSE(console.input.Router().IsContextActive(gameplay));
    auto child = console.input.Router().PushContext(Horo::Input::InputContextId("later.modal"), Horo::Input::InputContextKind::ModalRoot);
    console.view->SynchronizeFocus(false);
    CHECK_FALSE(console.view->Interactive());
    CHECK(console.input.Router().IsContextActive(child));
    child.Reset();
    console.AdvanceInputFrame();
    console.view->SynchronizeFocus(false);
    CHECK(console.view->Interactive());
    console.view->SynchronizeFocus(true);
    CHECK_FALSE(console.view->Interactive());
    console.AdvanceInputFrame();
    CHECK(console.input.Router().IsContextActive(gameplay));
    CHECK(console.view->Visible());
    console.view->SetVisible(false);
    CHECK_FALSE(console.view->Visible());
    CHECK(console.history->Entries().empty());
}

TEST_CASE("Runtime log and operation panels use real visible sources and explicit host refresh time", "[editor][gui][console][overlays]") {
    using namespace Horo::Editor;
    ImGuiTestContext imgui{{1400, 900}};
    const std::array requested{Horo::Debug::OverlaySource::Logs, Horo::Debug::OverlaySource::Jobs, Horo::Debug::OverlaySource::Frame};
    ConsoleViewFixture console(false, true, requested);
    console.logs.store.Append({0, {}, Horo::Log::Level::Warn, "game.scene", "visible source", {}});
    REQUIRE(console.operations->Begin({.title = "real operation", .progress = 0.5F}));
    LocalizationService localization{{"tr-TR"}};
    REQUIRE(localization.LoadCatalogFile(std::filesystem::path(HORO_PROJECT_SOURCE_DIR) / "assets/localization/editor/tr-TR.json"));
    REQUIRE(localization.Prepare({"tr-TR"}));
    REQUIRE(localization.ActivatePrepared());
    auto now = std::chrono::steady_clock::time_point{};
    bool blocked = true;
    const auto draw = [&] {
        console.view->Draw(localization, imgui.fonts, blocked, now);
    };
    RenderImGuiFrame(draw);
    CHECK(console.logs.queries == 0);
    CHECK(console.operationQuery.queries == 0);
    blocked = false;
    RenderImGuiFrame(draw);
    RenderImGuiFrame(draw);
    CHECK(console.view->Interactive());
    CHECK_FALSE(console.view->Visible());
    CHECK(console.view->OverlaysVisible());
    CHECK(console.logs.queries == 1);
    CHECK(console.operationQuery.queries == 1);
    bool logWindow{}, operationWindow{};
    for (const auto *window : ImGui::GetCurrentContext()->Windows) {
        if (!window->Active)
            continue;
        logWindow |= std::string_view(window->Name) == "##RuntimeLogsOverlay";
        operationWindow |= std::string_view(window->Name) == "##RuntimeJobsOverlay";
    }
    CHECK(logWindow);
    CHECK(operationWindow);
    now += std::chrono::milliseconds{249};
    RenderImGuiFrame(draw);
    CHECK(console.logs.queries == 1);
    CHECK(console.operationQuery.queries == 1);
    blocked = true;
    now += std::chrono::seconds{1};
    RenderImGuiFrame(draw);
    CHECK_FALSE(console.view->Interactive());
    CHECK(console.logs.queries == 1);
    CHECK(console.operationQuery.queries == 1);
    blocked = false;
    console.AdvanceInputFrame();
    RenderImGuiFrame(draw);
    CHECK(console.logs.queries == 2);
    CHECK(console.operationQuery.queries == 2);
    console.view->SetOverlaysVisible(false);
    now += std::chrono::seconds{10};
    RenderImGuiFrame(draw);
    CHECK_FALSE(console.view->AnyVisible());
    CHECK(console.logs.queries == 2);
    CHECK(console.operationQuery.queries == 2);
}

TEST_CASE("Accepted panel variables project to real source queries under the independent overlay feature gate",
          "[editor][gui][console][overlays]") {
    using namespace Horo;
    using namespace Horo::Editor;
    using namespace Horo::Debug;
    ImGuiTestContext imgui{{1400, 900}};
    const std::array requested{OverlaySource::Logs, OverlaySource::Jobs};
    ConsoleViewFixture console(false, true, requested);
    console.logs.store.Append({0, {}, Log::Level::Info, "game", "real log", {}});
    REQUIRE(console.operations->Begin({.title = "real operation"}));
    LocalizationService localization{LocaleTag{"en-US"}};
    REQUIRE(localization.LoadCatalogFile(std::filesystem::path(HORO_PROJECT_SOURCE_DIR) / "assets/localization/editor/en-US.json"));
    REQUIRE(localization.Prepare({"en-US"}));
    REQUIRE(localization.ActivatePrepared());
    auto now = std::chrono::steady_clock::time_point{};
    const auto draw = [&] {
        console.view->Draw(localization, imgui.fonts, false, now);
    };
    const auto project = [&] {
        for (const auto source : {OverlaySource::Logs, OverlaySource::Jobs}) {
            const auto name = source == OverlaySource::Logs ? ConsoleLogOverlayVariableName : ConsoleJobsOverlayVariableName;
            const auto value = console.variables->Read(name, {3, false, false});
            REQUIRE(value.HasValue());
            REQUIRE(console.view->SetPanelVisibility(source, std::get<bool>(value.Value().active)).HasValue());
        }
        CHECK_FALSE(console.view->TakePanelVisibilityRequest());
    };
    RenderImGuiFrame(draw);
    RenderImGuiFrame(draw);
    CHECK(console.logs.queries == 1);
    CHECK(console.operationQuery.queries == 1);
    const auto revision = console.configuration.Snapshot().Revision();
    REQUIRE(console.executor->Submit("overlay.logs.visible false", {3, false, false}).HasValue());
    REQUIRE(console.executor->DrainOwner(1).HasValue());
    project();
    now += std::chrono::seconds{1};
    RenderImGuiFrame(draw);
    CHECK(console.logs.queries == 1);
    CHECK(console.operationQuery.queries == 2);
    console.view->SetOverlaysVisible(false);
    REQUIRE(console.executor->Submit("overlay.logs.visible true", {3, false, false}).HasValue());
    REQUIRE(console.executor->DrainOwner(1).HasValue());
    project();
    now += std::chrono::seconds{1};
    RenderImGuiFrame(draw);
    CHECK(console.logs.queries == 1);
    CHECK(console.operationQuery.queries == 2);
    console.view->SetOverlaysVisible(true);
    console.AdvanceInputFrame();
    RenderImGuiFrame(draw);
    CHECK(console.logs.queries == 2);
    CHECK(console.operationQuery.queries == 3);
    CHECK(console.configuration.Snapshot().Revision() == revision);
    CHECK(console.view->SetPanelVisibility(OverlaySource::Frame, true).HasError());
}

TEST_CASE("Public terminal presentation cannot enable developer store panels", "[editor][console][overlays]") {
    const std::array requested{Horo::Debug::OverlaySource::Logs, Horo::Debug::OverlaySource::Jobs};
    ConsoleViewFixture console(false, true, requested, {1, false, false});
    console.view->SynchronizeFocus(false);
    CHECK_FALSE(console.view->AnyVisible());
    CHECK_FALSE(console.view->Interactive());
    CHECK(console.logs.queries == 0);
    CHECK(console.operationQuery.queries == 0);
    CHECK(console.view->SetPanelVisibility(Horo::Debug::OverlaySource::Logs, false).HasError());
}

TEST_CASE("Graphical variable completion uses the same dispatcher inventory and host permissions", "[editor][gui][console]") {
    using namespace Horo::Editor;
    for (const bool developer : {false, true}) {
        ImGuiTestContext imgui{{1000, 700}};
        ConsoleViewFixture console(true, false, {}, {developer ? 3U : 1U, false, false});
        LocalizationService localization{LocaleTag{"en-US"}};
        REQUIRE(localization.LoadCatalogFile(std::filesystem::path(HORO_PROJECT_SOURCE_DIR) / "assets/localization/editor/en-US.json"));
        REQUIRE(localization.Prepare({"en-US"}));
        REQUIRE(localization.ActivatePrepared());
        const auto draw = [&] {
            console.view->Draw(localization, imgui.fonts, false, std::chrono::steady_clock::time_point{});
        };
        RenderImGuiFrame(draw);
        RenderImGuiFrame(draw);
        imgui.io->AddInputCharactersUTF8("console.h");
        RenderImGuiFrame(draw);
        imgui.io->AddKeyEvent(ImGuiKey_Tab, true);
        RenderImGuiFrame(draw);
        imgui.io->AddKeyEvent(ImGuiKey_Tab, false);
        RenderImGuiFrame(draw);
        imgui.io->AddKeyEvent(ImGuiKey_Enter, true);
        RenderImGuiFrame(draw);
        imgui.io->AddKeyEvent(ImGuiKey_Enter, false);
        RenderImGuiFrame(draw);
        const auto operations = console.operations->SnapshotIfChanged(0);
        if (developer) {
            REQUIRE(console.history->Entries().size() == 1);
            CHECK(console.history->Entries()[0].command == "console.history.limit");
            REQUIRE(operations);
            REQUIRE(operations->operations.size() == 1);
            CHECK(console.history->Entries()[0].operation == operations->operations[0].id);
            REQUIRE(console.executor->DrainOwner(1).HasValue());
        } else {
            CHECK(console.history->Entries().empty());
            CHECK_FALSE(operations);
        }
    }
}

TEST_CASE("Scene development panel requires an explicit owner capability and follows accepted visibility",
          "[editor][gui][console][scene]") {
    using namespace Horo::Editor;
    ImGuiTestContext imgui{{1200, 800}};
    const std::array requested{Horo::Debug::OverlaySource::Scene};
    ConsoleViewFixture console(false, true, requested, {3, false, false}, true);
    Horo::Runtime::RuntimeSceneService scene(Horo::Runtime::SceneRuntimeId{101});
    REQUIRE(scene.Startup({}).HasValue());
    Horo::Runtime::SceneDefinitionBuilder builder({1}, {1});
    builder.Add(Horo::Runtime::RuntimeEntityDefinition{.object = {1}});
    auto definition = std::move(builder).Build();
    REQUIRE(definition.HasValue());
    REQUIRE(scene.QueuePreparation(std::move(definition).Value()).HasValue());
    const Horo::Runtime::FrameContext frame{1, {}, 0.0, 0, {}, false, {}};
    REQUIRE(scene.OnPhase(Horo::Runtime::RuntimePhase::CommitDeferredLifecycleChanges, frame).HasValue());
    const auto sceneView = scene.ActiveScene();
    REQUIRE(sceneView);
    REQUIRE(console.view->PublishScene(&*sceneView).HasValue());
    LocalizationService localization{{"en-US"}};
    REQUIRE(localization.LoadCatalogFile(std::filesystem::path(HORO_PROJECT_SOURCE_DIR) / "assets/localization/editor/en-US.json"));
    REQUIRE(localization.Prepare({"en-US"}));
    REQUIRE(localization.ActivatePrepared());
    auto now = std::chrono::steady_clock::time_point{};
    const auto draw = [&] {
        console.view->Draw(localization, imgui.fonts, false, now);
    };
    RenderImGuiFrame(draw);
    RenderImGuiFrame(draw);
    const auto *window = ImGui::FindWindowByName("##RuntimeSceneOverlay");
    REQUIRE(window);
    CHECK(window->Active);
    CHECK(console.logs.queries == 0);
    CHECK(console.operationQuery.queries == 0);
    REQUIRE(console.view->SetPanelVisibility(Horo::Debug::OverlaySource::Scene, false).HasValue());
    RenderImGuiFrame(draw);
    CHECK_FALSE(window->Active);
    scene.Shutdown();
    REQUIRE(console.view->PublishScene(&*sceneView).HasValue());
    REQUIRE(console.view->SetPanelVisibility(Horo::Debug::OverlaySource::Scene, true).HasValue());
    now += std::chrono::seconds{1};
    console.AdvanceInputFrame();
    RenderImGuiFrame(draw);
    CHECK(window->Active);
    REQUIRE(console.view->PublishScene(nullptr).HasValue());
    RenderImGuiFrame(draw);
    CHECK(console.logs.queries == 0);
    CHECK(console.operationQuery.queries == 0);
    ConsoleViewFixture unbound(false, true, requested);
    CHECK(unbound.view->PublishScene(&*sceneView).HasError());
    CHECK(unbound.view->SetPanelVisibility(Horo::Debug::OverlaySource::Scene, true).HasError());
}

TEST_CASE("Network panel uses the actual query only while visible and keeps unrelated sources idle", "[editor][gui][console][network]") {
    using namespace Horo::Editor;
    for (const auto locale : {"en-US", "tr-TR"}) {
        ImGuiTestContext imgui{{800, 700}};
        auto network = std::make_shared<ConsoleObservedNetwork>();
        const std::array requested{Horo::Debug::OverlaySource::Network};
        ConsoleViewFixture console(false, true, requested, {3, false, false}, false, network);
        CHECK(network->queries == 0);
        CHECK_FALSE(network->service->Query().snapshot.attached);
        LocalizationService localization{LocaleTag{locale}};
        REQUIRE(localization.LoadCatalogFile(std::filesystem::path(HORO_PROJECT_SOURCE_DIR) / "assets/localization/editor" /
                                             (std::string(locale) + ".json")));
        REQUIRE(localization.Prepare(LocaleTag{locale}));
        REQUIRE(localization.ActivatePrepared());
        auto now = std::chrono::steady_clock::time_point{};
        bool blocked = true;
        const auto draw = [&] {
            console.view->Draw(localization, imgui.fonts, blocked, now);
        };
        RenderImGuiFrame(draw);
        CHECK(network->queries == 0);
        blocked = false;
        RenderImGuiFrame(draw);
        RenderImGuiFrame(draw);
        const auto *window = ImGui::FindWindowByName("##RuntimeNetworkOverlay");
        REQUIRE(window);
        CHECK(window->Active);
        CHECK(network->queries == 1);
        CHECK(console.logs.queries == 0);
        CHECK(console.operationQuery.queries == 0);
        now += std::chrono::milliseconds{249};
        RenderImGuiFrame(draw);
        CHECK(network->queries == 1);
        now += std::chrono::milliseconds{1};
        RenderImGuiFrame(draw);
        CHECK(network->queries == 2);
        REQUIRE(console.view->SetPanelVisibility(Horo::Debug::OverlaySource::Network, false).HasValue());
        now += std::chrono::seconds{1};
        RenderImGuiFrame(draw);
        CHECK_FALSE(window->Active);
        CHECK(network->queries == 2);
        console.view->SetOverlaysVisible(false);
        REQUIRE(console.view->SetPanelVisibility(Horo::Debug::OverlaySource::Network, true).HasValue());
        RenderImGuiFrame(draw);
        CHECK(network->queries == 2);
        console.view->SetOverlaysVisible(true);
        console.AdvanceInputFrame();
        RenderImGuiFrame(draw);
        CHECK(window->Active);
        CHECK(network->queries == 3);
        CHECK(console.logs.queries == 0);
        CHECK(console.operationQuery.queries == 0);
        ConsoleViewFixture unbound(false, true, requested);
        CHECK(unbound.view->SetPanelVisibility(Horo::Debug::OverlaySource::Network, true).HasError());
    }
}

TEST_CASE("Inspection identity rows use bounded shared virtual painting", "[editor][gui][console][scene]") {
    using namespace Horo::Editor;
    ImGuiTestContext imgui{{1000, 700}};
    std::array<Ui::RuntimeInspectionRecordRow, 256> rows;
    for (auto &row : rows) {
        const std::string_view reference{"101:0:1"};
        std::copy(reference.begin(), reference.end(), row.title.begin());
        row.titleBytes = static_cast<std::uint8_t>(reference.size());
    }
    Ui::RuntimeConsoleRecordListResult painted;
    const auto draw = [&] {
        ImGui::SetNextWindowSize({600, 500}, ImGuiCond_Always);
        ImGui::Begin("SceneInspectionGallery");
        painted = Ui::RuntimeInspectionRecordList({rows, 1, "empty", "Parent", {}, 400}, imgui.fonts);
        ImGui::End();
    };
    RenderImGuiFrame(draw);
    RenderImGuiFrame(draw);
    CHECK(painted.painted > 0);
    CHECK(painted.painted <= 128);
}

TEST_CASE("Graphical runtime console Tab and Enter use the same core dispatcher and redacted history", "[editor][gui][console]") {
    using namespace Horo::Editor;
    ImGuiTestContext imgui{{1000, 700}};
    ConsoleViewFixture console;
    LocalizationService localization{LocaleTag{"en-US"}};
    REQUIRE(localization.LoadCatalogFile(std::filesystem::path(HORO_PROJECT_SOURCE_DIR) / "assets/localization/editor/en-US.json"));
    REQUIRE(localization.Prepare({"en-US"}));
    REQUIRE(localization.ActivatePrepared());
    const auto draw = [&] {
        console.view->Draw(localization, imgui.fonts, false, std::chrono::steady_clock::time_point{});
    };
    RenderImGuiFrame(draw);
    RenderImGuiFrame(draw);
    REQUIRE(console.view->Interactive());
    imgui.io->AddInputCharactersUTF8("ver");
    RenderImGuiFrame(draw);
    imgui.io->AddKeyEvent(ImGuiKey_Tab, true);
    RenderImGuiFrame(draw);
    imgui.io->AddKeyEvent(ImGuiKey_Tab, false);
    RenderImGuiFrame(draw);
    imgui.io->AddKeyEvent(ImGuiKey_Enter, true);
    RenderImGuiFrame(draw);
    imgui.io->AddKeyEvent(ImGuiKey_Enter, false);
    RenderImGuiFrame(draw);
    REQUIRE(console.history->Entries().size() == 1);
    CHECK(console.history->Entries()[0].command == "version");
    CHECK(console.history->Entries()[0].output == "Product Editor");
    CHECK_FALSE(console.operations->SnapshotIfChanged(0));
    imgui.io->AddKeyEvent(ImGuiKey_Escape, true);
    RenderImGuiFrame(draw);
    const auto close = console.view->TakeVisibilityRequest();
    REQUIRE(close);
    CHECK_FALSE(*close);
    CHECK_FALSE(console.view->TakeVisibilityRequest());
    CHECK(console.view->Visible());
    CHECK(console.view->Interactive());
    REQUIRE(console.executor->Submit("console.visible false", {}).HasValue());
    REQUIRE(console.executor->DrainOwner(1).HasValue());
    const auto visible = console.variables->Read(Horo::Debug::ConsoleVisibleVariableName, {});
    REQUIRE(visible.HasValue());
    console.view->SetVisible(std::get<bool>(visible.Value().active));
    CHECK_FALSE(console.view->Visible());
    CHECK_FALSE(console.view->Interactive());
}
