#include "Horo/Editor/PartitionedWorldDocument.h"
#include "editor/document/WorldCompositionBrowser.h"

#include <array>
#include <catch2/catch_test_macros.hpp>

namespace Horo::Editor {
    class PartitionedWorldWorkspace;
}

namespace Horo::SceneSource {
    struct SceneObjectSnapshot;
}

namespace {
    namespace WS = Horo::WorldStreaming;
    namespace Editor = Horo::Editor;

    template <class T>
    concept Complete = requires { sizeof(T); };
    static_assert(!Complete<Editor::PartitionedWorldWorkspace>);
    static_assert(!Complete<Horo::SceneSource::SceneObjectSnapshot>);

    Horo::Assets::AssetId Asset(std::uint8_t value) {
        std::array<std::uint8_t, 16> bytes{};
        bytes.back() = value;
        return Horo::Assets::AssetId::FromBytes(bytes);
    }

    TEST_CASE("World browser queries canonical coverage through the metadata owner", "[editor][world_browser]") {
        using Horo::Math::WorldCoordinate64;
        const auto partition = WS::WorldPartitionId::Create(Asset(1).Bytes()).Value();
        const auto layer = WS::StreamingLayerId::Create(0).Value();
        const auto page = Asset(2);
        const auto revision = WS::WorldAuthoringRevision::Create(1).Value();
        const auto grid = WS::WorldCellQuantizationPolicy::Create({}, 1000, {-1, 1, -1, 1, -1, 1}, 1).Value();
        Editor::PartitionedWorldDocument document{.settings = {.partition = partition,
                                                               .bounds = {WorldCoordinate64::FromMillimeters(-1000, -1000, -1000),
                                                                          WorldCoordinate64::FromMillimeters(1999, 1999, 1999)},
                                                               .grid = grid},
                                                  .layers = {{.id = layer, .name = "Terrain"}},
                                                  .pages = {
                                                      {.head = {.partition = partition, .sourceAsset = page, .revision = revision},
                                                       .objects = {
                                                           {.descriptor = {.address = {.page = page, .object = 1},
                                                                           .revision = revision,
                                                                           .sourceAsset = Asset(3),
                                                                           .bounds = {WorldCoordinate64::FromMillimeters(-1, 0, 0),
                                                                                      WorldCoordinate64::FromMillimeters(1000, 0, 0)}},
                                                            .layer = layer}}}}};
        const std::array open{page};
        const auto rows = Editor::BuildWorldBrowserRows(document, open, {.search = "terrain", .status = Editor::WorldBrowserStatus::Open});
        REQUIRE(rows.HasValue());
        REQUIRE(rows.Value().layers.size() == 1);
        CHECK(rows.Value().layers.front().openObjects == 1);
        REQUIRE(rows.Value().cells.size() == 3);
        CHECK(rows.Value().cells.front().id.x == -1);
        CHECK(rows.Value().cells.back().id.x == 1);

        const auto bounded = Editor::BuildWorldBrowserRows(document, open, {.maximumCells = 2});
        REQUIRE(bounded.HasError());
        CHECK(bounded.ErrorValue().code.Value() == Editor::WorldDocumentErrors::Capacity.code.Value());
    }
}  // namespace
