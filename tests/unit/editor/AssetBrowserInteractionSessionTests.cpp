#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/grid/AssetBrowserInteractionSession.h"

#include <catch2/catch_test_macros.hpp>
#include <filesystem>

namespace {
    [[nodiscard]] std::string AbsoluteTestPath(const std::string_view suffix) {
        return (std::filesystem::temp_directory_path() / "horo-content-browser" / suffix).lexically_normal().string();
    }
}  // namespace

TEST_CASE("Content Browser interaction session owns rename popup state", "[unit][editor]") {
    using namespace Horo::Editor;

    AssetBrowserInteractionSession session;
    const ContentBrowserEntry entry{
        .kind = ContentBrowserEntryKind::Asset,
        .absolutePath = AbsoluteTestPath("assets/hero.horoasset"),
        .displayName = "Hero",
    };
    session.OpenRename(entry);
    REQUIRE((session.State().popupEntry->displayName == "Hero"));
    REQUIRE((std::string{session.State().renameBuffer.data()} == "Hero"));
    REQUIRE((session.State().openRename));
}

TEST_CASE("Content Browser interaction session reduces absolute-path actions", "[unit][editor]") {
    using namespace Horo::Editor;

    const std::string source = AbsoluteTestPath("assets/hero.horoasset");
    const std::string destination = AbsoluteTestPath("assets/Meshes");

    const auto rename = AssetBrowserInteractionSession::Rename(source, "hero_copy");
    REQUIRE(std::holds_alternative<AssetBrowserNameRequest>(rename));
    const auto &renamed = std::get<AssetBrowserNameRequest>(rename);
    CHECK(renamed.action == AssetBrowserNameRequest::Action::Rename);
    CHECK(renamed.path == source);
    CHECK(renamed.name == "hero_copy");

    CHECK(std::holds_alternative<std::monostate>(AssetBrowserInteractionSession::Rename("relative/hero.horoasset", "hero")));
    CHECK(std::holds_alternative<std::monostate>(AssetBrowserInteractionSession::CreateFolder(destination, "nested/folder")));

    const auto transfer = AssetBrowserInteractionSession::Transfer(source, destination, ContentBrowserTransferMode::Move);
    REQUIRE(std::holds_alternative<ContentBrowserAssetTransferRequest>(transfer));
    const auto &request = std::get<ContentBrowserAssetTransferRequest>(transfer);
    CHECK(request.absoluteSourcePath == source);
    CHECK(request.absoluteDestinationDirectory == destination);
    CHECK(request.mode == ContentBrowserTransferMode::Move);

    const auto import = AssetBrowserInteractionSession::ImportHere(destination);
    REQUIRE(std::holds_alternative<AssetBrowserImportRequest>(import));
    CHECK(std::get<AssetBrowserImportRequest>(import).destination == std::filesystem::path{destination});
}

TEST_CASE("Sequence creation keeps its directory until the next entry prompt", "[unit][editor][sequence]") {
    using namespace Horo::Editor;
    AssetBrowserInteractionSession session;
    auto directory = AbsoluteTestPath("assets/Scenes");
    session.OpenCreateSequence(directory);
    const auto selected = directory;
    directory.clear();
    REQUIRE(session.State().sequenceDirectory == selected);
    const auto command = AssetBrowserInteractionSession::CreateSequence(selected, "Intro");
    REQUIRE(std::holds_alternative<AssetBrowserNameRequest>(command));
    const auto &request = std::get<AssetBrowserNameRequest>(command);
    CHECK(request.action == AssetBrowserNameRequest::Action::CreateSequence);
    CHECK(request.path == selected);
    CHECK(request.name == "Intro");
    CHECK(std::holds_alternative<std::monostate>(AssetBrowserInteractionSession::CreateSequence(selected, "../Intro")));
    CHECK(std::holds_alternative<std::monostate>(AssetBrowserInteractionSession::CreateSequence("relative", "Intro")));
    session.State().entryNameBuffer.front() = 'x';
    session.OpenCreateFolder();
    CHECK_FALSE(session.State().sequenceDirectory);
    CHECK(session.State().entryNameBuffer.front() == '\0');
}
