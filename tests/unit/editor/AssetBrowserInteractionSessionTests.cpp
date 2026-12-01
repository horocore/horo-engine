#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/grid/AssetBrowserInteractionSession.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"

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

    const EditorWorkspaceViewCommandData renamed = AssetBrowserInteractionSession::Rename(source, "hero_copy");
    REQUIRE((renamed.command == EditorWorkspaceViewCommand::RenameContentBrowserEntry));
    REQUIRE((renamed.stringPayload == source));
    REQUIRE((renamed.secondaryStringPayload == "hero_copy"));

    REQUIRE((AssetBrowserInteractionSession::Rename("relative/hero.horoasset", "hero").command == EditorWorkspaceViewCommand::None));
    REQUIRE((AssetBrowserInteractionSession::CreateFolder(destination, "nested/folder").command == EditorWorkspaceViewCommand::None));

    const EditorWorkspaceViewCommandData transfer =
        AssetBrowserInteractionSession::Transfer(source, destination, ContentBrowserTransferMode::Move);
    REQUIRE((transfer.command == EditorWorkspaceViewCommand::TransferContentBrowserAsset));
    REQUIRE((transfer.contentBrowserTransfer->absoluteSourcePath == source));
    REQUIRE((transfer.contentBrowserTransfer->absoluteDestinationDirectory == destination));

    const EditorWorkspaceViewCommandData import = AssetBrowserInteractionSession::ImportHere(destination);
    REQUIRE((import.menuInvocation.has_value()));
    REQUIRE((import.menuInvocation->action == EditorMenuAction::ImportAssets));
    REQUIRE((import.menuInvocation->assetDestination == std::filesystem::path{destination}));
}
