#include "Horo/Application/VfxEffectImporter.h"
#include "Horo/Assets/AssetImportOperation.h"
#include "Horo/Assets/AssetRegistry.h"
#include "Horo/Foundation/JobSystem.h"
#include "OwnedTestDirectory.h"

#include <catch2/catch_test_macros.hpp>
#include <fstream>
#include <memory>
#include <stdexcept>

namespace Horo::Application {
    namespace {
        using namespace Assets;
        const auto Material = AssetId::FromBytes({1});
        const auto Texture = AssetId::FromBytes({2});
        const auto Child = AssetId::FromBytes({3});

        AssetRecord Record(const AssetId id, const std::string_view type) {
            const auto path = "assets/" + id.ToString() + ".horoasset";
            return {id, AssetTypeId::Parse(type).Value(), ProjectPath::Parse(path).Value(), ProjectPath::Parse(path + ".horo").Value()};
        }

        DecodedEffectImport Document() {
            return {{1, 2, 3}, {{Child, EffectReferenceKind::ChildEffect, "/children/0", 11},
                                {Texture, EffectReferenceKind::Texture, "/textures/0", 17},
                                {Material, EffectReferenceKind::Material, "/emitters/0/materialId", 29},
                                {Texture, EffectReferenceKind::Texture, "/textures/1", 34}}};
        }

        VfxEffectImporter::Decoder Decode(DecodedEffectImport document) {
            return [document = std::move(document)](const AssetImportInput &, const CancellationToken &) {
                return Result<DecodedEffectImport>::Success(document);
            };
        }
    }  // namespace

    TEST_CASE("An effect importer resolves each site with one immutable registry pin", "[assets][vfx][import]") {
        AssetRegistry registry;
        REQUIRE(registry.Publish({Record(Texture, "core.texture"), Record(Material, "core.material"),
                                  Record(Child, "core.vfx.effect")}).status == AssetRegistryBuildStatus::Complete);
        const VfxEffectImporter pinned{registry.Snapshot(), Decode(Document())};
        REQUIRE(registry.Publish({Record(Child, "core.material")}).status == AssetRegistryBuildStatus::Complete);
        const auto imported = pinned.Import({}, {});
        REQUIRE(imported.HasValue());
        CHECK(imported.Value().type.Value() == "core.vfx.effect");
        CHECK(imported.Value().editorPayload == Document().editorPayload);
        CHECK(imported.Value().dependencies == std::vector<AssetId>{Material, Texture, Child});
        const VfxEffectImporter replaced{registry.Snapshot(), Decode(Document())};
        const auto wrong = replaced.Import({}, {});
        REQUIRE(wrong.HasError());
        CHECK(wrong.ErrorValue().code.Value() == "asset.import.effect.type");
        REQUIRE(wrong.ErrorValue().diagnostics.size() == 1);
        CHECK(wrong.ErrorValue().diagnostics.front().path == "/children/0");
        CHECK(wrong.ErrorValue().diagnostics.front().location.line == 11);
    }

    TEST_CASE("Missing effect references stop the catalog operation before publication and retain navigation", "[assets][vfx][import]") {
        Tests::OwnedTestDirectory temp{"effect-import"};
        const auto source = temp.Path() / "smoke.vfx";
        std::ofstream{source} << "fixture";
        auto document = Document();
        std::string_view expected;
        SECTION("material") {
            document.references = {document.references[2]};
            expected = "core.material";
        }
        SECTION("texture") {
            document.references = {document.references[1]};
            expected = "core.texture";
        }
        SECTION("child effect") {
            document.references.resize(1);
            expected = "core.vfx.effect";
        }
        AssetRegistry registry;
        AssetImporterCatalog catalog;
        REQUIRE(catalog.Register({.contributionId = "test.effect",
                                  .packageId = "test",
                                  .moduleId = "test",
                                  .moduleVersion = "1.0.0",
                                  .version = "1.0.0",
                                  .fileExtensions = {"vfx"},
                                  .assetTypes = {AssetTypeId::Parse("core.vfx.effect").Value()},
                                  .strategy = std::make_shared<VfxEffectImporter>(registry.Snapshot(), Decode(document))}).HasValue());
        JobSystem jobs{JobSystemConfig{1, 8}};
        AssetImportOperation operation{jobs, catalog.Publish().Value()};
        REQUIRE(operation.Start({.projectRoot = temp.Path(), .sourceFiles = {source}}, {}).HasValue());
        const auto failed = operation.ImportSingleItem(0, {});
        REQUIRE(failed.HasValue());
        CHECK(failed.Value().phase == AssetImportPhase::Failed);
        CHECK_FALSE(failed.Value().canCommit);
        REQUIRE(failed.Value().items.size() == 1);
        const auto &item = failed.Value().items.front();
        CHECK_FALSE(item.result);
        CHECK(item.absoluteSourcePath == source);
        REQUIRE(item.diagnostics.size() == 1);
        const auto &diagnostic = item.diagnostics.front();
        const auto &reference = document.references.front();
        CHECK(diagnostic.code == "asset.import.effect.missing");
        CHECK(diagnostic.line == static_cast<int>(reference.line));
        CHECK(diagnostic.message.find(reference.field) != std::string::npos);
        CHECK(diagnostic.message.find(expected) != std::string::npos);
        CHECK(diagnostic.message.find(reference.asset.ToString()) != std::string::npos);
    }

    TEST_CASE("Effect import rejects malformed, excessive or cancelled decoder outputs", "[assets][vfx][import]") {
        auto document = Document();
        CancellationSource stop;
        SECTION("already cancelled") { stop.RequestCancellation(); }
        SECTION("invalid role") { document.references.front().kind = static_cast<EffectReferenceKind>(99); }
        SECTION("no source location") { document.references.front().line = 0; }
        SECTION("hidden field data") { document.references.front().field.push_back('\0'); }
        SECTION("no output") { document.editorPayload.clear(); }
        SECTION("too many sites") { document.references.resize(4097); }
        const VfxEffectImporter importer{{}, Decode(std::move(document))};
        const auto rejected = importer.Import({}, stop.Token());
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() != "asset.import.effect.missing");
    }
    TEST_CASE("Effect import validates repeated sites before collapsing dependency IDs", "[assets][vfx][import]") {
        AssetRegistry registry;
        REQUIRE(registry.Publish({Record(Texture, "core.texture")}).status == AssetRegistryBuildStatus::Complete);
        DecodedEffectImport document{{1}, {}};
        document.references.resize(4096, {Texture, EffectReferenceKind::Texture, "/texture", 1});
        const VfxEffectImporter valid{registry.Snapshot(), Decode(document)};
        const auto accepted = valid.Import({}, {});
        REQUIRE(accepted.HasValue());
        CHECK(accepted.Value().dependencies == std::vector<AssetId>{Texture});
        document.references.back() = {Texture, EffectReferenceKind::Material, "/material", 2};
        const VfxEffectImporter invalid{registry.Snapshot(), Decode(document)};
        const auto failed = invalid.Import({}, {});
        REQUIRE(failed.HasError());
        CHECK(failed.ErrorValue().code.Value() == "asset.import.effect.type");
        REQUIRE_FALSE(failed.ErrorValue().diagnostics.empty());
        CHECK(failed.ErrorValue().diagnostics.front().path == "/material");
    }

    TEST_CASE("Cancellation and decoder exceptions cannot produce a ready effect", "[assets][vfx][import]") {
        CancellationSource stop;
        SECTION("cancel during a decode without dependencies") {
            const VfxEffectImporter importer{{}, [&](const auto &, const auto &) {
                stop.RequestCancellation();
                return Result<DecodedEffectImport>::Success({{1}, {}});
            }};
            const auto result = importer.Import({}, stop.Token());
            REQUIRE(result.HasError());
            CHECK(result.ErrorValue().code.Value() == "assets.source.cancelled");
        }
        SECTION("throwing contribution") {
            const VfxEffectImporter importer{{}, [](const auto &, const auto &) -> Result<DecodedEffectImport> {
                throw std::runtime_error{"decoder failed"};
            }};
            const auto result = importer.Import({}, {});
            REQUIRE(result.HasError());
            CHECK(result.ErrorValue().code.Value() == "asset.import.effect.invalid");
        }
    }
}  // namespace Horo::Application
