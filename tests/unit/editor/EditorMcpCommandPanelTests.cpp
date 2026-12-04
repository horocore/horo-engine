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
            : fixture(locale, {.projectIdentity = std::string{CommandPanelFixture::Project},
                               .bind = [this](const std::uint64_t revision) {
                source = std::make_shared<EditorSourceCommandEndpoint>(
                    EditorSourceCommandEndpoint{std::string{CommandPanelFixture::Project}, revision, std::this_thread::get_id(),
                                                [this](const SourceDocumentId &path, std::optional<EditorSourceCommandPosition>, const auto &) {
                    presented.push_back(path.Value());
                    return Result<void>::Success();
                }});
                return EditorWorkspaceCommandEndpoints{.source = source};
            }, .revoke = [this] {
                source.reset();
            }}) {}
    };

    TEST_CASE("The editor command panel approves only the visible request", "[editor][mcp][gui]") {
        SourcePanelFixture sourcePanel{"en-US"};
        auto &fixture = sourcePanel.fixture;
        CHECK(fixture.Draw(true).find("Enable source navigation") != std::string::npos);
        CHECK_FALSE(fixture.host.ActiveSession());
        fixture.Activate("###open_source");
        REQUIRE(fixture.host.ActiveSession());
        fixture.Activate("editor.source.open");
        fixture.Activate("##CommandArguments", true);
        ImGui::GetIO().AddInputCharactersUTF8(R"({"path":"gameplay/main.cpp"})");
        fixture.Draw();
        fixture.Activate("###review");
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

    TEST_CASE("The MCP command panel uses the Turkish catalog", "[editor][mcp][gui]") {
        SourcePanelFixture sourcePanel{"tr-TR"};
        auto &fixture = sourcePanel.fixture;
        CHECK(fixture.Draw(true).find("CTest komutlarını etkinleştir") != std::string::npos);
        CHECK_FALSE(fixture.host.ActiveSession());
    }
}  // namespace
