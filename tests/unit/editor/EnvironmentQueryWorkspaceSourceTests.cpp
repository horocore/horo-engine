#include "Horo/AI/BuiltinQuerySchema.h"
#include "Horo/AI/EnvironmentQueryAuthoring.h"
#include "Horo/AI/EnvironmentQuerySourceCodec.h"
#include "Horo/Assets/AssetCookInputSnapshot.h"
#include "Horo/Assets/AssetRegistry.h"
#include "Horo/Editor/EditorSurfaceIdentity.h"
#include "OwnedTestDirectory.h"
#include "editor/screens/workspace/ai/queries/EnvironmentQuerySavedSource.h"
#include "editor/screens/workspace/ai/queries/EnvironmentQueryWorkspaceDocument.h"
#include "editor/screens/workspace/ai/queries/EnvironmentQueryWorkspaceSource.h"

#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <format>
#include <fstream>
#include <string>
#include <string_view>

namespace {
    using namespace Horo;
    using namespace Horo::AI;
    using namespace Horo::Editor;
    namespace Source = EnvironmentQueryWorkspaceSource;

    /** @brief Writes exact fixture bytes before native source capture. */
    void WriteFixtureBytes(const std::filesystem::path &path, const std::string_view bytes) {
        std::ofstream output{path, std::ios::binary};
        output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        output.close();
        REQUIRE(output.good());
    }
}  // namespace

TEST_CASE("A registered Environment Query source projects native settings from its saved bytes", "[unit][editor][eqs][native]") {
    const Tests::OwnedTestDirectory directory{"eqs-saved-source"};
    const auto root = std::filesystem::canonical(directory.Path());
    const std::string sourcePath{"assets/cover query.horo_eqs"};
    const auto sourceFile = root / sourcePath;
    REQUIRE(std::filesystem::create_directory(sourceFile.parent_path()));

    const auto query =
        CreateBuiltinLatticeQuery(QueryId::Create(14).Value(), QueryStageId::Create(41).Value(), QueryResultSchemaId::Create(8).Value(),
                                  "Cover query", {.stepMillimeters = 500, .outerSteps = 3}, 9);
    REQUIRE(query.HasValue());
    const auto encoded = EnvironmentQuerySourceCodec::Encode(query.Value());
    REQUIRE(encoded.HasValue());
    const auto &bytes = encoded.Value();
    WriteFixtureBytes(sourceFile, {reinterpret_cast<const char *>(bytes.data()), bytes.size()});

    const auto asset = Assets::AssetId::FromBytes({7});
    const auto sidecar =
        std::format(R"({{"schemaVersion":1,"assetId":"{}","assetType":"{}"}})", asset.ToString(), EnvironmentQuerySourceAssetType);
    const auto sidecarFile = root / (sourcePath + ".horo");
    WriteFixtureBytes(sidecarFile, sidecar);

    Assets::AssetRegistry registry;
    const auto rebuilt = Assets::RebuildAssetRegistry(registry, root, Assets::AssetRegistryOpenMode::ReadOnly);
    REQUIRE(rebuilt.HasValue());
    REQUIRE(rebuilt.Value().status == Assets::AssetRegistryBuildStatus::Complete);
    const auto publication = registry.Snapshot();
    const auto *record = publication.Find(asset);
    REQUIRE(record);

    const auto captured = Source::CaptureQuerySource(root, publication, asset);
    REQUIRE(captured.HasValue());
    REQUIRE(captured.Value().Sources().size() == 1);
    const auto *pinned = captured.Value().Find(asset);
    REQUIRE(pinned);
    CHECK(pinned->bytes == bytes);
    CHECK(captured.Value().VerifyUnchanged().HasValue());
    const auto sidecarIdentity = Source::CaptureQuerySidecar(root, *record);
    REQUIRE(sidecarIdentity.HasValue());
    CHECK(sidecarIdentity.Value().exists);
    CHECK(sidecarIdentity.Value().bytes == sidecar.size());

    const auto loaded = EnvironmentQuerySourceCodec::Decode(pinned->bytes);
    REQUIRE(loaded.HasValue());
    const auto schema = CaptureBuiltinQuerySchema();
    REQUIRE(schema.HasValue());
    const auto emptySchema = QuerySchemaRegistry::Capture({});
    REQUIRE(emptySchema.HasValue());
    CHECK(Source::DescriptorAvailability(loaded.Value(), nullptr) == QueryDescriptorAvailability::RegistryUnavailable);
    CHECK(Source::DescriptorAvailability(loaded.Value(), &emptySchema.Value()) == QueryDescriptorAvailability::Incompatible);
    CHECK(Source::DescriptorAvailability(loaded.Value(), &schema.Value()) == QueryDescriptorAvailability::Validated);
    CHECK(Source::ReadEditableSettings(loaded.Value(), emptySchema.Value()).HasError());
    const auto settings = Source::ReadEditableSettings(loaded.Value(), schema.Value());
    REQUIRE(settings.HasValue());

    const auto key = SourceDocumentId::Parse(sourcePath);
    REQUIRE(key.HasValue());
    EnvironmentQueryWorkspaceDocument document{.identity = {{DocumentKind::EnvironmentQuery, key.Value()},
                                                            DocumentInstanceId::Create(1).Value()},
                                               .asset = asset};
    CHECK(Source::RegisteredQueryDocument(document, publication));
    document.perception.emplace();
    Source::SetEditableSettings(document, settings.Value());
    REQUIRE(document.settings);
    CHECK_FALSE(document.perception);
    CHECK(document.settings->lattice.stepMillimeters == 500);
    CHECK(document.settings->lattice.outerSteps == 3);
    CHECK(document.settings->maximumResults == 9);

    document.identity.key.source = SourceDocumentId::Parse("assets/relocated.horo_eqs").Value();
    CHECK_FALSE(Source::RegisteredQueryDocument(document, publication));
}
