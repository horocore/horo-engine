#include "Horo/Editor/EditorDataBus.h"
#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorSettingsService.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "Horo/Editor/Localization/LocalizationService.h"
#include "Horo/Foundation/DataBus.h"
#include "Horo/Gameplay/BehaviorDescriptor.h"
#include "NavigationDefinitionTestSupport.h"
#include "editor/core/project_model/SceneObjectPresentation.h"
#include "editor/gameplay/ReplicationInspectorProjection.h"
#include "editor/screens/workspace/panels/inspector/component_fields/InspectorBehaviorCard.h"
#include "editor/screens/workspace/panels/inspector/component_fields/InspectorComponentWidgets.h"
#include "editor/screens/workspace/panels/inspector/navigation/NavigationInspectorView.h"
#include "editor_ui/HeadlessImGuiFixture.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <imgui_internal.h>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;
    namespace Widgets = InspectorComponentWidgets;
    namespace NavTest = Horo::Tests::NavigationSettingsSupport;

    class Localization final : public ILocalizationService {
    public:
        const std::string &Get(std::string_view, std::string_view key) const override {
            return messages_.try_emplace(std::string(key), key).first->second;
        }

    private:
        mutable std::unordered_map<std::string, std::string> messages_;
    };

    /** @brief Uses the same ImGui actions and fonts as the workspace without constructing a panel or command envelope. */
    struct Frame {
        Editor::Tests::HeadlessEditorGuiFixture frame{{640.0F, 2200.0F}};
        EngineDataBus engine;
        EditorDataBus events;
        Localization localization;
        EditorSettingsSnapshot settings;
        ThemeContext theme{.fonts = frame.Fonts()};
        EditorGuiContext context{.engineEvents = engine,
                                 .editorEvents = events,
                                 .localization = localization,
                                 .theme = theme,
                                 .settings = settings};

        void Draw(const auto &draw) const {
            frame.BeginFrame();
            ImGui::SetNextWindowPos({0, 0});
            ImGui::SetNextWindowSize({240, 2180});
            ImGui::Begin("InspectorPresentation", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
            draw(context);
            ImGui::End();
            frame.EndFrame();
            REQUIRE(ImGui::GetDrawData());
            CHECK(ImGui::GetDrawData()->TotalVtxCount > 0);
        }

        /** @brief Activates a shared action by its live ID without depending on its geometry. */
        void Activate(const char *id) const {
            auto *const window = ImGui::FindWindowByName("InspectorPresentation");
            REQUIRE(window);
            ImGui::ActivateItemByID(window->GetID(id));
        }
    };
}  // namespace

TEST_CASE("Built-in Inspector component cards preserve borrowed drafts on passive frames", "[editor][inspector][presentation]") {
    Frame frame;
    auto camera = std::optional{Runtime::CameraComponent{.nearPlane = 0.25F, .enabled = false}};
    auto light = std::optional{Runtime::LightComponent{.kind = Runtime::LightKind::Spot, .intensity = 4.0F}};
    auto volume = std::optional{Runtime::TriggerVolumeComponent{}};
    auto source = std::optional{Runtime::AudioSourceComponent{}};
    auto listener = std::optional{Runtime::AudioListenerComponent{.priority = 7, .enabled = false}};
    auto character = std::optional{Runtime::CharacterControllerComponent{}};
    InspectorCharacterBindings bindings;
    bindings.text.front() = "uncommitted";
    std::string soundIdentity{"uncommitted"};
    const auto cameraBefore = camera;
    const auto lightBefore = light;
    const auto volumeBefore = volume;
    const auto sourceBefore = source;
    const auto listenerBefore = listener;
    const auto characterBefore = character;

    for (int pass = 0; pass < 2; ++pass) {
        frame.Draw([&](const EditorGuiContext &context) {
            CHECK_FALSE(Widgets::DrawCamera(camera, context).committed);
            CHECK_FALSE(Widgets::DrawLight(light, context).changed);
            CHECK_FALSE(Widgets::DrawTriggerVolume(volume, context).committed);
            CHECK_FALSE(Widgets::DrawAudioSource(source, soundIdentity, context).committed);
            CHECK_FALSE(Widgets::DrawAudioListener(listener, context).committed);
            CHECK_FALSE(Widgets::DrawCharacter(character, bindings, context, nullptr).changed);
        });
    }
    CHECK(camera == cameraBefore);
    CHECK(light == lightBefore);
    CHECK(volume == volumeBefore);
    CHECK(source == sourceBefore);
    CHECK(listener == listenerBefore);
    CHECK(character == characterBefore);
    CHECK(soundIdentity == "uncommitted");
    CHECK(bindings.text.front() == "uncommitted");
}

TEST_CASE("Narrow Character card repairs a missing surface by stable identity", "[editor][inspector][character][surface][presentation]") {
    Frame frame;
    const auto retired = Physics::SurfaceMaterialId::Parse("12345678-1234-4234-8234-123456789abc").Value();
    const auto replacement = Physics::SurfaceMaterialId::Parse("22345678-1234-4234-8234-123456789abc").Value();
    const auto sibling = Physics::SurfaceMaterialId::Parse("32345678-1234-4234-8234-123456789abc").Value();
    const auto catalog = Physics::SurfaceCatalogSnapshot::Create(
                             {"project", 2, {{replacement, "Long stone walkway surface"}, {sibling, "Long stone walkway surface"}}})
                             .Value();
    auto character = std::optional{Runtime::CharacterControllerComponent{.id = {7}}};
    character->collision.defaultSurface = retired;
    InspectorCharacterBindings bindings;
    InspectorCharacterEdit edit;
    const auto draw = [&](const EditorGuiContext &context) {
        edit = Widgets::DrawCharacter(character, bindings, context, &catalog);
    };
    frame.Draw(draw);
    frame.Draw(draw);
    REQUIRE_FALSE(edit.changed);
    REQUIRE(character->collision.defaultSurface == retired);

    ImGuiWindow *card{};
    for (auto *window : ImGui::GetCurrentContext()->Windows)
        if (window->Active && std::string_view{window->Name}.find("##CharacterControllerCard") != std::string_view::npos)
            card = window;
    REQUIRE(card);
    ImGui::FocusWindow(card);
    const auto scope = card->GetID("workspace.inspector.character.surface");
    ImGui::ActivateItemByID(ImHashStr("Combo###workspace.inspector.character.surface", 0, scope));
    frame.Draw(draw);
    frame.Draw(draw);
    const auto &popups = ImGui::GetCurrentContext()->OpenPopupStack;
    REQUIRE(popups.Size == 1);
    auto *popup = popups.back().Window;
    REQUIRE(popup);
    ImGui::FocusWindow(popup);
    SECTION("The unavailable row cannot submit a command") {
        ImGui::ActivateItemByID(ImHashStr("##combo_option", 0, popup->GetID(retired.ToString().c_str())));
        frame.Draw(draw);
        CHECK_FALSE(edit.changed);
        CHECK_FALSE(edit.committed);
        CHECK(character->collision.defaultSurface == retired);
    }
    SECTION("Equal display names select by stable surface ID") {
        ImGui::ActivateItemByID(ImHashStr("##combo_option", 0, popup->GetID(replacement.ToString().c_str())));
        frame.Draw(draw);
        CHECK(edit.changed);
        CHECK(edit.committed);
        CHECK(character->collision.defaultSurface == replacement);
    }
}

TEST_CASE("Detached Audio preview controls emit only admitted Start and Stop gestures", "[editor][audio][inspector][presentation]") {
    Frame frame;
    Widgets::AudioPreviewView preview{.canStop = true};
    auto action = Widgets::AudioPreviewAction::None;
    const auto draw = [&](const EditorGuiContext &context) {
        action = Widgets::DrawAudioPreview(preview, context);
    };
    frame.Draw(draw);
    frame.Draw(draw);
    CHECK(action == Widgets::AudioPreviewAction::None);

    frame.Activate("workspace.inspector.audio.preview");
    frame.Draw(draw);
    CHECK(action == Widgets::AudioPreviewAction::None);

    preview.canStart = true;
    frame.Activate("workspace.inspector.audio.preview");
    frame.Draw(draw);
    CHECK(action == Widgets::AudioPreviewAction::Start);

    frame.Activate("workspace.inspector.audio.stop");
    frame.Draw(draw);
    CHECK(action == Widgets::AudioPreviewAction::Stop);
}

TEST_CASE("Detached Behavior card leaves contributed fields to their presenter", "[editor][inspector][behavior][presentation]") {
    Frame frame;
    const Gameplay::BehaviorComponent attached{.typeId = Gameplay::BehaviorTypeId::Parse("game.fixture.behavior").Value(),
                                               .fields = {{"native_field", std::string{"native value"}},
                                                          {"contributed_field", std::string{"contributed value"}}}};
    const Gameplay::BehaviorDescriptor descriptor{.displayName = "Fixture behavior"};
    const std::array<const char *, 2> enabledLabels{"Off", "On"};
    const std::array<std::string, 1> contributedFields{"contributed_field"};
    const std::array<std::string, 2> allFields{"native_field", "contributed_field"};

    const auto draw = [&](const std::span<const std::string> customFields) {
        frame.Draw([&](const EditorGuiContext &context) {
            const auto result = InspectorPanelDetail::DrawBehaviorCard(attached, &descriptor, enabledLabels, context, customFields);
            CHECK(result.edited == attached);
            CHECK_FALSE(result.committed);
            CHECK_FALSE(result.removeRequested);
        });
        return ImGui::GetDrawData()->TotalVtxCount;
    };

    draw({});
    const int bothRows = draw({});
    const int nativeRow = draw(contributedFields);
    const int noRows = draw(allFields);
    CHECK(bothRows > nativeRow);
    CHECK(nativeRow > noRows);
}

TEST_CASE("Detached Navigation Apply returns exact selection and only staged values", "[editor][navigation][inspector][presentation]") {
    Frame frame;
    const SceneTransactionContext transaction{{NavTest::Asset(8), 3}, 15, 21, true, {}};
    const std::array selection{SceneSource::SceneObjectId{7}};
    const Runtime::NavigationAgentComponent original{.profile = NavTest::Id<Navigation::NavigationAgentProfileId>(1),
                                                     .filter = NavTest::Id<Navigation::NavigationFilterId>(4),
                                                     .radiusOverride = 0.5F};
    const std::array objects{SceneObject{.id = selection.front(), .name = "Navigator", .components = {.navigationAgent = original}}};
    const std::optional<PrefabHierarchyTarget> prefab;
    const std::shared_ptr<const PrefabHierarchyProjection> publication;
    auto definition = Navigation::NavigationDefinition::Create(NavTest::Definition());
    REQUIRE(definition.HasValue());
    const std::array definitions{NavigationDefinitionSnapshot{
        .asset = NavTest::Asset(1),
        .session = 2,
        .revision = 4,
        .definition = std::make_shared<const Navigation::NavigationDefinition>(std::move(definition).Value()),
    }};

    NavigationInspectorSession session;
    NavigationInspectorView view{.selection = {transaction, 42, selection, objects, prefab, publication, definitions}, .canEdit = true};
    std::optional<NavigationInspectorRequest> edit;
    const auto draw = [&](const EditorGuiContext &context) {
        edit = DrawNavigationInspectorView(session, view, context);
    };
    frame.Draw(draw);
    REQUIRE(session.Drafts().size() == 1);
    CHECK_FALSE(edit);
    std::get<Runtime::NavigationAgentComponent>(session.Drafts().front().edit.value).radiusOverride = 0.75F;
    frame.Draw(draw);

    frame.Activate("workspace.navigation_inspector.apply");
    frame.Draw(draw);
    CHECK_FALSE(edit);
    REQUIRE(session.Dirty());

    view.canSubmit = true;
    frame.Activate("workspace.navigation_inspector.apply");
    frame.Draw(draw);
    REQUIRE(edit);
    CHECK(edit->context.session == transaction.session);
    CHECK(edit->context.revision == transaction.revision);
    CHECK(edit->context.state == transaction.state);
    CHECK(edit->selectionRevision == 42);
    REQUIRE(edit->definitions.size() == 1);
    CHECK(edit->definitions.front().definition == definitions.front().definition);
    REQUIRE(edit->edits.size() == 1);
    CHECK(edit->edits.front().object == selection.front());
    CHECK(std::get<Runtime::NavigationAgentComponent>(edit->edits.front().value).radiusOverride == 0.75F);
    CHECK(objects.front().components.navigationAgent == original);
}

namespace {
    /** @brief Render a live localized narrow inspector with a disabled attachment, keeping all network facts read-only. */
    struct ReplicationFrame {
        Frame frame;
        LocalizationService catalog{LocaleTag{"en-US"}};
        const Gameplay::BehaviorComponent attached{.typeId = Gameplay::BehaviorTypeId::Parse("game.fixture.behavior").Value(),
                                                   .enabled = false};
        Gameplay::BehaviorDescriptor descriptor{.typeId = attached.typeId, .displayName = "Fixture"};
        ReplicationInspectorProjection projection;
        std::optional<ProjectPath> openScript;

        ReplicationFrame() {
            for (const auto *locale : {"en-US", "tr-TR"})
                REQUIRE(catalog.LoadCatalogFile(std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor" /
                                                (std::string{locale} + ".json")));
            projection.schemas.push_back({.kind = ReplicationInspectorOwner::Behavior,
                                          .typeId = attached.typeId.Value(),
                                          .id = Network::ReplicationSchemaId::Create(7182).Value(),
                                          .version = {2, 3},
                                          .compatibility = {{2, 1}, {2, 4}},
                                          .module = "game.fixture",
                                          .fields = {{.id = Network::FieldId::Create(463).Value(),
                                                      .valueType = Network::ReplicationValueTypeId::Create(200).Value(),
                                                      .codec = Network::ReplicationCodecId::Create(307).Value(),
                                                      .introducedVersion = {2, 2},
                                                      .condition = Network::ReplicationCondition::OwnerOnly,
                                                      .requirement = Network::ReplicationFieldRequirement::Required,
                                                      .writePolicy = Network::ReplicationWritePolicy::AuthorityServerOnly,
                                                      .limits = {32, 1}}}});
        }

        void ActivateLocale(const char *locale) {
            REQUIRE(catalog.Prepare(LocaleTag{locale}));
            REQUIRE(catalog.ActivatePrepared());
        }

        const std::string &Label(const char *key) const {
            return catalog.GetScoped("editor", "workspace.inspector.replication", key);
        }

        std::string Render(const ReplicationInspectorProjection *publication) {
            const EditorGuiContext context{.engineEvents = frame.engine,
                                           .editorEvents = frame.events,
                                           .localization = catalog,
                                           .theme = frame.theme,
                                           .settings = frame.settings};
            const std::array<const char *, 2> enabledLabels{"Off", "On"};
            std::string text;
            frame.Draw([&](const EditorGuiContext &) {
                ImGui::LogToBuffer();
                InspectorPanelDetail::DrawReplicationDiagnostics(publication, context);
                const auto card = InspectorPanelDetail::DrawBehaviorCard(attached, &descriptor, enabledLabels, context, {}, publication);
                CHECK(card.edited == attached);
                CHECK_FALSE(card.committed);
                CHECK_FALSE(card.removeRequested);
                openScript = card.openScript;
                text = ImGui::GetCurrentContext()->LogBuffer.c_str();
                ImGui::LogFinish();
            });
            CHECK(text.find("[missing:") == std::string::npos);
            for (const auto *window : ImGui::GetCurrentContext()->Windows)
                if (window->Active && std::string_view{window->Name}.find("InspectorPresentation") != std::string_view::npos)
                    CHECK(window->ScrollMax.x == 0);
            return text;
        }
    };
}  // namespace

TEST_CASE("Inspector displays only exact native or scripted behavior registrations", "[editor][inspector][network][presentation]") {
    ReplicationFrame view;
    auto &schema = view.projection.schemas.front();
    for (const auto *locale : {"en-US", "tr-TR"}) {
        view.ActivateLocale(locale);
        CHECK(view.Render(nullptr).find("7182") == std::string::npos);
        for (const bool scripted : {false, true}) {
            schema.scripted = scripted;
            const auto text = view.Render(&view.projection);
            CHECK(text.find("7182") != std::string::npos);
            CHECK(text.find("2.1–2.4") != std::string::npos);
            CHECK(text.find("463") != std::string::npos);
            CHECK(text.find(view.Label(scripted ? "scripted" : "native")) != std::string::npos);
            CHECK(text.find(view.Label("owner_only")) != std::string::npos);
            CHECK(text.find(view.Label("server")) != std::string::npos);
            CHECK(text.find(view.Label("value_type") + " 200") != std::string::npos);
            CHECK(text.find(view.Label("codec") + " 307") != std::string::npos);
            CHECK(text.find(view.Label("introduced") + " 2.2") != std::string::npos);
            CHECK(text.find(view.Label("max_bytes") + " 32") != std::string::npos);
            CHECK(text.find(view.Label("max_elements") + " 1") != std::string::npos);
        }
        schema.kind = ReplicationInspectorOwner::Component;
        CHECK(view.Render(&view.projection).find("7182") == std::string::npos);
        schema.kind = ReplicationInspectorOwner::Behavior;
        schema.typeId = "game.fixture.other";
        CHECK(view.Render(&view.projection).find("7182") == std::string::npos);
        schema.typeId = view.attached.typeId.Value();
        ++view.descriptor.schemaVersion;
        CHECK(view.Render(&view.projection).find("7182") == std::string::npos);
        --view.descriptor.schemaVersion;
    }
}

TEST_CASE("Disabled native and scripted behavior cards distinguish retired field IDs from active ones",
          "[editor][inspector][network][presentation]") {
    ReplicationFrame view;
    auto &schema = view.projection.schemas.front();
    for (const auto *locale : {"en-US", "tr-TR"}) {
        view.ActivateLocale(locale);
        for (const bool scripted : {false, true}) {
            schema.scripted = scripted;
            schema.tombstonedFields = {Network::FieldId::Create(8041).Value(), Network::FieldId::Create(9052).Value()};
            const auto text = view.Render(&view.projection);
            const auto first = text.find(view.Label("retired_field") + " 8041");
            const auto last = text.find(view.Label("retired_field") + " 9052");
            CHECK(first < last);
            CHECK(last != std::string::npos);
            CHECK(text.find(view.Label("field") + " 463") != std::string::npos);
            CHECK(text.find(view.Label("retired_field") + " 463") == std::string::npos);
            CHECK_FALSE(view.openScript);

            auto rejected = view.projection;
            rejected.stale = true;
            CHECK(view.Render(&rejected).find("8041") == std::string::npos);
            rejected.stale = false;
            rejected.duplicate = true;
            CHECK(view.Render(&rejected).find("8041") == std::string::npos);
            rejected.duplicate = false;
            rejected.schemas.front().kind = ReplicationInspectorOwner::Component;
            CHECK(view.Render(&rejected).find("8041") == std::string::npos);
            schema.tombstonedFields.clear();
            CHECK(view.Render(&view.projection).find(view.Label("retired_field")) == std::string::npos);
        }
    }
}

TEST_CASE("Only the current matching Lua behavior can request replication source navigation",
          "[editor][inspector][network][presentation]") {
    ReplicationFrame view;
    auto &schema = view.projection.schemas.front();
    const auto source = ProjectPath::Parse("assets/scripts/Replicated.horo_script").Value();
    for (const auto *locale : {"en-US", "tr-TR"}) {
        view.ActivateLocale(locale);
        schema.scripted = true;
        schema.scriptSource = source;
        view.Render(&view.projection);
        CHECK_FALSE(view.openScript);
        ImGuiID action{};
        for (auto *window : ImGui::GetCurrentContext()->Windows)
            if (window->Active && std::string_view{window->Name}.find("##BehaviorCard") != std::string_view::npos)
                action = ImHashStr(view.Label("open_script").c_str(), 0, window->GetID(source.String().c_str()));
        REQUIRE(action);
        ImGui::ActivateItemByID(action);
        view.Render(&view.projection);
        REQUIRE(view.openScript);
        CHECK(view.openScript->String() == source.String());

        const auto rejected = [&] {
            ImGui::ActivateItemByID(action);
            view.Render(&view.projection);
            CHECK_FALSE(view.openScript);
        };
        auto ambiguous = view.projection;
        ambiguous.schemas.push_back(schema);
        ambiguous.schemas.front().scriptSource = ProjectPath::Parse("assets/scripts/Other.horo_script").Value();
        ImGui::ActivateItemByID(action);
        view.Render(&ambiguous);
        CHECK_FALSE(view.openScript);

        view.projection.stale = true;
        rejected();
        view.projection.stale = false;
        view.projection.duplicate = true;
        rejected();
        view.projection.duplicate = false;
        schema.scripted = false;
        rejected();
        schema.scripted = true;
        schema.typeId = "game.fixture.other";
        rejected();
        schema.typeId = view.attached.typeId.Value();
        schema.scriptSource = ProjectPath::Parse("assets/scripts/Replacement.horo_script").Value();
        rejected();
        schema.scriptSource.reset();
        rejected();
    }
}

TEST_CASE("Project diagnostics distinguish blocking failures from optional omissions and discard stale rows",
          "[editor][inspector][network][presentation]") {
    ReplicationFrame view;
    for (const auto *locale : {"en-US", "tr-TR"}) {
        view.ActivateLocale(locale);
        auto projection = view.projection;
        projection.failed = true;
        projection.duplicate = true;
        const auto duplicate = view.Render(&projection);
        CHECK(duplicate.find(view.Label("duplicate")) != std::string::npos);
        CHECK(duplicate.find("7182") == std::string::npos);
        projection.duplicate = false;
        projection.overflow = true;
        projection.diagnostics = {{.schema = Network::ReplicationSchemaId::Create(9123).Value(),
                                   .expectedVersion = {1, 1},
                                   .problem = Network::ReplicationDeclarationProblem::MissingModule,
                                   .owner = {"game.absent"}},
                                  {.schema = Network::ReplicationSchemaId::Create(7182).Value(),
                                   .field = Network::FieldId::Create(888).Value(),
                                   .expectedVersion = {2, 1},
                                   .registeredVersion = Network::ReplicationSchemaVersion{2, 3},
                                   .problem = Network::ReplicationDeclarationProblem::FieldIncompatible,
                                   .blocking = false,
                                   .owner = {"game.fixture"}}};
        const auto problems = view.Render(&projection);
        CHECK(problems.find(view.Label("missing_module")) != std::string::npos);
        CHECK(problems.find(view.Label("overflow")) != std::string::npos);
        CHECK(problems.find("9123") != std::string::npos);
        CHECK(problems.find("game.absent") != std::string::npos);
        CHECK(problems.find(view.Label("omitted")) != std::string::npos);
        CHECK(problems.find(view.Label("wrong_field")) != std::string::npos);
        CHECK(problems.find("888") != std::string::npos);
        projection.stale = true;
        const auto stale = view.Render(&projection);
        CHECK(stale.find(view.Label("stale")) != std::string::npos);
        CHECK(stale.find("7182") == std::string::npos);
        CHECK(stale.find("9123") == std::string::npos);
        CHECK(stale.find(view.Label("rejected_lua")) == std::string::npos);

        projection.rejectedLuaCandidate = true;
        projection.schemas.front().scripted = true;
        projection.schemas.front().scriptSource = ProjectPath::Parse("assets/scripts/Rejected.horo_script").Value();
        const auto rejected = view.Render(&projection);
        CHECK(rejected.find(view.Label("stale")) != std::string::npos);
        CHECK(rejected.find(view.Label("rejected_lua")) != std::string::npos);
        CHECK(rejected.find(view.Label("overflow")) != std::string::npos);
        CHECK(rejected.find(view.Label("wrong_field")) != std::string::npos);
        CHECK(rejected.find("888") != std::string::npos);
        CHECK(rejected.find("2.1") != std::string::npos);
        CHECK(rejected.find("2.3") != std::string::npos);
        CHECK(rejected.find(view.Label("open_script")) == std::string::npos);
        CHECK(rejected.find("Rejected.horo_script") == std::string::npos);
        CHECK(rejected.find(view.Label("codec")) == std::string::npos);
        CHECK_FALSE(view.openScript);
        CHECK(view.Render(&view.projection).find("7182") != std::string::npos);
    }
}
