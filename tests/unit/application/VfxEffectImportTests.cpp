#include "Horo/Application/VfxEffectImporter.h"
#include "Horo/Assets/AssetImportOperation.h"
#include "Horo/Assets/AssetRegistry.h"
#include "Horo/Foundation/JobSystem.h"
#include "OwnedTestDirectory.h"

#include <algorithm>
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
            return {{1, 2, 3},
                    {{Child, EffectReferenceKind::ChildEffect, "/children/0", 11},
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
        REQUIRE(registry.Publish({Record(Texture, "core.texture"), Record(Material, "core.material"), Record(Child, "core.vfx.effect")})
                    .status == AssetRegistryBuildStatus::Complete);
        const VfxEffectImporter pinned{registry.Snapshot(), Decode(Document())};
        REQUIRE(
            registry.Publish({Record(Texture, "core.texture"), Record(Material, "core.material"), Record(Child, "core.material")}).status ==
            AssetRegistryBuildStatus::Complete);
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
        AssetRegistry registry;
        std::vector<std::string_view> expected;
        SECTION("material") {
            document.references = {document.references[2]};
            expected = {"core.material"};
        }
        SECTION("texture") {
            document.references = {document.references[1]};
            expected = {"core.texture"};
        }
        SECTION("child effect") {
            document.references.resize(1);
            expected = {"core.vfx.effect"};
        }
        SECTION("mistyped child and all missing sites including repeated texture uses") {
            REQUIRE(registry.Publish({Record(Child, "core.material")}).status == AssetRegistryBuildStatus::Complete);
            expected = {"core.vfx.effect", "core.texture", "core.material", "core.texture"};
        }
        AssetImporterCatalog catalog;
        REQUIRE(catalog
                    .Register({.contributionId = "test.effect",
                               .packageId = "test",
                               .moduleId = "test",
                               .moduleVersion = "1.0.0",
                               .version = "1.0.0",
                               .fileExtensions = {"vfx"},
                               .assetTypes = {AssetTypeId::Parse("core.vfx.effect").Value()},
                               .strategy = std::make_shared<VfxEffectImporter>(registry.Snapshot(), Decode(document))})
                    .HasValue());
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
        REQUIRE(item.preparationError);
        const auto &error = *item.preparationError;
        const auto &summary = item.diagnostics.front();
        CHECK(summary.code == error.code.Value());
        CHECK(summary.message == error.message);
        CHECK(summary.line == static_cast<int>(document.references.front().line));
        REQUIRE(error.diagnostics.size() == document.references.size());
        CHECK(error.message == error.diagnostics.front().message);
        CHECK(error.code.Value() == error.diagnostics.front().code.Value());
        for (std::size_t i = 0; i < document.references.size(); ++i) {
            const auto &reference = document.references[i];
            const auto &diagnostic = error.diagnostics[i];
            const auto code = registry.Snapshot().Find(reference.asset) ? "asset.import.effect.type" : "asset.import.effect.missing";
            CHECK(diagnostic.code.Value() == code);
            CHECK(diagnostic.location.line == reference.line);
            CHECK(diagnostic.path == reference.field);
            CHECK(diagnostic.message.find(reference.field) != std::string::npos);
            CHECK(diagnostic.message.find(expected.at(i)) != std::string::npos);
            CHECK(diagnostic.message.find(reference.asset.ToString()) != std::string::npos);
        }
    }

    TEST_CASE("Effect import rejects malformed, excessive or cancelled decoder outputs", "[assets][vfx][import]") {
        auto document = Document();
        CancellationSource stop;
        SECTION("already cancelled") {
            stop.RequestCancellation();
        }
        SECTION("invalid role") {
            document.references.front().kind = static_cast<EffectReferenceKind>(99);
        }
        SECTION("no source location") {
            document.references.front().line = 0;
        }
        SECTION("hidden field data") {
            document.references.front().field.push_back('\0');
        }
        SECTION("no output") {
            document.editorPayload.clear();
        }
        SECTION("too many sites") {
            document.references.resize(4097);
        }
        const VfxEffectImporter importer{{}, Decode(std::move(document))};
        const auto rejected = importer.Import({}, stop.Token());
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() != "asset.import.effect.missing");
    }

    TEST_CASE("Malformed effect evidence discards partial missing-reference diagnostics", "[assets][vfx][import]") {
        auto document = Document();
        const auto lastLine = document.references.back().line;
        document.references.back().line = 0;
        const VfxEffectImporter malformed{{}, Decode(document)};
        const auto invalid = malformed.Import({}, {});
        REQUIRE(invalid.HasError());
        CHECK(invalid.ErrorValue().code.Value() == "asset.import.effect.invalid");
        CHECK(invalid.ErrorValue().diagnostics.empty());

        document.references.back().line = lastLine;
        const VfxEffectImporter corrected{{}, Decode(document)};
        const auto missing = corrected.Import({}, {});
        REQUIRE(missing.HasError());
        CHECK(missing.ErrorValue().code.Value() == "asset.import.effect.missing");
        REQUIRE(missing.ErrorValue().diagnostics.size() == document.references.size());
        CHECK(missing.ErrorValue().diagnostics.back().location.line == lastLine);
    }

    TEST_CASE("Effect import validates repeated sites before collapsing dependency IDs", "[assets][vfx][import]") {
        AssetRegistry registry;
        REQUIRE(registry.Publish({Record(Texture, "core.texture")}).status == AssetRegistryBuildStatus::Complete);
        DecodedEffectImport document{{1}, {}};
        document.references.resize(4096, {Texture, EffectReferenceKind::Texture, "/texture", 1});
        const VfxEffectImporter missing{{}, Decode(document)};
        const auto rejected = missing.Import({}, {});
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().diagnostics.size() == document.references.size());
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

    namespace {
        struct GraphFixture {
            using enum EffectGraphContext;
            static constexpr auto particles = EffectPortType::Particles;
            std::vector<EffectNodeSchema> catalog{{1, 1, Spawn, {}, {{5, particles}, {6, EffectPortType::Scalar}}},
                                                  {2, 1, Update, {{4, particles, true}}, {{5, particles}}},
                                                  {3, 1, Output, {{4, particles, true}}, {}}};
            EffectGraphSource graph{1,
                                    {{1, 3, 1, Output, 71}, {4, 2, 1, Update, 42}, {3, 2, 1, Update, 32}, {9, 1, 1, Spawn, 8}},
                                    {{4, 5, 1, 4, 80}, {3, 5, 4, 4, 81}, {9, 5, 3, 4, 82}}};
        };
    }  // namespace

    TEST_CASE("Effect graph import pins its node catalog and preserves the existing effect payload", "[assets][vfx][graph]") {
        GraphFixture f;
        const auto plan = PlanEffectGraph(f.graph, f.catalog);
        REQUIRE(plan.HasValue());
        CHECK(plan.Value() == std::vector<std::uint32_t>{9, 3, 4, 1});
        std::ranges::reverse(f.graph.nodes);
        std::ranges::reverse(f.graph.connections);
        std::ranges::reverse(f.catalog);
        CHECK(PlanEffectGraph(f.graph, f.catalog).Value() == plan.Value());
        const DecodedEffectImport source{{7, 1}, {}, f.graph};
        const VfxEffectImporter pinned{{}, Decode(source), f.catalog};
        ++f.catalog.front().version;
        const VfxEffectImporter replacement{{}, Decode(source), f.catalog};
        CHECK(replacement.Import({}, {}).HasError());
        CHECK(pinned.Import({}, {}).Value().editorPayload == source.editorPayload);
        const VfxEffectImporter missingGraph{{}, Decode({{7}, {}}), f.catalog};
        CHECK(missingGraph.Import({}, {}).HasError());
        const VfxEffectImporter missingCatalog{{}, Decode(source)};
        CHECK(missingCatalog.Import({}, {}).HasError());
    }

    TEST_CASE("A graph cycle reports an actual cyclic node even when the blocked output sorts first", "[assets][vfx][graph]") {
        GraphFixture f;
        f.graph.nodes.pop_back();
        f.graph.connections.back().sourceNode = 4;
        const VfxEffectImporter importer{{}, Decode({{7}, {}, f.graph}), f.catalog};
        const auto rejected = importer.Import({}, {});
        REQUIRE(rejected.HasError());
        const auto &error = rejected.ErrorValue();
        CHECK(error.code.Value() == "asset.import.effect.graph");
        REQUIRE(error.diagnostics.size() == 1);
        CHECK(error.diagnostics.front().path == "/nodes/4");
        CHECK(error.diagnostics.front().location.line == 42);
        CHECK(error.message.find("cycle") != std::string::npos);
    }

    TEST_CASE("A broken effect graph connection locates its surviving endpoint and identifies the missing node", "[assets][vfx][graph]") {
        GraphFixture f;
        auto &edge = f.graph.connections.back();
        const auto check = [&](const char *missing, const char *connection, const char *path) {
            const VfxEffectImporter importer{{}, Decode({{7}, {}, f.graph}), f.catalog};
            const auto result = importer.Import({}, {});
            REQUIRE(result.HasError());
            const auto &error = result.ErrorValue();
            CHECK(error.code.Value() == "asset.import.effect.graph");
            REQUIRE(error.diagnostics.size() == 1);
            const auto &note = error.diagnostics.front();
            CHECK(note.location.line == edge.line);
            CHECK(note.path == path);
            CHECK(note.message.find(missing) != std::string::npos);
            CHECK(note.message.find(connection) != std::string::npos);
        };
        SECTION("missing source") {
            edge.sourceNode = 98;
            check("source node", "98:5 to 3:4", "/nodes/3");
        }
        SECTION("missing target") {
            edge.targetNode = 99;
            check("target node", "9:5 to 99:4", "/nodes/9");
        }
        SECTION("both missing") {
            edge.sourceNode = 98;
            edge.targetNode = 99;
            check("source and target nodes", "98:5 to 99:4", "/");
        }
    }

    TEST_CASE("Invalid effect topology never prepares editor bytes", "[assets][vfx][graph]") {
        GraphFixture f;
        SECTION("source version") {
            ++f.graph.version;
        }
        SECTION("unknown node") {
            f.graph.nodes[1].type = 33;
        }
        SECTION("duplicate node") {
            f.graph.nodes.push_back(f.graph.nodes.back());
        }
        SECTION("wrong context") {
            f.graph.nodes.back().context = EffectGraphContext::Update;
        }
        SECTION("unconnected required input") {
            f.graph.connections.pop_back();
        }
        SECTION("wrong type") {
            f.graph.connections.back().sourcePort = 6;
        }
        SECTION("missing output") {
            f.graph.connections.back().sourcePort = 98;
        }
        SECTION("missing input") {
            f.graph.connections.back().targetPort = 98;
        }
        SECTION("missing endpoint") {
            f.graph.connections.back().targetNode = 98;
        }
        SECTION("missing location") {
            f.graph.connections.back().line = 0;
        }
        SECTION("duplicate writer") {
            f.graph.connections.push_back(f.graph.connections.back());
        }
        SECTION("orphan") {
            f.graph.nodes.push_back({8, 1, 1, EffectGraphContext::Spawn, 9});
        }
        SECTION("ambiguous catalog") {
            f.catalog.push_back(f.catalog.back());
        }
        SECTION("unknown port type") {
            f.catalog.front().outputs[0].type = static_cast<EffectPortType>(99);
        }
        SECTION("duplicate port") {
            f.catalog.front().outputs[1].id = 5;
        }
        SECTION("output cannot drive another context") {
            f.catalog.back().outputs.push_back({1, EffectPortType::Particles});
        }
        const VfxEffectImporter importer{{}, Decode({{7}, {}, f.graph}), f.catalog};
        const auto result = importer.Import({}, {});
        REQUIRE(result.HasError());
        CHECK(result.ErrorValue().code.Value() == "asset.import.effect.graph");
        REQUIRE(result.ErrorValue().diagnostics.size() == 1);
    }

    TEST_CASE("Effect imports report the same missing input across equivalent catalog and graph permutations", "[assets][vfx][graph]") {
        GraphFixture f;
        auto &inputs = f.catalog.back().inputs;
        inputs.push_back({2, EffectPortType::Scalar, true});
        inputs.push_back({1, EffectPortType::Color});
        inputs.push_back({7, EffectPortType::Vector, true});
        f.graph.connections.erase(f.graph.connections.begin());
        const auto diagnose = [&] {
            const VfxEffectImporter importer{{}, Decode({{7}, {}, f.graph}), f.catalog};
            const auto imported = importer.Import({}, {});
            REQUIRE(imported.HasError());
            const auto &error = imported.ErrorValue();
            CHECK(error.code.Value() == "asset.import.effect.graph");
            REQUIRE(error.diagnostics.size() == 1);
            const auto &note = error.diagnostics.front();
            CHECK(note.location.line == 71);
            CHECK(note.path == "/nodes/1");
            CHECK(note.message.find("input 2 ") != std::string::npos);
            return note.message;
        };
        const auto first = diagnose();
        std::ranges::reverse(inputs);
        std::ranges::reverse(f.catalog);
        std::ranges::reverse(f.graph.nodes);
        std::ranges::reverse(f.graph.connections);
        const auto reordered = diagnose();
        CHECK(reordered == first);
    }

    TEST_CASE("Effect graph planning admits an exact-capacity chain and rejects one excess record", "[assets][vfx][graph][budget]") {
        GraphFixture f;
        using enum EffectGraphContext;
        auto &graph = f.graph;
        graph.nodes = {{1, 1, 1, Spawn, 1}};
        graph.connections.clear();
        for (std::uint32_t id = 2; id <= EffectGraphSource::MaximumNodes; ++id) {
            const bool last = id == EffectGraphSource::MaximumNodes;
            graph.nodes.push_back({id, last ? 3U : 2U, 1, last ? Output : Update, id});
            graph.connections.push_back({id - 1, 5, id, 4, id});
        }
        auto &inputs = f.catalog[1].inputs;
        for (std::uint32_t i = 1; i < EffectGraphSource::MaximumPortsPerDirection; ++i)
            inputs.push_back({4 + i, EffectPortType::Particles});
        for (std::uint32_t id = 2; graph.connections.size() < EffectGraphSource::MaximumConnections; ++id) {
            for (std::size_t i = 1; i < inputs.size() && graph.connections.size() < EffectGraphSource::MaximumConnections; ++i)
                graph.connections.push_back({1, 5, id, inputs[i].id, id});
        }
        std::ranges::reverse(graph.nodes);
        std::ranges::reverse(graph.connections);
        const auto plan = PlanEffectGraph(graph, f.catalog);
        REQUIRE(plan.HasValue());
        REQUIRE(plan.Value().size() == EffectGraphSource::MaximumNodes);
        CHECK(std::ranges::is_sorted(plan.Value()));
        SECTION("excess node") {
            graph.nodes.push_back(graph.nodes.front());
        }
        SECTION("excess connection") {
            graph.connections.push_back(graph.connections.front());
        }
        SECTION("excess input") {
            inputs.push_back({100, EffectPortType::Particles});
        }
        SECTION("excess catalog") {
            f.catalog.resize(EffectGraphSource::MaximumNodes + 1);
        }
        const auto rejected = PlanEffectGraph(graph, f.catalog);
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == "assets.source.limit");
    }

    TEST_CASE("Full graph cycle and cancellation return no partial plan", "[assets][vfx][graph][budget]") {
        GraphFixture f;
        auto &graph = f.graph;
        graph.nodes.clear();
        graph.connections.clear();
        constexpr std::uint32_t count = EffectGraphSource::MaximumNodes;
        for (std::uint32_t id = 1; id <= count; ++id) {
            graph.nodes.push_back({id, 2, 1, EffectGraphContext::Update, id});
            graph.connections.push_back({id, 5, id % count + 1, 4, id});
        }
        const auto cycle = PlanEffectGraph(graph, f.catalog);
        REQUIRE(cycle.HasError());
        REQUIRE(cycle.ErrorValue().diagnostics.size() == 1);
        CHECK(cycle.ErrorValue().diagnostics.front().path == "/nodes/1");
        CancellationSource stop;
        stop.RequestCancellation();
        const auto cancelled = PlanEffectGraph(graph, f.catalog, stop.Token());
        REQUIRE(cancelled.HasError());
        CHECK(cancelled.ErrorValue().code.Value() == "assets.source.cancelled");
    }

    TEST_CASE("An incompatible effect graph is terminal before the catalog import can commit", "[assets][vfx][graph][operation]") {
        Tests::OwnedTestDirectory temp{"graph-import"};
        const auto source = temp.Path() / "smoke.vfx";
        std::ofstream{source} << "fixture";
        GraphFixture f;
        int expectedLine = 42;
        SECTION("node provider version mismatch") {
            ++f.graph.nodes[1].version;
        }
        SECTION("required connection removed") {
            f.graph.connections.erase(f.graph.connections.begin());
            expectedLine = 71;
        }
        const auto strategy = std::make_shared<VfxEffectImporter>(AssetRegistrySnapshot{}, Decode({{7}, {}, f.graph}), f.catalog);
        AssetImporterCatalog catalog;
        REQUIRE(catalog
                    .Register({.contributionId = "test.graph",
                               .packageId = "test",
                               .moduleId = "test",
                               .moduleVersion = "1.0.0",
                               .version = "1.0.0",
                               .fileExtensions = {"vfx"},
                               .assetTypes = {AssetTypeId::Parse("core.vfx.effect").Value()},
                               .strategy = strategy})
                    .HasValue());
        JobSystem jobs{JobSystemConfig{1, 8}};
        AssetImportOperation operation{jobs, catalog.Publish().Value()};
        REQUIRE(operation.Start({.projectRoot = temp.Path(), .sourceFiles = {source}}, {}).HasValue());
        const auto failed = operation.ImportSingleItem(0, {});
        REQUIRE(failed.HasValue());
        CHECK_FALSE(failed.Value().canCommit);
        REQUIRE(failed.Value().phase == AssetImportPhase::Failed);
        REQUIRE(failed.Value().items.size() == 1);
        const auto &item = failed.Value().items.front();
        CHECK_FALSE(item.result);
        CHECK(item.absoluteSourcePath == source);
        REQUIRE(item.diagnostics.size() == 1);
        CHECK(item.diagnostics.front().code == "asset.import.effect.graph");
        CHECK(item.diagnostics.front().line == expectedLine);
    }
}  // namespace Horo::Application
