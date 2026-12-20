#include "Horo/Application/NetworkDebugger.h"
#include "Horo/Editor/EditorDataBus.h"
#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorSettingsService.h"
#include "Horo/Editor/Localization/LocalizationService.h"
#include "Horo/Foundation/DataBus.h"
#include "NetworkDebuggerLoopback.h"
#include "editor/screens/workspace/panels/global_dock/GlobalDockPaneChrome.h"
#include "editor/screens/workspace/panels/global_dock/GlobalDockPaneLayout.h"
#include "editor/screens/workspace/panels/global_dock/panes/network/GlobalDockNetworkPane.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstring>
#include <filesystem>
#include <format>
#include <imgui_internal.h>
using namespace Horo;
using namespace Horo::Editor;

namespace {
    /** @brief Owns a real ImGui frame harness with packaged localized text and normal semantic fonts. */
    struct Harness {
        Harness() : localization(LocaleTag{"en-US"}) {
            ImGui::CreateContext();
            auto &io = ImGui::GetIO();
            io.IniFilename = nullptr;
            io.DisplaySize = {4000, 1000};
            io.DeltaTime = 1.0F / 60.0F;
            auto *font = io.Fonts->AddFontDefault();
            (void)io.Fonts->Build();
            fonts = {.sans = font, .sansCompact = font, .sansEmphasis = font};
            for (const char *locale : {"en-US", "tr-TR"})
                REQUIRE(localization.LoadCatalogFile(std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor" /
                                                     (std::string{locale} + ".json")));
            REQUIRE(localization.Prepare(LocaleTag{"en-US"}));
            REQUIRE(localization.ActivatePrepared());
        }

        ~Harness() {
            ImGui::DestroyContext();
        }

        void Draw(GlobalDockNetworkPane &pane, const float width = 3000) {
            const EditorGuiContext context{.engineEvents = engineEvents,
                                           .editorEvents = editorEvents,
                                           .localization = localization,
                                           .theme = theme,
                                           .settings = settings};
            ImGui::NewFrame();
            ImGui::SetNextWindowPos({0, 0});
            ImGui::SetNextWindowSize({width + 24, 650});
            ImGui::Begin("Network test", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
            ImGui::LogToBuffer();
            pane.Draw(ImGui::GetCursorScreenPos(), width, context);
            visibleText = ImGui::GetCurrentContext()->LogBuffer.c_str();
            ImGui::LogFinish();
            ImGui::End();
            ImGui::Render();
        }

        ImGuiWindow *Toolbar() const {
            for (auto *window : ImGui::GetCurrentContext()->Windows)
                if (std::strstr(window->Name, "##NetworkToolbar"))
                    return window;
            return nullptr;
        }

        ImGuiWindow *Details() const {
            for (auto *window : ImGui::GetCurrentContext()->Windows)
                if (window->Active && std::strstr(window->Name, "##NetworkDetails"))
                    return window;
            return nullptr;
        }

        ImVec2 ChipPosition(std::string_view target) const {
            const auto *toolbar = Toolbar();
            REQUIRE(toolbar);
            float x = toolbar->DC.CursorStartPos.x;
            for (const auto *key :
                 {"trace", "connections", "replication", "rpc", "prediction", "interest", "divergence", "budget", "rpc_log", "objects",
                  "preview.clear", "preview.congested", "preview.blackout", "preview.lag_spike", "preview.pause_traffic"}) {
                if (target == "next_source" || target == key ||
                    (std::string_view{key}.starts_with("preview.") && !target.starts_with("preview.")))
                    break;
                const std::string full = std::string{"workspace.global_dock.network."} + key;
                x += MeasureGlobalDockToolbarChip({.id = key, .label = localization.Get("editor", full)}, theme.fonts) +
                     ResolveGlobalDockPaneMetrics().toolbarGap;
            }
            return {x + 10, toolbar->DC.CursorStartPos.y + 10};
        }

        void Click(GlobalDockNetworkPane &pane, std::string_view target) {
            const auto position = ChipPosition(target);
            auto &io = ImGui::GetIO();
            io.AddMousePosEvent(position.x, position.y);
            io.AddMouseButtonEvent(0, true);
            Draw(pane);
            io.AddMouseButtonEvent(0, false);
            Draw(pane);
        }

        /** @brief Select the last visible row through the shared table's actual hit area. */
        void SelectLastRow(GlobalDockNetworkPane &pane) {
            auto &tables = ImGui::GetCurrentContext()->Tables;
            REQUIRE(tables.GetAliveCount() == 1);
            auto *table = tables.GetByIndex(0);
            REQUIRE(table);
            auto &io = ImGui::GetIO();
            io.AddMousePosEvent(table->OuterRect.Min.x + 10, (table->RowPosY1 + table->RowPosY2) * 0.5F);
            Draw(pane);
            io.AddMouseButtonEvent(0, true);
            Draw(pane);
            io.AddMouseButtonEvent(0, false);
            Draw(pane);
            Draw(pane);
        }

        std::string visibleText;
        EngineDataBus engineEvents;
        EditorDataBus editorEvents;
        LocalizationService localization;
        Theme::Fonts fonts;
        ThemeContext theme{fonts};
        EditorSettingsSnapshot settings;
    };
}  // namespace

TEST_CASE("Net pane renders actual loopback evidence and acknowledged typed capture actions", "[unit][editor][gui][network]") {
    Harness harness;
    Application::NetworkDebuggerService service;
    REQUIRE(service.Begin(17, 6, true, Network::NetworkDiagnosticProvider::Deterministic));
    const auto source = service.Producer().Source();
    Network::NetworkMetrics metrics{source.session, true};
    auto transport = std::move(Network::DeterministicTransport::Create(Network::TestSupport::DebuggerLoopbackDescriptor(), &metrics,
                                                                       &service.Producer()))
                         .Value();
    const auto connection = Network::ConnectionHandle::Create(0, 1).Value();
    REQUIRE(transport.Open(connection).HasValue());
    std::array<Network::DeterministicTransportEvent, 2> events;
    REQUIRE(transport.Advance(1, events).HasValue());
    const std::array payload{std::byte{1}, std::byte{2}, std::byte{3}, std::byte{4}};
    REQUIRE(transport.Send(connection, Network::ChannelId::Create(0, 2).Value(), Network::TransportTrafficClass::Reliable, 0, payload)
                .HasValue());
    REQUIRE(transport.Advance(2, events).Value() == 1);
    REQUIRE(metrics.Publish());
    const auto measured = metrics.Snapshot();
    REQUIRE(service.Publish(source, &measured));
    GlobalDockNetworkPane pane;
    pane.Attach(&service, &service);
    harness.Draw(pane);
    harness.Draw(pane);
    REQUIRE(pane.Projection().state == Application::NetworkDebuggerState::Live);
    REQUIRE(pane.Projection().snapshot.source == source);
    REQUIRE(pane.Projection().snapshot.metrics.bytes[1][0] == 4);
    REQUIRE(pane.Projection().snapshot.connections.records[1].bytes == 4);
    harness.Click(pane, "pause");
    REQUIRE_FALSE(pane.Projection().snapshot.capturePaused);
    REQUIRE(service.Publish(source));
    harness.Draw(pane);
    REQUIRE(pane.Projection().snapshot.capturePaused);
    harness.Click(pane, "pause");
    REQUIRE(service.Publish(source));
    harness.Draw(pane);
    REQUIRE_FALSE(pane.Projection().snapshot.capturePaused);
    pane.Detach();
    harness.Draw(pane);
    REQUIRE(pane.Projection().state == Application::NetworkDebuggerState::Detached);
    (void)transport.Shutdown();
}

TEST_CASE("Net pane disabled stale and narrow localized states never present a live source", "[unit][editor][gui][network]") {
    Harness harness;
    GlobalDockNetworkPane pane;
    Application::NetworkDebuggerService disabled;
    REQUIRE(disabled.Begin(17, 6, false));
    REQUIRE(disabled.Publish(disabled.Producer().Source()));
    pane.Attach(&disabled, &disabled);
    harness.Draw(pane);
    harness.Draw(pane);
    REQUIRE(pane.Projection().state == Application::NetworkDebuggerState::Disabled);
    harness.Click(pane, "pause");
    REQUIRE(disabled.Publish(disabled.Producer().Source()));
    REQUIRE_FALSE(disabled.Query().snapshot.capturePaused);
    Application::NetworkDebuggerService stale{std::chrono::nanoseconds{0}};
    REQUIRE(stale.Begin(18, 7, true));
    REQUIRE(stale.Publish(stale.Producer().Source()));
    pane.Attach(&stale, &stale);
    harness.Draw(pane);
    REQUIRE(pane.Projection().state == Application::NetworkDebuggerState::Stale);
    harness.Click(pane, "pause");
    REQUIRE(stale.Publish(stale.Producer().Source()));
    REQUIRE_FALSE(stale.Query().snapshot.capturePaused);
    REQUIRE(harness.localization.Prepare(LocaleTag{"tr-TR"}));
    REQUIRE(harness.localization.ActivatePrepared());
    harness.Draw(pane, 180);
    harness.Draw(pane, 180);
    REQUIRE(harness.Toolbar());
    REQUIRE(harness.Toolbar()->ScrollMax.x > 0);
    REQUIRE(harness.Toolbar()->Size.x <= 180);
    const auto metrics = ResolveGlobalDockPaneMetrics();
    REQUIRE(harness.Toolbar()->DC.CursorStartPos.x >= harness.Toolbar()->Pos.x + metrics.contentPadding - 0.1F);
    const float topPadding = (metrics.toolbarHeight - metrics.controlHeight) * 0.5F;
    REQUIRE(topPadding > 0.0F);
    REQUIRE(harness.Toolbar()->DC.CursorStartPos.y == harness.Toolbar()->Pos.y + topPadding);
    REQUIRE(pane.Projection().state == Application::NetworkDebuggerState::Stale);
    for (auto state : {Application::NetworkDebuggerState::Detached, Application::NetworkDebuggerState::Disabled,
                       Application::NetworkDebuggerState::Stale, Application::NetworkDebuggerState::Live})
        REQUIRE_FALSE(harness.localization.Get("editor", GlobalDockNetworkPane::StateKey(state)).starts_with("[missing:"));
    stale.Producer().Detach();
    harness.Draw(pane, 180);
    REQUIRE(pane.Projection().state == Application::NetworkDebuggerState::Detached);
}

TEST_CASE("Prediction timing separates unavailable and stale estimates from measured ticks", "[unit][editor][gui][network]") {
    Harness harness;
    GlobalDockNetworkPane pane;
    Application::NetworkDebuggerService service;
    REQUIRE(service.Begin(7, 8, true));
    auto &producer = service.Producer();
    const auto source = producer.Source();
    REQUIRE(service.Publish(source));
    pane.Attach(&service, nullptr);
    harness.Draw(pane);
    harness.Draw(pane);
    harness.Click(pane, "prediction");
    CHECK(harness.visibleText.find("No measured evidence") != std::string::npos);
    CHECK(harness.visibleText.find("Records: 0") == std::string::npos);
    bool mapped = false;
    bool stale = false;
    SECTION("An absent mapping does not publish an invented sample age") {}
    SECTION("A stale projection keeps the measured age but hides the obsolete server estimate") {
        mapped = true;
        stale = true;
    }
    SECTION("A measured mapping preserves a genuine zero sample age") {
        mapped = true;
    }
    REQUIRE(producer.Observe(source, Network::NetworkPredictionRecord{42, 987654, stale ? 19U : 0U, mapped, stale}));
    REQUIRE(service.Publish(source));
    harness.Draw(pane);
    harness.Draw(pane);
    harness.SelectLastRow(pane);
    INFO(harness.visibleText);
    CHECK(harness.visibleText.find("Peer session generation: No measured evidence") != std::string::npos);
    CHECK(harness.visibleText.find("Clock epoch: No measured evidence") != std::string::npos);
    CHECK(harness.visibleText.find("Local tick: 42") != std::string::npos);
    CHECK((harness.visibleText.find("987654") != std::string::npos) == (mapped && !stale));
    CHECK((harness.visibleText.find("Sample age (ticks): 0") != std::string::npos) == (mapped && !stale));
    if (stale) {
        CHECK(harness.visibleText.find("Stale mapping") != std::string::npos);
        CHECK(harness.visibleText.find("Sample age (ticks): 19") != std::string::npos);
    }
    REQUIRE(harness.localization.Prepare(LocaleTag{"tr-TR"}));
    REQUIRE(harness.localization.ActivatePrepared());
    harness.Draw(pane, 180);
    CHECK(harness.Toolbar()->ScrollMax.x > 0);
    CHECK(harness.visibleText.find("[missing:") == std::string::npos);
}

TEST_CASE("Timing selection retains the original clock across session replacement", "[unit][editor][gui][network]") {
    Harness harness;
    GlobalDockNetworkPane pane;
    Application::NetworkDebuggerService service;
    REQUIRE(service.Begin(7, 8, true));
    auto &producer = service.Producer();
    const auto source = producer.Source();
    const auto link = Network::ConnectionHandle::Create(3, 5).Value();
    REQUIRE(producer.Observe(source, Network::NetworkPredictionRecord{42, 123, 1, true, false, link, 73, 4}));
    REQUIRE(service.Publish(source));
    pane.Attach(&service, nullptr);
    harness.Draw(pane);
    harness.Draw(pane);
    harness.Click(pane, "prediction");
    harness.SelectLastRow(pane);
    CHECK(harness.visibleText.find("3:5") != std::string::npos);
    CHECK(harness.visibleText.find("Peer session generation: 73") != std::string::npos);
    CHECK(harness.visibleText.find("Clock epoch: 4") != std::string::npos);

    REQUIRE(producer.Observe(source, Network::NetworkPredictionRecord{42, 123, 1, true, false, link, 74, 5}));
    REQUIRE(service.Publish(source));
    harness.Draw(pane);
    CHECK(harness.visibleText.find("Peer session generation 74") != std::string::npos);
    CHECK(harness.visibleText.find("Peer session generation: 73") != std::string::npos);
    REQUIRE(harness.localization.Prepare(LocaleTag{"tr-TR"}));
    REQUIRE(harness.localization.ActivatePrepared());
    harness.Draw(pane);
    CHECK(harness.visibleText.find("Eş oturum nesli: 73") != std::string::npos);
    CHECK(harness.visibleText.find("Saat dönemi: 4") != std::string::npos);
    harness.Draw(pane, 180);
    CHECK(harness.visibleText.find("[missing:") == std::string::npos);
}

TEST_CASE("Budget and divergence views follow exact source and locale", "[unit][editor][gui][network]") {
    using namespace Horo::Network;
    Harness harness;
    GlobalDockNetworkPane pane;
    Application::NetworkDebuggerService service;
    REQUIRE(service.Begin(17, 6, true));
    auto &producer = service.Producer();
    const auto source = producer.Source();
    const auto session = NetworkSessionGeneration::Create(6).Value();
    const auto object = NetworkObjectId::Create(ReplicationAuthorityEpoch::Create(55).Value(), 456, 2).Value();
    REQUIRE(producer.Observe(source, NetworkScheduleRecord{session, NetworkPeerId::Create(9).Value(), object, 123, 45, 6, 2, 7,
                                                           NetworkBudgetOutcome::Fields}));
    REQUIRE(producer.Observe(source, NetworkPredictionDivergence{{123, FieldId::Create(4).Value(), NetworkPredictionCategory::Gameplay,
                                                                  Sha256Digest{{1}}, Sha256Digest{{2}}, 73569},
                                                                 session,
                                                                 object,
                                                                 ReplicationRoleRevision::Create(1).Value(),
                                                                 ReplicationSchemaId::Create(3).Value(),
                                                                 {1, 0},
                                                                 7,
                                                                 10,
                                                                 12,
                                                                 122}));
    REQUIRE(producer.Observe(source, NetworkInterestRecord{3, 1, 0, session, NetworkPeerId::Create(9).Value(), object, 123,
                                                           NetworkInterestOutcome::Group}));
    REQUIRE(service.Publish(source));
    pane.Attach(&service, nullptr);
    harness.Draw(pane);
    harness.Draw(pane);
    harness.Click(pane, "interest");
    CHECK(harness.visibleText.find("Shared group") != std::string::npos);
    harness.Click(pane, "budget");
    INFO(harness.visibleText);
    CHECK(harness.visibleText.find("55:456:2") != std::string::npos);
    CHECK(harness.visibleText.find("Field limit") != std::string::npos);
    REQUIRE(harness.localization.Prepare(LocaleTag{"tr-TR"}));
    REQUIRE(harness.localization.ActivatePrepared());
    harness.Draw(pane);
    CHECK(harness.visibleText.find("Alan sınırı") != std::string::npos);
    harness.Click(pane, "divergence");
    CHECK(harness.visibleText.find("73569") != std::string::npos);
    CHECK(harness.visibleText.find("10–12") != std::string::npos);
    CHECK(harness.visibleText.find("Oynanış") != std::string::npos);
    harness.SelectLastRow(pane);
    CHECK(harness.visibleText.find("Durum kategorisi: Oynanış") != std::string::npos);
    const auto unavailable = harness.localization.Get("editor", "workspace.global_dock.network.unavailable");
    CHECK(harness.visibleText.find("Alıcı: " + unavailable) != std::string::npos);
    CHECK(harness.visibleText.find("sha256:") == std::string::npos);
    const auto &published = pane.Projection().snapshot;
    REQUIRE(published.firstDivergence);
    auto later = *published.firstDivergence;
    later.comparison.correctionMicrounits = 16;
    later.recipient = NetworkPeerId::Create(98416).Value();
    for (std::size_t index = 0; index < published.divergence.records.size(); ++index) {
        ++later.comparison.tick;
        ++later.lastSequence;
        later.firstSequence = later.lastSequence;
        REQUIRE(producer.Observe(source, later));
    }
    REQUIRE(service.Publish(source));
    harness.Draw(pane);
    REQUIRE(pane.Projection().snapshot.divergence.dropped == 1);
    CHECK(harness.visibleText.find("İlk sapma") != std::string::npos);
    CHECK(harness.visibleText.find("Alıcı 98416") != std::string::npos);
    CHECK(harness.visibleText.find("73569") != std::string::npos);
    harness.Draw(pane, 180);
    REQUIRE(harness.Toolbar()->ScrollMax.x > 0);
    harness.Draw(pane);
    auto *root = ImGui::FindWindowByName("Network test");
    REQUIRE(root);
    ImGui::ActivateItemByID(root->GetID("##NetworkSearch"));
    harness.Draw(pane);
    ImGui::GetIO().AddInputCharactersUTF8("98416");
    harness.Draw(pane);
    harness.Draw(pane);
    CHECK(harness.visibleText.find("Alıcı 98416") != std::string::npos);
    CHECK(harness.visibleText.find("İlk sapma") == std::string::npos);
    producer.Detach();
    REQUIRE(service.Begin(18, 7, true));
    REQUIRE(service.Publish(producer.Source()));
    harness.Draw(pane);
    CHECK(harness.visibleText.find("73569") == std::string::npos);
    CHECK(harness.visibleText.find(harness.localization.Get("editor", "workspace.global_dock.network.unavailable")) != std::string::npos);
}

TEST_CASE("Connection overview distinguishes measured values from unsupported or stale sources", "[unit][editor][gui][network]") {
    Harness harness;
    GlobalDockNetworkPane pane;
    Application::NetworkDebuggerService service;
    REQUIRE(service.Begin(14, 3, true));
    const auto source = service.Producer().Source();
    Network::NetworkMetrics metrics{source.session, true};
    REQUIRE(metrics.Publish());
    auto first = metrics.Snapshot();
    REQUIRE(service.Publish(source, &first));
    REQUIRE(metrics.RecordRttMilliseconds(52));
    REQUIRE(metrics.RecordRttMilliseconds(30));
    REQUIRE(metrics.SetQueueDepth(Network::NetworkMetricQueue::Outbound, 75));
    REQUIRE(metrics.RecordLoss(0));
    REQUIRE(metrics.RecordDrop(Network::NetworkMetricDrop::Capacity, 17));
    REQUIRE(metrics.RecordMessage(Network::NetworkMetricDirection::Sent, Network::NetworkMetricCategory::Transport, 1025));
    REQUIRE(metrics.Publish());
    auto second = metrics.Snapshot();
    REQUIRE(service.Publish(source, &second));
    pane.Attach(&service, nullptr);
    harness.Draw(pane);
    harness.Draw(pane);
    harness.Click(pane, "connections");
    INFO(harness.visibleText);
    CHECK(harness.visibleText.find("Mean RTT 41 ms") != std::string::npos);
    CHECK(harness.visibleText.find("Packet loss 0") != std::string::npos);
    CHECK(harness.visibleText.find("Send 1025") != std::string::npos);
    CHECK(harness.visibleText.find("17 / 0 / 0 / 0 / 0") != std::string::npos);
    CHECK(harness.visibleText.find(" / 75 / ") != std::string::npos);
    CHECK(harness.visibleText.find("B/s") != std::string::npos);
    CHECK(harness.visibleText.find("Recent intervals and throughput: 1") != std::string::npos);
    REQUIRE(metrics.RecordMessage(Network::NetworkMetricDirection::Received, Network::NetworkMetricCategory::Transport, 64));
    REQUIRE(metrics.RecordRttMilliseconds(43));
    REQUIRE(metrics.Publish());
    const auto third = metrics.Snapshot();
    REQUIRE(service.Publish(source, &third));
    harness.Draw(pane);
    CHECK(harness.visibleText.find("Recent intervals and throughput: 2") != std::string::npos);
    REQUIRE(harness.localization.Prepare(LocaleTag{"tr-TR"}));
    REQUIRE(harness.localization.ActivatePrepared());
    harness.Draw(pane);
    CHECK(harness.visibleText.find("Ortalama RTT 43 ms") != std::string::npos);
    CHECK(harness.visibleText.find("Son aralıklar ve aktarım hızı: 2") != std::string::npos);
    harness.Draw(pane, 180);
    REQUIRE(harness.Toolbar()->ScrollMax.x > 0);
    Application::NetworkDebuggerService disabled;
    REQUIRE(disabled.Begin(18, 5, false));
    Application::NetworkDebuggerService stale{std::chrono::nanoseconds{0}};
    REQUIRE(stale.Begin(24, 7, true));
    Network::NetworkMetrics oldMetrics{stale.Producer().Source().session, true};
    REQUIRE(oldMetrics.RecordRttMilliseconds(77));
    REQUIRE(oldMetrics.Publish());
    const auto old = oldMetrics.Snapshot();
    REQUIRE(stale.Publish(stale.Producer().Source(), &old));
    const std::array roster{GlobalDockNetworkPane::Endpoint{&service, &service}, GlobalDockNetworkPane::Endpoint{&disabled, nullptr},
                            GlobalDockNetworkPane::Endpoint{&stale, nullptr}};
    REQUIRE(pane.AttachSources(roster));
    const std::array invalid{GlobalDockNetworkPane::Endpoint{}};
    CHECK_FALSE(pane.AttachSources(invalid));
    harness.Draw(pane);
    harness.Draw(pane);
    for (const auto expected :
         {Application::NetworkDebuggerState::Disabled, Application::NetworkDebuggerState::Stale, Application::NetworkDebuggerState::Live}) {
        harness.Click(pane, "next_source");
        harness.Draw(pane);
        REQUIRE(pane.Projection().state == expected);
        CHECK(harness.visibleText.find("77 ms") == std::string::npos);
        CHECK((harness.visibleText.find("Son aralıklar ve aktarım hızı: 2") != std::string::npos) ==
              (expected == Application::NetworkDebuggerState::Live));
        CHECK((harness.visibleText.find("43 ms") != std::string::npos) == (expected == Application::NetworkDebuggerState::Live));
    }
    pane.Detach();
    harness.Draw(pane);
    CHECK(harness.visibleText.find("43 ms") == std::string::npos);
}

TEST_CASE("RPC log filters safe identities and outcomes across locale and source changes", "[unit][editor][gui][network]") {
    using namespace Horo::Network;
    Harness harness;
    Application::NetworkDebuggerService service;
    REQUIRE(service.Begin(99, 1, true));
    auto &producer = service.Producer();
    const auto source = producer.Source();
    NetworkRpcEvent event{ConnectionHandle::Create(3, 5).Value(),
                          6,
                          42,
                          NetworkPeerId::Create(15).Value(),
                          RpcDirection::ClientToAuthority,
                          DeliveryPolicy::ReliableOrdered,
                          RpcId::Create(97531).Value(),
                          NetworkObjectId::Create(ReplicationAuthorityEpoch::Create(23).Value(), 56, 9).Value(),
                          3,
                          NetworkRpcPhase::Receive,
                          NetworkRpcOutcome::Duplicate};
    REQUIRE(producer.Observe(source, event));
    event.direction = RpcDirection::AuthorityToClient;
    event.target = RpcTarget::ObjectOwner;
    event.recipient = NetworkPeerId::Create(7843).Value();
    event.phase = NetworkRpcPhase::Send;
    event.outcome = NetworkRpcOutcome::Submitted;
    REQUIRE(producer.Observe(source, event));
    event.phase = NetworkRpcPhase::Receive;
    event.id = RpcId::Create(35798).Value();
    event.outcome = NetworkRpcOutcome::Rate;
    REQUIRE(producer.Observe(source, event));
    REQUIRE(service.Publish(source));
    GlobalDockNetworkPane pane;
    pane.Attach(&service, nullptr);
    harness.Draw(pane);
    harness.Draw(pane);
    harness.Click(pane, "rpc_log");
    INFO(harness.visibleText);
    CHECK(harness.visibleText.find("Duplicate invocation") != std::string::npos);
    CHECK(harness.visibleText.find("Rate limited") != std::string::npos);
    CHECK(harness.visibleText.find("Submitted to transport") != std::string::npos);
    CHECK(harness.visibleText.find("Object owner · Recipient 7843") != std::string::npos);
    CHECK(harness.visibleText.find("Client to authority") != std::string::npos);
    CHECK(harness.visibleText.find("Reliable ordered") != std::string::npos);
    CHECK(harness.visibleText.find("23:56:9") != std::string::npos);
    REQUIRE(harness.localization.Prepare(LocaleTag{"tr-TR"}));
    REQUIRE(harness.localization.ActivatePrepared());
    harness.Draw(pane);
    CHECK(harness.visibleText.find("Yinelenen çağrı") != std::string::npos);
    CHECK(harness.visibleText.find("Taşıma katmanı kabul etti") != std::string::npos);
    CHECK(harness.visibleText.find("Nesne sahibi · Alıcı 7843") != std::string::npos);
    const auto *bar = harness.Toolbar();
    REQUIRE(bar);
    auto &io = ImGui::GetIO();
    const auto metrics = ResolveGlobalDockPaneMetrics();
    io.AddMousePosEvent(bar->Pos.x + metrics.contentPadding + 32, bar->Pos.y + bar->Size.y + metrics.toolbarHeight * 0.5F);
    io.AddMouseButtonEvent(0, true);
    harness.Draw(pane);
    io.AddMouseButtonEvent(0, false);
    harness.Draw(pane);
    io.AddInputCharactersUTF8("97531");
    harness.Draw(pane);
    harness.Draw(pane);
    CHECK(harness.visibleText.find("Yinelenen çağrı") != std::string::npos);
    CHECK(harness.visibleText.find("35798") == std::string::npos);
    harness.Draw(pane, 180);
    REQUIRE(harness.Toolbar()->ScrollMax.x > 0);
    REQUIRE(service.Begin(100, 2, false));
    REQUIRE(service.Publish(producer.Source()));
    harness.Draw(pane);
    CHECK(harness.visibleText.find("Yinelenen çağrı") == std::string::npos);
    CHECK(pane.Projection().state == Application::NetworkDebuggerState::Disabled);
}

TEST_CASE("Preview chips submit only against the authorized live application source", "[unit][editor][gui][network]") {
    struct Preview final : Application::INetworkPreviewControl {
        Application::NetworkPreviewStatus status;
        std::uint64_t revision{};
        std::uint64_t submissions{};

        Application::NetworkPreviewStatus Status() const override {
            return status;
        }

        bool Submit(Network::NetworkDiagnosticSource source, std::uint64_t stamp, Application::NetworkPreviewAction action) override {
            CHECK(source == status.source);
            using enum Application::NetworkPreviewAction;
            constexpr std::array expected{Clear, LagSpike, PauseTraffic};
            REQUIRE(submissions < expected.size());
            CHECK(action == expected[submissions]);
            status.pending = true;
            status.audit.records[0] = {stamp, action, Application::NetworkPreviewOutcome::Queued};
            status.audit.size = 1;
            revision = stamp;
            ++submissions;
            return true;
        }
    } preview;

    Harness harness;
    GlobalDockNetworkPane pane;
    Application::NetworkDebuggerService service;
    REQUIRE(service.Begin(7, 8, true, Network::NetworkDiagnosticProvider::Deterministic));
    preview.status.source = service.Producer().Source();
    preview.status.connection = Network::ConnectionHandle::Create(0, 1).Value();
    REQUIRE(service.Publish(preview.status.source));
    const std::array endpoints{GlobalDockNetworkPane::Endpoint{&service, nullptr, &preview}};
    REQUIRE(pane.AttachSources(endpoints));
    harness.Draw(pane);
    harness.Draw(pane);
    harness.Click(pane, "preview.clear");
    CHECK(preview.submissions == 0);
    preview.status.enabled = true;
    const auto position = harness.ChipPosition("preview.clear");
    auto &io = ImGui::GetIO();
    io.AddMousePosEvent(position.x, position.y);
    io.AddMouseButtonEvent(0, true);
    harness.Draw(pane);
    preview.status.connection = Network::ConnectionHandle::Create(0, 2).Value();
    io.AddMouseButtonEvent(0, false);
    harness.Draw(pane);
    CHECK(preview.submissions == 0);
    harness.Click(pane, "preview.clear");
    REQUIRE(preview.submissions == 1);
    CHECK(preview.revision == service.Query().snapshot.revision);
    harness.Click(pane, "preview.clear");
    CHECK(preview.submissions == 1);
    harness.Click(pane, "connections");
    CHECK(harness.visibleText.find("Pending owner approval") != std::string::npos);
    preview.status.pending = false;
    REQUIRE(harness.localization.Prepare(LocaleTag{"tr-TR"}));
    REQUIRE(harness.localization.ActivatePrepared());
    harness.Draw(pane, 180);
    CHECK(harness.Toolbar()->ScrollMax.x > 0);
    harness.Draw(pane);
    harness.Draw(pane);
    CHECK(harness.localization.Get("editor", "workspace.global_dock.network.preview.lag_spike") == "Geçici gecikme uygula");
    harness.Click(pane, "preview.lag_spike");
    REQUIRE(preview.submissions == 2);
    preview.status.pending = false;
    CHECK(harness.localization.Get("editor", "workspace.global_dock.network.preview.pause_traffic") == "Teslimatı 3 adım duraklat");
    harness.Click(pane, "preview.pause_traffic");
    REQUIRE(preview.submissions == 3);
    preview.status.pending = false;
    REQUIRE(service.Begin(7, 9, true, Network::NetworkDiagnosticProvider::Deterministic));
    REQUIRE(service.Publish(service.Producer().Source()));
    harness.Draw(pane);
    harness.Draw(pane);
    harness.Click(pane, "preview.lag_spike");
    CHECK(preview.submissions == 3);
    pane.Detach();
}

TEST_CASE("Object inspection refreshes details by exact occurrence through row changes and reuse", "[unit][editor][gui][network]") {
    using namespace Horo::Network;
    Harness harness;
    GlobalDockNetworkPane pane;
    Application::NetworkDebuggerService service;
    REQUIRE(service.Begin(88, 5, true));
    const auto source = service.Producer().Source();
    NetworkObjectPage page;
    page.session = NetworkSessionGeneration::Create(91).Value();
    page.recipient = NetworkPeerId::Create(52).Value();
    page.mappingRevision = 1;
    page.size = page.total = 1;
    auto &item = page.records[0];
    const auto epoch = ReplicationAuthorityEpoch::Create(14).Value();
    item.object = NetworkObjectId::Create(epoch, 84, 1).Value();
    item.entityGeneration = 3;
    item.schema = ReplicationSchemaId::Create(99234).Value();
    item.version = {1, 0};
    item.role = ReplicationExecutionRole::AuthorityServer;
    item.cadence = NetworkObjectCadence::Dormant;
    item.groups = 0x40;
    item.lastUpdate = 47351;
    const auto publish = [&] {
        REQUIRE(service.Producer().Observe(source, page));
        REQUIRE(service.Publish(source));
    };
    publish();
    pane.Attach(&service, &service);
    harness.Draw(pane);
    harness.Draw(pane);
    harness.Click(pane, "objects");
    harness.Draw(pane);
    INFO(harness.visibleText);
    CHECK(harness.visibleText.find("14:84:1") != std::string::npos);
    CHECK(harness.visibleText.find("Dormant") != std::string::npos);
    CHECK(harness.visibleText.find("0x40") != std::string::npos);
    harness.SelectLastRow(pane);
    INFO(harness.visibleText);
    REQUIRE(harness.visibleText.find("Unknown descriptor") != std::string::npos);
    CHECK(harness.visibleText.find("47351") != std::string::npos);
    page.size = page.total = 2;
    ++page.mappingRevision;
    auto &moved = page.records[1];
    moved = item;
    moved.descriptorKnown = true;
    moved.fields[0] = FieldId::Create(37456).Value();
    moved.fieldCount = 1;
    moved.lastUpdate = 47352;
    item.object = NetworkObjectId::Create(epoch, 1, 1).Value();
    publish();
    REQUIRE(harness.localization.Prepare(LocaleTag{"tr-TR"}));
    REQUIRE(harness.localization.ActivatePrepared());
    harness.Draw(pane);
    CHECK(harness.visibleText.find("37456") != std::string::npos);
    CHECK(harness.visibleText.find("47352") != std::string::npos);
    CHECK(harness.visibleText.find("Uykuda") != std::string::npos);
    harness.Draw(pane, 180);
    CHECK(harness.Toolbar()->ScrollMax.x > 0);
    moved.object = moved.object.NextGeneration().Value();
    ++page.mappingRevision;
    publish();
    harness.Draw(pane);
    CHECK(harness.visibleText.find("37456") == std::string::npos);
    CHECK(harness.visibleText.find("14:84:2") != std::string::npos);
    REQUIRE(service.Publish(source));
    harness.Draw(pane);
    CHECK(harness.visibleText.find("14:84:2") == std::string::npos);
}

TEST_CASE("Object and source links revalidate the rendered mapping during activation", "[unit][editor][gui][network][object_link]") {
    using namespace Horo::Network;

    struct Host final : Application::INetworkDebuggerQuery, Application::INetworkObjectNavigation {
        Application::NetworkDebuggerProjection rendered;
        Application::NetworkDebuggerProjection current;
        bool switchOnQuery{};
        mutable unsigned queries{};
        unsigned reveals{};
        bool authored{};

        Application::NetworkDebuggerProjection Query() const override {
            return switchOnQuery && ++queries > 1 ? current : rendered;
        }

        bool Reveal(NetworkDiagnosticSource source, std::uint64_t revision, NetworkSessionGeneration session, NetworkObjectId object,
                    bool fromSource) override {
            ++reveals;
            authored = fromSource;
            CHECK(source == rendered.snapshot.source);
            CHECK(revision == rendered.snapshot.revision);
            CHECK(session == rendered.snapshot.objects.session);
            CHECK(object == rendered.snapshot.objects.records[0].object);
            return true;
        }
    } host;

    Harness harness;
    Application::NetworkDebuggerService service;
    REQUIRE(service.Begin(88, 5, true));
    const auto source = service.Producer().Source();
    NetworkObjectPage page;
    page.session = NetworkSessionGeneration::Create(91).Value();
    page.recipient = NetworkPeerId::Create(52).Value();
    page.mappingRevision = 1;
    page.size = page.total = 1;
    auto &item = page.records[0];
    item.object = NetworkObjectId::Create(ReplicationAuthorityEpoch::Create(14).Value(), 84, 1).Value();
    item.entityGeneration = 3;
    item.authoredObject = 7;
    item.schema = ReplicationSchemaId::Create(99234).Value();
    item.version = {1, 0};
    REQUIRE(service.Producer().Observe(source, page));
    REQUIRE(service.Publish(source));
    host.rendered = host.current = service.Query();
    GlobalDockNetworkPane pane;
    const std::array endpoints{GlobalDockNetworkPane::Endpoint{.query = &host, .navigation = &host}};
    REQUIRE(pane.AttachSources(endpoints));
    harness.Draw(pane);
    harness.Draw(pane);
    harness.Click(pane, "objects");
    harness.Draw(pane);
    harness.SelectLastRow(pane);
    auto *details = harness.Details();
    REQUIRE(details);
    bool allowed = false;
    bool authored = false;
    auto &next = host.current.snapshot;
    SECTION("live entity") {
        allowed = true;
    }
    SECTION("live authored source") {
        allowed = authored = true;
    }
    SECTION("disabled") {
        host.current.state = Application::NetworkDebuggerState::Disabled;
    }
    SECTION("expired publication") {
        host.current.state = Application::NetworkDebuggerState::Stale;
    }
    SECTION("new scene") {
        ++next.source.sceneGeneration;
    }
    SECTION("new publication") {
        ++next.revision;
    }
    SECTION("different recipient") {
        next.objects.recipient = NetworkPeerId::Create(53).Value();
    }
    SECTION("different mapping") {
        ++next.objects.mappingRevision;
    }
    SECTION("reused entity") {
        ++next.objects.records[0].entityGeneration;
    }
    SECTION("replaced occurrence") {
        next.objects.records[0].object = item.object.NextGeneration().Value();
    }
    SECTION("withdrawn authored source") {
        authored = true;
        next.objects.records[0].authoredObject = 0;
    }
    SECTION("page removed") {
        next.objects = {};
    }

    host.switchOnQuery = true;
    ImGui::ActivateItemByID(details->GetID(authored ? "objects.source" : "objects.entity"));
    harness.Draw(pane);
    CHECK(host.reveals == (allowed ? 1 : 0));
    if (allowed)
        CHECK(host.authored == authored);
}

TEST_CASE("RPC source navigation requires the selected live redacted occurrence", "[unit][editor][gui][network][rpc_source]") {
    using namespace Horo::Network;

    struct Navigation final : Application::INetworkRpcNavigation {
        std::optional<Application::NetworkRpcSelection> selected;

        bool Reveal(const Application::NetworkRpcSelection &selection) override {
            selected = selection;
            return true;
        }
    } navigation;

    struct QuerySource final : Application::INetworkDebuggerQuery {
        Application::NetworkDebuggerProjection live;
        mutable unsigned queries{};
        bool replaceOnClick{};

        Application::NetworkDebuggerProjection Query() const override {
            auto result = live;
            if (replaceOnClick && ++queries > 1)
                ++result.snapshot.source.sceneGeneration;
            return result;
        }
    } query;

    Harness harness;
    Application::NetworkDebuggerService service;
    REQUIRE(service.Begin(42, 1, true));
    const auto source = service.Producer().Source();
    NetworkRpcEvent event{ConnectionHandle::Create(3, 5).Value(),
                          6,
                          42,
                          NetworkPeerId::Create(15).Value(),
                          RpcDirection::ClientToAuthority,
                          DeliveryPolicy::ReliableOrdered,
                          RpcId::Create(81).Value(),
                          NetworkObjectId::Create(ReplicationAuthorityEpoch::Create(23).Value(), 56, 9).Value(),
                          3,
                          NetworkRpcPhase::Receive,
                          NetworkRpcOutcome::Duplicate};
    bool expected = false;
    bool stale = false;
    bool authorized = true;
    SECTION("localized duplicate") {
        REQUIRE(harness.localization.Prepare(LocaleTag{"tr-TR"}));
        REQUIRE(harness.localization.ActivatePrepared());
        expected = true;
    }
    SECTION("rate limit after decoding") {
        event.outcome = NetworkRpcOutcome::Rate;
        expected = true;
    }
    SECTION("permission denial") {
        event.outcome = NetworkRpcOutcome::Permission;
        expected = true;
    }
    SECTION("unavailable target") {
        event.outcome = NetworkRpcOutcome::Target;
        expected = true;
    }
    SECTION("early rejection has no decoded identity") {
        event.id = {};
        event.object = {};
        event.invocation = 0;
        event.outcome = NetworkRpcOutcome::Rate;
    }
    SECTION("invalid payload") {
        event.outcome = NetworkRpcOutcome::Invalid;
    }
    SECTION("no capability") {
        authorized = false;
    }
    SECTION("old revision") {
        stale = true;
    }
    bool replaceOnClick = false;
    SECTION("scene replacement during activation") {
        replaceOnClick = true;
    }
    REQUIRE(service.Producer().Observe(source, event));
    REQUIRE(service.Publish(source));
    GlobalDockNetworkPane pane;
    query.live = service.Query();
    REQUIRE_FALSE(harness.localization.Get("editor", "workspace.global_dock.network.call.source").starts_with("[missing:"));
    const std::array endpoints{GlobalDockNetworkPane::Endpoint{.query = &query, .rpcNavigation = authorized ? &navigation : nullptr}};
    REQUIRE(pane.AttachSources(endpoints));
    harness.Draw(pane);
    harness.Draw(pane);
    harness.Click(pane, "rpc_log");
    harness.Draw(pane);
    harness.SelectLastRow(pane);
    auto *details = harness.Details();
    REQUIRE(details);
    REQUIRE_FALSE(navigation.selected);
    if (stale)
        ++query.live.snapshot.revision;
    query.replaceOnClick = replaceOnClick;
    ImGui::ActivateItemByID(details->GetID("NetworkRpcSource"));
    harness.Draw(pane);
    if (replaceOnClick)
        REQUIRE(query.queries == 2);
    REQUIRE(navigation.selected.has_value() == expected);
    if (expected) {
        const auto &selected = *navigation.selected;
        CHECK(selected.source == source);
        CHECK(selected.revision == pane.Projection().snapshot.revision);
        CHECK(selected.ordinal == 1);
        CHECK(selected.event.id == event.id);
        CHECK(selected.event.object == event.object);
        CHECK(selected.event.connection == event.connection);
        CHECK(selected.event.peerSessionGeneration == event.peerSessionGeneration);
        CHECK(selected.event.invocation == event.invocation);
        CHECK(selected.event.outcome == event.outcome);
        REQUIRE(selected.Matches(query.live));
        auto &record = query.live.snapshot.rpcEvents.records[0];
        record.target = RpcTarget::Authority;
        CHECK_FALSE(selected.Matches(query.live));
        record.target = selected.event.target;
        auto impossible = selected;
        impossible.event.phase = record.phase = NetworkRpcPhase::Retired;
        CHECK_FALSE(impossible.Matches(query.live));
        record.phase = selected.event.phase;
        query.live.state = Application::NetworkDebuggerState::Disabled;
        CHECK_FALSE(selected.Matches(query.live));
        query.live.state = Application::NetworkDebuggerState::Stale;
        CHECK_FALSE(selected.Matches(query.live));
        query.live.state = Application::NetworkDebuggerState::Live;
        ++query.live.snapshot.rpcEvents.records[0].invocation;
        CHECK_FALSE(selected.Matches(query.live));
    }
    harness.Draw(pane, 180);
    CHECK(harness.Toolbar()->ScrollMax.x > 0);
    pane.Detach();
    harness.Draw(pane);
    CHECK_FALSE(details->Active);
}

TEST_CASE("Localized stale evidence keeps keyboard search usable in narrow high DPI panes", "[unit][editor][gui][network][net_ux]") {
    Harness harness;
    REQUIRE(harness.localization.Prepare(LocaleTag{"tr-TR"}));
    REQUIRE(harness.localization.ActivatePrepared());
    Application::NetworkDebuggerService service{std::chrono::nanoseconds{0}};
    REQUIRE(service.Begin(55, 1, true));
    const auto source = service.Producer().Source();
    REQUIRE(service.Publish(source));
    GlobalDockNetworkPane pane;
    pane.Attach(&service, &service);
    auto &io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    Theme::ApplyUiScale(100, 2.0F);
    io.DisplayFramebufferScale = {2, 2};
    harness.Draw(pane, 220);
    harness.Draw(pane, 220);
    auto *root = ImGui::FindWindowByName("Network test");
    REQUIRE(root);
    const auto id = root->GetID("##NetworkSearch");
    ImGui::ActivateItemByID(id);
    harness.Draw(pane, 220);
    REQUIRE(ImGui::GetActiveID() == id);
    io.AddInputCharactersUTF8("123");
    harness.Draw(pane, 220);
    const auto *state = ImGui::GetInputTextState(id);
    REQUIRE(state);
    CHECK(std::string_view(state->TextA.Data) == "123");
    CHECK(state->Scroll.x == 0);
    CHECK(pane.Projection().state == Application::NetworkDebuggerState::Stale);
    io.AddKeyEvent(ImGuiKey_Escape, true);
    harness.Draw(pane, 220);
    io.AddKeyEvent(ImGuiKey_Escape, false);
    harness.Draw(pane, 220);
    CHECK(ImGui::GetActiveID() != id);
    Theme::ApplyUiScale(100, 1.0F);
}

TEST_CASE("Capture overflow and clear follow owner publication and source replacement", "[unit][editor][gui][network][net_ux]") {
    using namespace Horo::Network;
    Harness harness;
    Application::NetworkDebuggerService service;
    REQUIRE(service.Begin(55, 1, true));
    const auto source = service.Producer().Source();
    const auto connection = ConnectionHandle::Create(0, 1).Value();
    for (std::uint64_t amount = 1; amount <= 259; ++amount)
        REQUIRE(service.Producer().Observe(source, NetworkConnectionRecord{connection, NetworkTransportEventKind::PacketReceived, amount}));
    REQUIRE(service.Publish(source));
    GlobalDockNetworkPane pane;
    pane.Attach(&service, &service);
    harness.Draw(pane);
    harness.Draw(pane);
    CHECK(harness.visibleText.find("Dropped: 3") != std::string::npos);
    REQUIRE(pane.Projection().snapshot.capture.size == 256);
    CHECK(pane.Projection().snapshot.capture.records.back().amount == 256);
    REQUIRE(harness.Toolbar());
    const auto scope = std::format("{}/{}/{}/{}", source.process, source.session, source.scene, source.sceneGeneration);
    const auto clear = ImHashStr("NetworkClear", 0, harness.Toolbar()->GetID(scope.c_str()));
    ImGui::ActivateItemByID(ImHashStr("##chip", 0, clear));
    harness.Draw(pane);
    CHECK(pane.Projection().snapshot.capture.size == 256);
    REQUIRE(service.Publish(source));
    harness.Draw(pane);
    CHECK(pane.Projection().snapshot.capture.size == 0);
    CHECK(pane.Projection().snapshot.capture.dropped == 0);
    REQUIRE(service.Begin(56, 2, false));
    REQUIRE(service.Publish(service.Producer().Source()));
    harness.Draw(pane);
    CHECK(pane.Projection().state == Application::NetworkDebuggerState::Disabled);
    CHECK(harness.visibleText.find("Dropped: 3") == std::string::npos);
}

TEST_CASE("Connection selection observes a clear from another reader even when it misses the empty publication",
          "[unit][editor][gui][network]") {
    using namespace Horo::Network;
    Harness harness;
    Application::NetworkDebuggerService service;
    REQUIRE(service.Begin(41, 2, true));
    const auto source = service.Producer().Source();
    const auto connection = ConnectionHandle::Create(0, 1).Value();
    const auto publishPacket = [&](std::uint64_t bytes) {
        REQUIRE(service.Producer().Observe(source, NetworkConnectionRecord{connection, NetworkTransportEventKind::PacketReceived, bytes}));
        REQUIRE(service.Publish(source));
    };
    publishPacket(145);
    GlobalDockNetworkPane pane;
    pane.Attach(&service, nullptr);
    harness.Draw(pane);
    harness.Draw(pane);
    harness.Click(pane, "connections");
    harness.Draw(pane);
    harness.SelectLastRow(pane);
    REQUIRE(harness.visibleText.find("Bytes: 145") != std::string::npos);
    publishPacket(154);
    harness.Draw(pane);
    CHECK(harness.visibleText.find("Bytes: 145") != std::string::npos);
    REQUIRE(service.Request(source, service.Query().snapshot.revision, NetworkCaptureAction::Clear));
    harness.Draw(pane);
    CHECK(harness.visibleText.find("Bytes: 145") != std::string::npos);
    REQUIRE(service.Publish(source));
    publishPacket(461);
    harness.Draw(pane);
    REQUIRE(pane.Projection().snapshot.connections.size == 1);
    CHECK(pane.Projection().snapshot.connections.records[0].bytes == 461);
    CHECK(harness.visibleText.find("Record Details") == std::string::npos);
    CHECK(harness.visibleText.find("Bytes: 145") == std::string::npos);

    harness.Draw(pane);
    harness.SelectLastRow(pane);
    REQUIRE(harness.visibleText.find("Bytes: 461") != std::string::npos);
    REQUIRE(harness.visibleText.find("Record Details") != std::string::npos);
    service.Producer().Detach();
    harness.Draw(pane);
    CHECK(pane.Projection().state == Application::NetworkDebuggerState::Detached);
    CHECK(harness.visibleText.find("Record Details") == std::string::npos);
    CHECK(pane.Projection().snapshot.connections.size == 1);
}

TEST_CASE("Connection details distinguish transport measurements from session admission", "[unit][editor][gui][network]") {
    using namespace Horo::Network;
    Harness harness;
    Application::NetworkDebuggerService service;
    REQUIRE(service.Begin(22, 8, true));
    const auto source = service.Producer().Source();
    NetworkConnectionRecord record{ConnectionHandle::Create(2, 1).Value(), NetworkTransportEventKind::Connected};
    const char *admission = "No measured evidence";
    const char *bytes = "No measured evidence";
    SECTION("empty packet") {
        record.event = NetworkTransportEventKind::PacketReceived;
        bytes = "0";
    }
    SECTION("transport connected") {}
    SECTION("session negotiating") {
        record.peerSessionGeneration = 3;
        admission = "No";
    }
    REQUIRE(service.Producer().Observe(source, record));
    REQUIRE(service.Publish(source));
    GlobalDockNetworkPane pane;
    pane.Attach(&service, nullptr);
    harness.Draw(pane);
    harness.Draw(pane);
    harness.Click(pane, "connections");
    harness.Draw(pane);
    harness.SelectLastRow(pane);
    REQUIRE(harness.visibleText.find("Record Details") != std::string::npos);
    CHECK(harness.visibleText.find(std::string{"Gameplay admitted: "} + admission + "\n") != std::string::npos);
    CHECK(harness.visibleText.find(std::string{"Bytes: "} + bytes) != std::string::npos);
    CHECK(harness.visibleText.find("not admitted") == std::string::npos);
}

TEST_CASE("A held capture button cannot cross a source or permission change", "[unit][editor][gui][network][net_ux]") {
    Harness harness;
    Application::NetworkDebuggerService service;
    GlobalDockNetworkPane pane;
    REQUIRE(service.Begin(55, 1, true));
    REQUIRE(service.Publish(service.Producer().Source()));
    pane.Attach(&service, &service);
    bool replaced{};
    bool granted{};
    SECTION("same position on a new session") {
        replaced = true;
    }
    SECTION("permission granted during a disabled press") {
        pane.Attach(&service, nullptr);
        granted = true;
    }
    SECTION("regular publications keep the current gesture") {}
    harness.Draw(pane);
    harness.Draw(pane);
    auto &io = ImGui::GetIO();
    const auto position = harness.ChipPosition("pause");
    io.AddMousePosEvent(position.x, position.y);
    io.AddMouseButtonEvent(0, true);
    harness.Draw(pane);
    if (replaced)
        REQUIRE(service.Begin(55, 2, true));
    if (granted)
        pane.Attach(&service, &service);
    const auto source = service.Producer().Source();
    REQUIRE(service.Publish(source));
    io.AddMouseButtonEvent(0, false);
    harness.Draw(pane);
    REQUIRE(service.Publish(source));
    harness.Draw(pane);
    CHECK(pane.Projection().snapshot.capturePaused == (!replaced && !granted));
}
