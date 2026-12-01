#include "Horo/Editor/EditorConfiguration.h"
#include "Horo/Editor/EditorMicrophoneControls.h"
#include "Horo/Editor/EditorMicrophoneMonitorSettings.h"
#include "Horo/Editor/EditorSettingsEvents.h"
#include "Horo/Editor/EditorSettingsService.h"
#include "Horo/Editor/EditorSettingsStore.h"
#include "Horo/Editor/SettingsModal.h"
#include "Horo/Extensions/ExtensionInventory.h"
#include "Horo/Gameplay/GameplayAccessibility.h"
#include "editor/modals/settings/SettingsModalInternal.h"
#include "editor/update/UpdateExperienceSession.h"
#include "helpers/editor_ui/HeadlessEditorGuiFixture.h"
#include "support/editor/SettingsPresentationFixture.h"

#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <filesystem>
#include <stdexcept>
#include <thread>

namespace {
    using Horo::Editor::Tests::SettingsPresentationFixture;

    /** @brief Synthetic permission host reports captured level evidence without a device or PCM. */
    struct MicrophoneLevelFixture final : Horo::Editor::IEditorMicrophonePermission {
        Horo::Editor::EditorMicrophoneTestStatus state{Horo::Editor::EditorMicrophoneTestStatus::Idle};
        mutable unsigned levelReads{};

        Horo::Editor::EditorMicrophonePermissionStatus Status() override {
            return Horo::Editor::EditorMicrophonePermissionStatus::Granted;
        }

        void Request() override {
            // Permission is already granted by the fixture.
        }

        void ScanInputs() noexcept override {
            // The meter does not depend on an input catalog.
        }

        std::span<const std::string> Inputs() const noexcept override {
            return {};
        }

        void StartTest(std::size_t) noexcept override {
            state = Horo::Editor::EditorMicrophoneTestStatus::Starting;
        }

        void StopTest() noexcept override {
            state = Horo::Editor::EditorMicrophoneTestStatus::Idle;
        }

        void AdvanceTest(bool) noexcept override {
            // The test advances capture evidence explicitly between draws.
        }

        Horo::Editor::EditorMicrophoneTestStatus TestStatus() const noexcept override {
            return state;
        }

        float TestPeakLevel() const noexcept override {
            ++levelReads;
            return 0.75F;
        }
    };

    /** @brief Supplies deterministic device labels while the headless test draws the real Settings controls. */
    struct MonitorControlsFixture final : Horo::Editor::IEditorMicrophoneMonitor {
        using Status = Horo::Editor::EditorMicrophoneMonitorStatus;
        using Option = Horo::Editor::EditorMicrophoneMonitorOption;
        Status state{Status::Ready};
        const std::array<Option, 1> input{{{1, "Test microphone"}}};
        const std::array<Option, 1> output{{{2, "Private headphones"}}};
        mutable unsigned outputReads{};

        bool CanConfigure() const noexcept override {
            return state == Status::Ready;
        }
        void Scan() noexcept override {
            state = Status::Scanning;
        }
        std::span<const Option> InputOptions() const noexcept override {
            return input;
        }
        std::span<const Option> OutputOptions() const noexcept override {
            ++outputReads;
            return output;
        }
        void StartListening(std::size_t, std::size_t, bool) noexcept override {
            state = Status::Starting;
        }
        void StopListening() noexcept override {
            state = Status::Stopping;
        }
        Status MonitorStatus() const noexcept override {
            return state;
        }
    };

    /** @brief Restores the shared theme after each generated presentation case. */
    struct RestoreTheme {
        ~RestoreTheme() {
            Horo::Editor::Theme::SelectThemeByIndex(0);
        }
    };

    /** @brief Checks all color channels so native and token regressions remain visible. */
    void CheckColor(const ImVec4 &actual, const ImVec4 &expected) {
        CHECK(actual.x == expected.x);
        CHECK(actual.y == expected.y);
        CHECK(actual.z == expected.z);
        CHECK(actual.w == expected.w);
    }

    /** @brief Verifies both presentation layers against their committed theme. */
    void CheckRestoredTheme(const int expectedTheme, const ImVec4 &expectedNative, const ImVec4 &expectedTokens) {
        CHECK(Horo::Editor::Theme::GetActiveThemeIndex() == expectedTheme);
        CheckColor(ImGui::GetStyle().Colors[ImGuiCol_WindowBg], expectedNative);
        CheckColor(Horo::Editor::Theme::GetActiveTokens().colors.surfaceRoot, expectedTokens);
    }

    /** @brief Draws the modal through its normal frame lifecycle. */
    void DrawModalFrame(SettingsPresentationFixture &fixture) {
        fixture.gui.imgui.BeginFrame();
        static_cast<void>(fixture.modal.Draw());
        fixture.gui.imgui.EndFrame();
    }

    /** @brief Advances the committed theme while the modal retains its older preview. */
    void CommitExternalTheme(SettingsPresentationFixture &fixture, const Horo::SettingKey &key) {
        Horo::ConfigurationDraft external{.baseRevision = 0, .source = Horo::ConfigurationSource::User};
        external.proposedValues.emplace(key, std::string{"midnight"});
        REQUIRE(fixture.configuration.Commit(external).HasValue());
    }

    void DrawPluginWhiteBoxFrame(SettingsPresentationFixture &fixture, const int selectedPlugin, const int detailTab) {
        using namespace Horo::Editor::SettingsModalInternal;

        auto &state = fixture.modal.Draft();
        state.selectedPlugin = selectedPlugin;
        state.pluginDetailTab[static_cast<std::size_t>(selectedPlugin)] = detailTab;
        fixture.gui.imgui.BeginFrame();
        ImGui::SetNextWindowSize({1200.0F, 760.0F}, ImGuiCond_Always);
        ImGui::Begin("SettingsPluginPresentation", nullptr, ImGuiWindowFlags_NoSavedSettings);
        DrawPluginList(state, fixture.gui.context, 520.0F);
        ImGui::Dummy({0.0F, 12.0F});
        DrawPluginDetailPanel(state, fixture.gui.context, 680.0F, true);
        ImGui::End();
        fixture.gui.imgui.EndFrame();
    }

    class PresentationUpdateBackend final : public Horo::Editor::IEditorUpdateBackend {
    public:
        bool offerAvailable{true};
        bool restartRequired{true};
        std::string releaseNotes{"Release notes"};
        std::vector<std::string> compatibilityImpacts{"Project format changes"};
        std::atomic<bool> *checkStarted{};
        std::atomic<bool> *releaseCheck{};

        Horo::Result<std::optional<Horo::Editor::EditorUpdateOffer>> Check(const Horo::Editor::EditorUpdateChannel &,
                                                                           Horo::CancellationToken) override {
            if (checkStarted)
                checkStarted->store(true);
            if (releaseCheck) {
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{2};
                while (!releaseCheck->load() && std::chrono::steady_clock::now() < deadline)
                    std::this_thread::yield();
            }
            if (!offerAvailable)
                return Horo::Result<std::optional<Horo::Editor::EditorUpdateOffer>>::Success(std::nullopt);
            return Horo::Result<std::optional<Horo::Editor::EditorUpdateOffer>>::Success(
                Horo::Editor::EditorUpdateOffer{"0.4.2", releaseNotes, compatibilityImpacts, restartRequired});
        }

        Horo::Result<void> Prepare(
            const Horo::Editor::EditorUpdateOffer &, Horo::CancellationToken,
            const std::function<void(Horo::Editor::EditorUpdatePhase, std::uint64_t, std::uint64_t)> &progress) override {
            progress(Horo::Editor::EditorUpdatePhase::Verifying, 10U, 10U);
            return Horo::Result<void>::Success();
        }

        Horo::Result<void> Activate(Horo::CancellationToken) override {
            return Horo::Result<void>::Success();
        }

        Horo::Result<void> Rollback(Horo::CancellationToken) override {
            return Horo::Result<void>::Success();
        }
    };

    void WaitForUpdatePhase(Horo::Editor::UpdateExperienceSession &session, const Horo::Editor::EditorUpdatePhase phase) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{2};
        while (std::chrono::steady_clock::now() < deadline) {
            session.Poll();
            if (session.Snapshot().phase == phase)
                return;
            std::this_thread::yield();
        }
        FAIL("Update presentation session did not reach expected phase");
    }

    void ConfirmUpdateHostOutcome(Horo::Editor::UpdateExperienceSession &session, const Horo::Editor::EditorUpdatePhase outcome) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{2};
        while (std::chrono::steady_clock::now() < deadline) {
            session.Poll();
            if (session.ReportVerifiedHostOutcome(outcome))
                return;
            std::this_thread::yield();
        }
        FAIL("Update presentation handoff did not complete before host confirmation");
    }

    void DrawUpdatesFrame(SettingsPresentationFixture &fixture) {
        fixture.modal.Draft().activeTab = static_cast<int>(Horo::Editor::SettingsModalInternal::SettingsTab::Updates);
        fixture.gui.imgui.BeginFrame();
        static_cast<void>(fixture.modal.Draw());
        fixture.gui.imgui.EndFrame();
    }
}  // namespace

TEST_CASE("Settings presentation renders every settings category without mutating the authority", "[unit][editor][gui][settings]") {
    using namespace Horo;
    using namespace Horo::Editor;

    SettingsPresentationFixture fixture;
    const EditorSettings committed = fixture.modal.Draft().committed;

    for (int activeTab = 0; activeTab < 9; ++activeTab) {
        DYNAMIC_SECTION("settings category " << activeTab) {
            fixture.modal.Draft().activeTab = activeTab;
            fixture.gui.imgui.BeginFrame();
            const ModalFrameResult result = fixture.modal.Draw();
            fixture.gui.imgui.EndFrame();

            REQUIRE_FALSE(result.CloseRequest().has_value());
            REQUIRE(fixture.modal.Draft().activeTab == activeTab);
            REQUIRE(CollectDraftSettings(fixture.modal.Draft()) == committed);
            REQUIRE_FALSE(fixture.modal.Draft().dirty);
        }
    }
}

TEST_CASE("Settings presentation consumes a deferred theme selection before rendering", "[unit][editor][gui][settings]") {
    using namespace Horo;
    using namespace Horo::Editor;

    SettingsPresentationFixture fixture;
    fixture.modal.Draft().appearance.pendingThemeIndex = 0;
    fixture.modal.Draft().activeTab = 1;

    DrawModalFrame(fixture);

    REQUIRE(fixture.modal.Draft().appearance.pendingThemeIndex == -1);
}

TEST_CASE("Cancelling a shared theme preview restores both committed theme layers", "[unit][editor][gui][configuration][cancel]") {
    using namespace Horo;
    using namespace Horo::Editor;
    const bool externalChange = GENERATE(false, true);
    SettingsPresentationFixture fixture;
    EditorModalHost host{fixture.gui.editorEvents, fixture.gui.input};
    EditorModalContext lifecycle{fixture.gui.editorEvents, host};
    REQUIRE(fixture.modal.OnOpen(lifecycle).HasValue());
    Theme::RefreshThemeList();
    const int expectedTheme = externalChange ? 1 : 0;
    Theme::SelectThemeByIndex(expectedTheme);
    const auto expectedNative = ImGui::GetStyle().Colors[ImGuiCol_WindowBg];
    const auto expectedTokens = Theme::GetActiveTokens().colors.surfaceRoot;
    Theme::SelectThemeByIndex(0);

    RestoreTheme restoreTheme;

    const SettingKey key{"editor.theme.active"};
    auto &state = fixture.modal.Draft();
    REQUIRE(state.configuration->Edit(key, "light").HasValue());
    state.appearance.pendingThemeIndex = 2;
    state.configurationPreviewed = true;
    DrawModalFrame(fixture);
    REQUIRE(Theme::GetActiveThemeIndex() == 2);
    CHECK(fixture.configuration.Snapshot().Revision() == 0);
    CHECK(Theme::GetActiveTokens().colors.surfaceRoot.x != expectedTokens.x);
    if (externalChange) {
        CommitExternalTheme(fixture, key);
    }
    const auto committedRevision = fixture.configuration.Snapshot().Revision();
    int reverted = 0;
    const auto subscription = fixture.gui.editorEvents.Subscribe<EditorSettingsChangedEvent>([&](const auto &event) {
        if (event.phase != SettingsChangePhase::Reverted)
            return;
        ++reverted;
        CheckRestoredTheme(expectedTheme, expectedNative, expectedTokens);
        CHECK_FALSE(state.configurationPreviewed);
        fixture.modal.OnClose(ModalCloseReason::Cancelled);
    });
    fixture.modal.OnClose(ModalCloseReason::Cancelled);
    CHECK(reverted == 1);
    CheckRestoredTheme(expectedTheme, expectedNative, expectedTokens);
    CHECK_FALSE(state.configurationPreviewed);
    CHECK_FALSE(state.configuration->Preview());
    CHECK(state.configuration->Draft().proposedValues.empty());
    CHECK(fixture.configuration.Snapshot().Revision() == committedRevision);
    CHECK(std::get<std::string>(fixture.configuration.Snapshot().Get(key)) == (externalChange ? "midnight" : "horo_dark"));
}

TEST_CASE("Shared configuration fields render long provenance and typed errors across localized theme layouts",
          "[unit][editor][gui][configuration]") {
    using namespace Horo;
    using namespace Horo::Editor;
    const bool light = GENERATE(false, true);
    const float width = GENERATE(720.0F, 1280.0F);
    const auto locale = GENERATE(std::string{"en-US"}, std::string{"tr-TR"});
    ConfigurationSchema schema;
    const SettingKey longKey{"module." + std::string(180, 'x')};
    REQUIRE(schema
                .Register({.key = longKey,
                           .type = SettingValueType::String,
                           .defaultValue = std::string(180, 'y'),
                           .scope = SettingScope::User,
                           .reloadPolicy = ReloadPolicy::ProcessRestart,
                           .sensitivity = SettingSensitivity::Public})
                .HasValue());
    REQUIRE(schema
                .Register({.key = SettingKey{"module.token"},
                           .type = SettingValueType::CredentialReference,
                           .defaultValue = CredentialReference{},
                           .scope = SettingScope::User,
                           .reloadPolicy = ReloadPolicy::NextOperation,
                           .sensitivity = SettingSensitivity::SecretReference})
                .HasValue());
    SettingsPresentationFixture fixture{{width, 640.0F}, std::move(schema)};
    LocalizationError error;
    const auto catalog = std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor" / (locale + ".json");
    REQUIRE(fixture.gui.localization.LoadCatalogFile(catalog, &error));
    REQUIRE(fixture.gui.localization.Prepare(LocaleTag{locale}, &error));
    REQUIRE(fixture.gui.localization.ActivatePrepared(&error));
    Theme::RefreshThemeList();

    RestoreTheme restoreTheme;

    Theme::SelectThemeByIndex(light ? 2 : 0);
    ConfigurationResolutionRequest request;
    request.user.emplace(longKey,
                         ConfigurationInputValue{.value = std::string(180, 'y'), .location = SourceLocation{.source = "editor-user"}});
    request.environment.emplace(longKey, ConfigurationInputValue{.value = std::string{"environment choice"},
                                                                 .location = SourceLocation{
                                                                     .source = "HORO_LONG_CONFIGURATION_BINDING_WITH_LOCALIZED_ORIGIN"}});
    REQUIRE(fixture.configuration.ResolveAndCommit(request).HasValue());
    LoadSettingsForModal(fixture.modal.Draft(), fixture.settings);
    REQUIRE(fixture.modal.Draft().configuration->Edit(SettingKey{"editor.appearance.ui_scale_percent"}, "invalid-number").HasError());
    fixture.modal.Draft().activeTab = static_cast<int>(SettingsModalInternal::SettingsTab::Configuration);
    DrawModalFrame(fixture);
    REQUIRE(ImGui::GetDrawData() != nullptr);
    CHECK(ImGui::GetDrawData()->TotalVtxCount > 0);
    CHECK(std::get<std::int64_t>(fixture.configuration.Snapshot().Get(SettingKey{"editor.appearance.ui_scale_percent"})) == 100);
}

TEST_CASE("Audio settings show the localized microphone meter only while capturing", "[unit][editor][gui][audio]") {
    using namespace Horo::Editor;
    const auto locale = GENERATE(std::string{"en-US"}, std::string{"tr-TR"});
    MicrophoneLevelFixture microphone;
    Tests::EditorGuiContextFixture gui{{720.0F, 800.0F}};
    gui.context.microphonePermission = &microphone;
    LocalizationError error;
    const auto catalog = std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor" / (locale + ".json");
    REQUIRE(gui.localization.LoadCatalogFile(catalog, &error));
    REQUIRE(gui.localization.Prepare(LocaleTag{locale}, &error));
    REQUIRE(gui.localization.ActivatePrepared(&error));
    CHECK(gui.localization.Get("editor", "settings.audio.microphone.input_level") ==
          (locale == "en-US" ? "Input level" : "Giriş seviyesi"));

    SettingsState state{};
    state.activeTab = static_cast<int>(SettingsModalInternal::SettingsTab::Audio);
    const auto draw = [&gui, &state] {
        gui.imgui.BeginFrame();
        ImGui::SetNextWindowSize({600.0F, 640.0F}, ImGuiCond_Always);
        ImGui::Begin("Audio settings test", nullptr, ImGuiWindowFlags_NoSavedSettings);
        SettingsModalInternal::DrawContent(state, gui.context);
        ImGui::End();
        gui.imgui.EndFrame();
    };
    draw();
    CHECK(microphone.levelReads == 0);
    microphone.state = EditorMicrophoneTestStatus::Capturing;
    draw();
    CHECK(microphone.levelReads == 1);
    microphone.state = EditorMicrophoneTestStatus::Failed;
    draw();
    CHECK(microphone.levelReads == 1);
}

TEST_CASE("Audio settings discard headphone confirmation when listening choices are withdrawn", "[unit][editor][gui][audio]") {
    using namespace Horo::Editor;
    const auto locale = GENERATE(std::string{"en-US"}, std::string{"tr-TR"});
    MicrophoneLevelFixture permission;
    MonitorControlsFixture monitor;
    Tests::EditorGuiContextFixture gui{{450.0F, 760.0F}};
    gui.context.microphonePermission = &permission;
    gui.context.microphoneMonitor = &monitor;
    LocalizationError error;
    const auto catalog = std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor" / (locale + ".json");
    REQUIRE(gui.localization.LoadCatalogFile(catalog, &error));
    REQUIRE(gui.localization.Prepare(LocaleTag{locale}, &error));
    REQUIRE(gui.localization.ActivatePrepared(&error));
    SettingsAudioTab audio{.monitorInput = 0, .monitorOutput = 0, .monitorPrivateListening = true};
    const auto draw = [&] {
        gui.imgui.BeginFrame();
        ImGui::SetNextWindowSize({390.0F, 560.0F}, ImGuiCond_Always);
        ImGui::Begin("Microphone monitor test", nullptr, ImGuiWindowFlags_NoSavedSettings);
        SettingsModalInternal::DrawMicrophoneMonitor(audio, gui.context);
        ImGui::End();
        gui.imgui.EndFrame();
    };
    draw();
    CHECK(monitor.outputReads > 0);
    CHECK(audio.monitorPrivateListening);

    monitor.state = EditorMicrophoneMonitorStatus::Stopping;
    draw();
    CHECK(audio.monitorInput == -1);
    CHECK(audio.monitorOutput == -1);
    CHECK_FALSE(audio.monitorPrivateListening);
}

TEST_CASE("Gameplay accessibility settings share the user draft and Apply transaction", "[unit][editor][gui][accessibility]") {
    using namespace Horo;
    using namespace Horo::Editor;
    using namespace SettingsModalInternal;

    ConfigurationSchema schema;
    const auto contribution = Gameplay::MakeGameplayAccessibilityContribution();
    for (const auto &descriptor : contribution.settings)
        REQUIRE(schema.Register(descriptor).HasValue());

    const auto locale = GENERATE(std::string{"en-US"}, std::string{"tr-TR"});
    SettingsPresentationFixture fixture{{720.0F, 640.0F}, std::move(schema)};
    LocalizationError error;
    const auto catalog = std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor" / (locale + ".json");
    REQUIRE(fixture.gui.localization.LoadCatalogFile(catalog, &error));
    REQUIRE(fixture.gui.localization.Prepare(LocaleTag{locale}, &error));
    REQUIRE(fixture.gui.localization.ActivatePrepared(&error));

    auto &state = fixture.modal.Draft();
    REQUIRE(HasGameplayAccessibilitySettings(state));
    REQUIRE(state.configuration);
    for (const auto &descriptor : contribution.settings) {
        REQUIRE(descriptor.label);
        CHECK_FALSE(fixture.gui.localization.Get(descriptor.label->namespaceId, descriptor.label->key).starts_with("[missing:"));
        CHECK(state.configuration->EditBuffer(descriptor.key) != nullptr);
    }
    state.activeTab = static_cast<int>(SettingsTab::Accessibility);
    const SettingKey aim{"accessibility.gameplay.aim_assist"};
    REQUIRE(state.configuration->Edit(aim, "1001").HasError());
    DrawModalFrame(fixture);
    REQUIRE(ImGui::GetDrawData()->TotalVtxCount > 0);
    REQUIRE_FALSE(fixture.modal.ApplyDraft());
    CHECK(std::get<std::int64_t>(fixture.configuration.Snapshot().Get(aim)) == 0);

    REQUIRE(state.configuration->Edit(aim, "750").HasValue());
    state.activeTab = static_cast<int>(SettingsTab::Configuration);
    DrawModalFrame(fixture);
    REQUIRE(fixture.modal.ApplyDraft());
    const auto tick = Gameplay::GameplayAssistTickSnapshot::Capture(fixture.configuration.Snapshot());
    REQUIRE(tick.HasValue());
    CHECK(tick.Value().Preferences().aimAssist == 0.75F);
}

TEST_CASE("Settings presentation renders extension and plugin detail surfaces", "[unit][editor][gui][settings]") {
    using namespace Horo::Editor;

    SettingsPresentationFixture fixture;
    for (int selectedPlugin = 0; selectedPlugin < 3; ++selectedPlugin) {
        for (int detailTab = 0; detailTab < 4; ++detailTab)
            DrawPluginWhiteBoxFrame(fixture, selectedPlugin, detailTab);
    }

    fixture.modal.Draft().activeTab = 8;
    fixture.modal.Draft().pluginSectionTab = 1;
    DrawModalFrame(fixture);

    REQUIRE(fixture.modal.Draft().selectedPlugin == 2);
    REQUIRE(fixture.modal.Draft().pluginDetailTab[2] == 3);
}

TEST_CASE("Settings presentation renders configured update policy, offer, progress and actions", "[unit][editor][gui][settings][update]") {
    SettingsPresentationFixture fixture;
    Horo::Editor::Tests::ScopedJobSystem jobs;
    PresentationUpdateBackend backend;
    Horo::Editor::UpdateExperienceSession session{jobs.Get(), backend};
    fixture.gui.context.updates = &session;

    DrawUpdatesFrame(fixture);
    REQUIRE(session.CheckNow());
    WaitForUpdatePhase(session, Horo::Editor::EditorUpdatePhase::Available);
    DrawUpdatesFrame(fixture);
    REQUIRE(session.Download());
    WaitForUpdatePhase(session, Horo::Editor::EditorUpdatePhase::RestartRequired);
    DrawUpdatesFrame(fixture);
    REQUIRE(session.RestartNow(true));
    WaitForUpdatePhase(session, Horo::Editor::EditorUpdatePhase::Activating);
    ConfirmUpdateHostOutcome(session, Horo::Editor::EditorUpdatePhase::Active);
    DrawUpdatesFrame(fixture);
    REQUIRE(session.Rollback(true));
    WaitForUpdatePhase(session, Horo::Editor::EditorUpdatePhase::RollbackPending);
    ConfirmUpdateHostOutcome(session, Horo::Editor::EditorUpdatePhase::RolledBack);
    DrawUpdatesFrame(fixture);
}

TEST_CASE("Settings presentation renders update confirmation dialogs", "[unit][editor][gui][settings][update]") {
    {
        SettingsPresentationFixture fixture;
        Horo::Editor::Tests::ScopedJobSystem jobs;
        PresentationUpdateBackend backend;
        Horo::Editor::UpdateExperienceSession session{jobs.Get(), backend};
        fixture.gui.context.updates = &session;
        fixture.modal.Draft().pendingUpdateChannel = static_cast<int>(Horo::Editor::EditorUpdateChannelKind::Preview);
        DrawUpdatesFrame(fixture);
        REQUIRE(fixture.modal.Draft().pendingUpdateChannel >= 0);
        ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
        DrawUpdatesFrame(fixture);
        CHECK(fixture.modal.Draft().pendingUpdateChannel == -1);
        ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
    }
    {
        SettingsPresentationFixture fixture;
        Horo::Editor::Tests::ScopedJobSystem jobs;
        PresentationUpdateBackend backend;
        Horo::Editor::UpdateExperienceSession session{jobs.Get(), backend};
        fixture.gui.context.updates = &session;
        fixture.modal.Draft().pendingUpdateConfirmation = 1;
        DrawUpdatesFrame(fixture);
        REQUIRE(fixture.modal.Draft().pendingUpdateConfirmation == 1);
        ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
        DrawUpdatesFrame(fixture);
        CHECK(fixture.modal.Draft().pendingUpdateConfirmation == 0);
        ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
    }
}

TEST_CASE("Settings presentation renders up-to-date and staged update outcomes", "[unit][editor][gui][settings][update]") {
    {
        SettingsPresentationFixture fixture;
        Horo::Editor::Tests::ScopedJobSystem jobs;
        PresentationUpdateBackend backend;
        backend.offerAvailable = false;
        Horo::Editor::UpdateExperienceSession session{jobs.Get(), backend};
        fixture.gui.context.updates = &session;
        REQUIRE(session.CheckNow());
        WaitForUpdatePhase(session, Horo::Editor::EditorUpdatePhase::UpToDate);
        DrawUpdatesFrame(fixture);
    }
    {
        SettingsPresentationFixture fixture;
        Horo::Editor::Tests::ScopedJobSystem jobs;
        PresentationUpdateBackend backend;
        backend.restartRequired = false;
        Horo::Editor::UpdateExperienceSession session{jobs.Get(), backend};
        fixture.gui.context.updates = &session;
        REQUIRE(session.CheckNow());
        WaitForUpdatePhase(session, Horo::Editor::EditorUpdatePhase::Available);
        REQUIRE(session.Download());
        WaitForUpdatePhase(session, Horo::Editor::EditorUpdatePhase::Staged);
        DrawUpdatesFrame(fixture);
    }
}

TEST_CASE("Settings update notes render in a narrow Turkish layout at increased font scale", "[unit][editor][gui][settings][update]") {
    SettingsPresentationFixture fixture{{840.0F, 600.0F}};
    const std::filesystem::path catalog = std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor/tr-TR.json";
    Horo::Editor::LocalizationError localizationError;
    REQUIRE(fixture.gui.localization.LoadCatalogFile(catalog, &localizationError));
    REQUIRE(fixture.gui.localization.Prepare(Horo::Editor::LocaleTag{"tr-TR"}, &localizationError));
    REQUIRE(fixture.gui.localization.ActivatePrepared(&localizationError));
    REQUIRE(fixture.gui.localization.Get("editor", "settings.nav.updates") == "Güncellemeler");

    Horo::Editor::Tests::ScopedJobSystem jobs;
    PresentationUpdateBackend backend;
    backend.releaseNotes = std::string(120U, 'x') + " Türkçe sürüm notları ve uyumluluk bilgileri.";
    backend.compatibilityImpacts = {std::string(120U, 'y') + " Proje biçimi değişikliği."};
    Horo::Editor::UpdateExperienceSession session{jobs.Get(), backend};
    fixture.gui.context.updates = &session;

    struct RestoreTheme {
        Horo::Editor::Theme::Preset preset = Horo::Editor::Theme::GetThemePreset();

        ~RestoreTheme() {
            Horo::Editor::Theme::SetThemePreset(preset);
        }
    } restoreTheme;

    Horo::Editor::Theme::SetThemePreset(Horo::Editor::Theme::Preset::Light);
    ImGui::GetIO().FontGlobalScale = 1.25F;
    REQUIRE(session.SetChannel({Horo::Editor::EditorUpdateChannelKind::Offline, {}}));
    CHECK(session.Snapshot().offline);
    REQUIRE(session.CheckNow());
    WaitForUpdatePhase(session, Horo::Editor::EditorUpdatePhase::Available);
    DrawUpdatesFrame(fixture);
    REQUIRE(ImGui::GetDrawData() != nullptr);
    CHECK(ImGui::GetDrawData()->TotalVtxCount > 0);
}

TEST_CASE("Closing settings presentation does not cancel a host-owned update check", "[unit][editor][gui][settings][update]") {
    Horo::Editor::Tests::ScopedJobSystem jobs;
    PresentationUpdateBackend backend;
    std::atomic<bool> checkStarted{false};
    std::atomic<bool> releaseCheck{false};
    backend.checkStarted = &checkStarted;
    backend.releaseCheck = &releaseCheck;
    Horo::Editor::UpdateExperienceSession session{jobs.Get(), backend};
    {
        SettingsPresentationFixture fixture;
        fixture.gui.context.updates = &session;
        DrawUpdatesFrame(fixture);
        REQUIRE(session.CheckNow());
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{2};
        while (!checkStarted.load() && std::chrono::steady_clock::now() < deadline)
            std::this_thread::yield();
        CHECK(checkStarted.load());
    }
    releaseCheck.store(true);
    WaitForUpdatePhase(session, Horo::Editor::EditorUpdatePhase::Available);
}
