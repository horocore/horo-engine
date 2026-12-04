#include "editor/screens/workspace/assets/browser/ContentBrowserProjection.h"
#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/AssetBrowserPaneLayout.h"

#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/grid/AssetBrowserBrowseState.h"

#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <filesystem>
#include <vector>

namespace {
    [[nodiscard]] std::string AbsoluteTestPath(const std::string_view suffix) {
        return (std::filesystem::temp_directory_path() / "horo-content-browser" / suffix).lexically_normal().string();
    }

    TEST_CASE("Content browser grid metrics respond to available width", "[unit][editor][gui]") {
        using Horo::Editor::ComputeAssetBrowserGridMetrics;

        REQUIRE(Horo::Editor::GlobalDockLabelFontSize() == Horo::Editor::Theme::TextPx::Label());
        REQUIRE(Horo::Editor::AssetBrowserLayout::SecondaryFontSize() == Horo::Editor::Theme::TextPx::Caption());
        const float secondaryBottom = Horo::Editor::AssetBrowserLayout::CardPreviewHeight + 6.0F + Horo::Editor::GlobalDockLabelFontSize() +
                                      2.0F + Horo::Editor::AssetBrowserLayout::SecondaryFontSize();
        REQUIRE(Horo::Editor::AssetBrowserLayout::CardHeight - secondaryBottom >= 12.0F);

        const auto wide = ComputeAssetBrowserGridMetrics(580.0F);
        REQUIRE((wide.columns == 3));
        REQUIRE((std::abs(wide.cardWidth - 152.0F) < 0.001F));

        const auto narrow = ComputeAssetBrowserGridMetrics(240.0F);
        REQUIRE((narrow.columns == 1));
        REQUIRE((std::abs(narrow.cardWidth - 152.0F) < 0.001F));
    }

    TEST_CASE("Content browser search type filter and sort project immutable entry indices", "[unit][editor][gui]") {
        using namespace Horo::Editor;

        const ContentBrowserDirectory directory{
            .entries =
                {
                    ContentBrowserEntry{
                        .kind = ContentBrowserEntryKind::Directory,
                        .absolutePath = "/project/assets/Props",
                        .displayName = "Props",
                    },
                    ContentBrowserEntry{
                        .kind = ContentBrowserEntryKind::Asset,
                        .absolutePath = "/project/assets/crate.horoasset",
                        .displayName = "Crate",
                        .assetType = "core.mesh",
                    },
                    ContentBrowserEntry{
                        .kind = ContentBrowserEntryKind::Asset,
                        .absolutePath = "/project/assets/wall.horoasset",
                        .displayName = "Wall",
                        .assetType = "core.texture",
                    },
                    ContentBrowserEntry{
                        .kind = ContentBrowserEntryKind::Asset,
                        .absolutePath = "/project/assets/hero.horoasset",
                        .displayName = "hero",
                        .assetType = "core.mesh",
                    },
                },
            .readable = true,
        };

        const auto searched = ProjectContentBrowserEntries(directory, {.name = "wALL"});
        REQUIRE((searched == std::vector<std::size_t>{2}));

        const auto meshes = ProjectContentBrowserEntries(directory, {.assetType = "core.mesh"});
        REQUIRE((meshes == std::vector<std::size_t>{0, 1, 3}));

        const auto byDescendingType = ProjectContentBrowserEntries(directory, {
                                                                                  .sortField = ContentBrowserSortField::Type,
                                                                                  .sortDirection = ContentBrowserSortDirection::Descending,
                                                                              });
        REQUIRE((byDescendingType == std::vector<std::size_t>{0, 2, 3, 1}));
    }

    TEST_CASE("Content Browser browse state owns filters and selection", "[unit][editor]") {
        using namespace Horo::Editor;

        ContentBrowserDirectory directory;
        directory.absoluteRootPath = AbsoluteTestPath("assets");
        directory.absoluteCurrentPath = directory.absoluteRootPath;
        directory.entries = {
            ContentBrowserEntry{
                .kind = ContentBrowserEntryKind::Directory,
                .absolutePath = AbsoluteTestPath("assets/Meshes"),
                .displayName = "Meshes",
            },
            ContentBrowserEntry{
                .kind = ContentBrowserEntryKind::Asset,
                .absolutePath = AbsoluteTestPath("assets/hero.horoasset"),
                .displayName = "Hero",
                .assetType = "core.mesh",
            },
            ContentBrowserEntry{
                .kind = ContentBrowserEntryKind::Asset,
                .absolutePath = AbsoluteTestPath("assets/music.horoasset"),
                .displayName = "Music",
                .assetType = "core.audio",
            },
        };

        AssetBrowserBrowseState browse;
        browse.search = {'h', 'e', 'r', 'o'};
        browse.assetTypeFilter = "core.mesh";
        const auto visible = browse.RefreshVisibleEntries(directory);
        REQUIRE(visible.size() == 1);
        CHECK(directory.entries[visible[0]].displayName == "Hero");

        browse.search.fill('\0');
        const auto typeFiltered = browse.RefreshVisibleEntries(directory);
        REQUIRE(typeFiltered.size() == 2);
        CHECK(directory.entries[typeFiltered[0]].kind == ContentBrowserEntryKind::Directory);

        browse.Select(directory.entries[1].absolutePath);
        CHECK(browse.SelectedPath() == directory.entries[1].absolutePath);
    }

    TEST_CASE("Revealing a recording clears filters and scrolls to its exact selection once", "[unit][editor]") {
        Horo::Editor::AssetBrowserBrowseState browse;
        browse.search.front() = 'x';
        browse.assetTypeFilter = "core.mesh";
        const auto recording = AbsoluteTestPath("assets/Recordings/take.wav");
        browse.RevealSelection(recording);
        CHECK(browse.SelectedPath() == recording);
        CHECK(browse.search.front() == '\0');
        CHECK(browse.assetTypeFilter.empty());
        CHECK_FALSE(browse.ConsumeReveal(AbsoluteTestPath("assets/other.wav")));
        CHECK(browse.ConsumeReveal(recording));
        CHECK_FALSE(browse.ConsumeReveal(recording));

        const Horo::Editor::ContentBrowserDirectory directory{
            .entries = {{.absolutePath = recording, .displayName = "Take"}},
        };
        browse.RevealSelection(recording);
        browse.search.front() = 'x';
        CHECK(browse.RefreshVisibleEntries(directory).empty());
        CHECK(browse.SelectedPath().empty());
        CHECK_FALSE(browse.ConsumeReveal(recording));
    }
}  // namespace
