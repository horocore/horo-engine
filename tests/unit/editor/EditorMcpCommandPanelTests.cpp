#include "EditorInspectionMcpTools.h"
#include "EditorMcpCommandPanelTestSupport.h"
#include "EditorSourceCommandEndpoint.h"

#include <thread>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;
    using Horo::Editor::Tests::CommandPanelFixture;

    struct SourcePanelFixture {
        std::vector<std::string> presented;
        std::shared_ptr<const EditorSourceCommandEndpoint> source;
        CommandPanelFixture fixture;

        explicit SourcePanelFixture(const std::string &locale)
            : fixture(locale,
                      {.projectIdentity = std::string{CommandPanelFixture::Project}, .bind = [this](const std::uint64_t revision) {
                           source = std::make_shared<EditorSourceCommandEndpoint>(
                               EditorSourceCommandEndpoint{std::string{CommandPanelFixture::Project}, revision, std::this_thread::get_id(),
                                                           [this](const SourceDocumentId &path, std::optional<EditorSourceCommandPosition>,
                                                                  const auto &) {
                               presented.push_back(path.Value());
                               return Result<void>::Success();
                           }});
                           return EditorWorkspaceCommandEndpoints{.source = source};
                       }, .revoke = [this] {
                           source.reset();
                       }}) {}

        void ReviewMainFile() {
            fixture.Activate("editor.source.open");
            fixture.Activate("##CommandArguments", true);
            ImGui::GetIO().AddInputCharactersUTF8(R"({"path":"gameplay/main.cpp"})");
            fixture.Draw();
            fixture.Activate("###review");
        }
    };

    TEST_CASE("The editor command panel approves only the visible request", "[editor][mcp][gui]") {
        SourcePanelFixture sourcePanel{"en-US"};
        auto &fixture = sourcePanel.fixture;
        CHECK(fixture.Draw(true).find("Enable source navigation") != std::string::npos);
        CHECK_FALSE(fixture.host.ActiveSession());
        fixture.Activate("###open_source");
        REQUIRE(fixture.host.ActiveSession());
        CHECK_FALSE(fixture.host.ActivePlanningSession());
        sourcePanel.ReviewMainFile();
        const auto review = fixture.Draw(true);
        CHECK(review.find("gameplay/main.cpp") != std::string::npos);
        CHECK(sourcePanel.presented.empty());

        fixture.Activate("###deny");
        CHECK(fixture.Draw(true).find("Approval denied.") != std::string::npos);
        CHECK(sourcePanel.presented.empty());
        fixture.Activate("###review");
        fixture.panel->Hide();
        CHECK(fixture.Draw(true).find("Approve once") == std::string::npos);
        CHECK(sourcePanel.presented.empty());

        fixture.Activate("###review");
        fixture.Activate("###approve");
        CHECK(fixture.Draw(true).find("Command response received.") != std::string::npos);
        CHECK(sourcePanel.presented == std::vector<std::string>{"gameplay/main.cpp"});
        fixture.Activate("###close");
        CHECK_FALSE(fixture.host.ActiveSession());
        CHECK_FALSE(sourcePanel.source);
    }

    TEST_CASE("MCP command feedback belongs to the submitted draft", "[editor][mcp][gui]") {
        SourcePanelFixture sourcePanel{"en-US"};
        auto &fixture = sourcePanel.fixture;
        fixture.Draw();
        fixture.Activate("###open_source");
        sourcePanel.ReviewMainFile();
        fixture.Activate("###approve");
        SECTION("selecting a new tool retires a completed response") {
            REQUIRE(fixture.Draw(true).find("presented") != std::string::npos);
            fixture.Activate("editor.source.navigate");
        }
        SECTION("editing arguments retires the response even when the new draft is invalid") {
            REQUIRE(fixture.Draw(true).find("presented") != std::string::npos);
            fixture.Activate("##CommandArguments", true);
            ImGui::GetIO().AddInputCharactersUTF8("[");
            fixture.Draw();
            fixture.Activate("###review");
            CHECK(fixture.Draw(true).find("Enter a valid JSON object.") != std::string::npos);
        }
        SECTION("a late response does not replace the new tool's feedback") {
            fixture.pumpWorkspace = false;
            fixture.Activate("editor.source.navigate");
            CHECK(sourcePanel.presented.empty());
            fixture.pumpWorkspace = true;
        }
        SECTION("returning to the previous tool does not revive its outstanding result") {
            fixture.pumpWorkspace = false;
            fixture.Activate("editor.source.navigate");
            fixture.Activate("editor.source.open");
            fixture.pumpWorkspace = true;
        }
        const auto edited = fixture.Draw(true);
        CHECK(edited.find("Command response received.") == std::string::npos);
        CHECK(edited.find("presented") == std::string::npos);
        CHECK(sourcePanel.presented == std::vector<std::string>{"gameplay/main.cpp"});
    }

    TEST_CASE("The MCP command panel uses the Turkish catalog", "[editor][mcp][gui]") {
        SourcePanelFixture sourcePanel{"tr-TR"};
        auto &fixture = sourcePanel.fixture;
        CHECK(fixture.Draw(true).find("CTest komutlarını etkinleştir") != std::string::npos);
        CHECK_FALSE(fixture.host.ActiveSession());
    }

    TEST_CASE("Only the explicitly enabled local Scene panel session admits immersive planning", "[editor][mcp][gui]") {
        CancellationSource endpointLifetime;
        std::shared_ptr<const EditorInspectionCommandEndpoint> inspection;
        CommandPanelFixture fixture{"en-US",
                                    {.projectIdentity = std::string{CommandPanelFixture::Project}, .bind = [&](std::uint64_t revision) {
            inspection = std::make_shared<const EditorInspectionCommandEndpoint>(
                EditorInspectionCommandEndpoint{.project = std::string{CommandPanelFixture::Project},
                                                .authorizationRevision = revision,
                                                .owner = std::this_thread::get_id(),
                                                .readScene =
                                                    [](const ObjectInspectionRequest &) {
                FAIL("Capturing plan schemas must not execute a Scene query");
                return Result<SceneSnapshotPage>::Success({});
            },
                                                .proposeEdits =
                                                    [](auto &&...) {
                FAIL("Capturing plan schemas must not execute a Scene tool");
                return Result<std::uint64_t>::Success(1);
            },
                                                .lifetime = endpointLifetime.Token()});
            return EditorWorkspaceCommandEndpoints{.inspection = inspection};
        }, .revoke = [&] {
            inspection.reset();
        }}};
        REQUIRE(fixture.host.Open("workspace-cli", {std::string{EditorSceneProposalGrant}}).HasValue());
        CHECK_FALSE(fixture.host.ActivePlanningSession());
        REQUIRE(fixture.host.CloseSession().HasValue());

        fixture.Draw();
        fixture.Activate("###open_scene_proposals");
        const auto *session = fixture.host.ActivePlanningSession();
        REQUIRE(session);
        const auto source = session->CapturePlanningSource();
        REQUIRE(source);
        CHECK(source->isCurrent());
        const auto effect = session->ToolEffect("scene.propose_edits");
        REQUIRE(effect.HasValue());
        CHECK(effect.Value() == Mcp::McpToolEffect::PresentationSideEffect);

        fixture.Activate("###close");
        CHECK_FALSE(fixture.host.ActivePlanningSession());
        CHECK_FALSE(source->isCurrent());
    }
}  // namespace
