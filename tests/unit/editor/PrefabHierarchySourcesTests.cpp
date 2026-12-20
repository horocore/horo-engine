#include "Horo/Prefab/PrefabErrors.h"
#include "PrefabHierarchyTestSupport.h"

#include <catch2/generators/catch_generators.hpp>

namespace Horo::Editor {
    using namespace PrefabHierarchyTestSupport;

    namespace {
        /** @brief Writes a canonical dependency pair separately from publishing its registry identity. */
        Prefab::PrefabSourceRevision WriteDependency(const Project &project, const Assets::AssetRecord &record) {
            const auto child =
                ScenePrefabDocument(record.id, {{.localId = {0}, .name = "Nested root"},
                                                {.localId = {1}, .parentLocalId = Prefab::LocalObjectId{0}, .name = "Nested member"}});
            const auto bytes = child.SerializeCanonical().Value();
            std::ofstream(project.directory.path / record.sourcePath.String(), std::ios::binary) << bytes;
            std::ofstream(project.directory.path / record.metadataPath.String())
                << "{\"schemaVersion\":1,\"assetId\":\"" << record.id.ToString() << "\",\"assetType\":\"core.prefab\"}";
            return {ScenePrefabVersion(), ComputeSha256(std::as_bytes(std::span{bytes}))};
        }
    }  // namespace

    TEST_CASE("Hierarchy source capture reads only typed source closure and fences changed bytes", "[editor][prefab][hierarchy][native]") {
        Project project;
        const std::array roots{project.asset};
        auto captured = project.Capture(project.registry.Snapshot(), roots, ScenePrefabLimits(), {});
        REQUIRE(captured.HasValue());
        CHECK(captured.Value().sources.inputs.Registry().Revision() == project.registry.Snapshot().Revision());
        REQUIRE(captured.Value().sources.inputs.Sources().size() == 1);
        CHECK(captured.Value().sources.inputs.VerifyUnchanged().HasValue());
        project.WriteSource("Changed source");
        CHECK(captured.Value().sources.inputs.VerifyUnchanged().HasError());
        const auto candidate = captured.Value().sources.resolver.Resolve(project.asset, project.instance, ScenePrefabLimits());
        REQUIRE(candidate.HasValue());
        CHECK(candidate.Value().Objects().front().object.name == "Source root");
    }

    TEST_CASE("Hierarchy source capture preserves canonical size support and rejects unreadable identities",
              "[editor][prefab][hierarchy][native]") {
        Project project;
        const std::array roots{project.asset};
        CancellationSource cancellation;
        bool accepted{};
        SECTION("larger than query capability budget") {
            std::ofstream padding(project.source, std::ios::binary | std::ios::app);
            padding << std::string(2U * 1024U * 1024U, ' ');
            padding.close();
            accepted = true;
        }
        SECTION("deleted source") {
            REQUIRE(std::filesystem::remove(project.source));
        }
        SECTION("identity mismatch") {
            std::ofstream(project.source.string() + ".horo")
                << R"({"schemaVersion":1,"assetId":"00000000-0000-0000-0000-000000000002","assetType":"core.prefab"})";
        }
        SECTION("malformed source") {
            std::ofstream(project.source) << "{";
        }
        SECTION("cancelled") {
            cancellation.RequestCancellation();
        }
        const auto result = project.Capture(project.registry.Snapshot(), roots, ScenePrefabLimits(), cancellation.Token());
        CHECK(result.HasValue() == accepted);
        CHECK(project.registry.Snapshot().Records().size() == 1);
    }

    TEST_CASE("Hierarchy capture validates every selected prefab root before reading source pairs", "[editor][prefab][hierarchy][native]") {
        Project project;
        const auto target = PrefabAsset(2).Asset();
        const std::array roots{project.asset, target, target};
        const bool mistyped = GENERATE(false, true);
        const Assets::AssetRecord mesh{target, Assets::AssetTypeId::Parse("core.mesh").Value(),
                                       ProjectPath::Parse("assets/mesh.obj").Value(), ProjectPath::Parse("assets/mesh.obj.horo").Value()};
        if (mistyped)
            REQUIRE(project.registry.Publish({project.record, mesh}).status == Assets::AssetRegistryBuildStatus::Complete);
        const auto registry = project.registry.Snapshot();
        // An unreadable earlier source must not mask a root identity error.
        REQUIRE(std::filesystem::remove(project.source));
        CancellationSource stop;
        stop.RequestCancellation();
        const auto cancelled = project.Capture(registry, roots, ScenePrefabLimits(), stop.Token());
        REQUIRE(cancelled.HasError());
        CHECK(cancelled.ErrorValue().code.Value() == Prefab::PrefabErrors::Cancelled.code.Value());

        const auto rejected = project.Capture(registry, roots, ScenePrefabLimits(), {});
        REQUIRE(rejected.HasError());
        const auto &reason = mistyped ? Prefab::PrefabErrors::DependencyTypeMismatch : Prefab::PrefabErrors::DependencyUnavailable;
        CHECK(rejected.ErrorValue().code.Value() == reason.code.Value());
        REQUIRE(rejected.ErrorValue().diagnostics.size() == 1);
        const auto &diagnostic = rejected.ErrorValue().diagnostics.front();
        CHECK(diagnostic.code.Value() == reason.code.Value());
        CHECK(diagnostic.path == "/roots");
        CHECK(diagnostic.location.source == (mistyped ? std::string{mesh.sourcePath.String()} : target.ToString()));
        CHECK(diagnostic.message.find(target.ToString()) != std::string::npos);
        CHECK(project.registry.Snapshot().Revision() == registry.Revision());

        project.WriteSource("Source root");
        const auto repaired = ScenePrefabRecord(target, "repaired");
        WriteDependency(project, repaired);
        REQUIRE(project.registry.Publish({project.record, repaired}).status == Assets::AssetRegistryBuildStatus::Complete);
        const auto retry = project.Capture(project.registry.Snapshot(), roots, ScenePrefabLimits(), {});
        REQUIRE(retry.HasValue());
        CHECK(retry.Value().sources.inputs.Sources().size() == 2);
        CHECK(diagnostic.message.find(target.ToString()) != std::string::npos);
    }

    TEST_CASE("Hierarchy capture identifies the exact owner of missing and mistyped prefab dependencies",
              "[editor][prefab][hierarchy][native]") {
        Project project;
        const auto dependency = PrefabAsset(2);
        const auto target = dependency.Asset();
        const auto child = ScenePrefabRecord(target, "dependency");
        const auto revision = WriteDependency(project, child);
        const bool variant = GENERATE(false, true);
        Prefab::PrefabDocumentData data{.projectVersion = ScenePrefabVersion(), .assetId = project.asset, .referencedAssets = {target}};
        if (variant)
            data.composition = Prefab::PrefabComposition{.variantParent = dependency, .variantAuthoredAgainst = revision};
        else {
            data.objects.push_back({.localId = {0}, .name = "Owner"});
            data.composition = Prefab::PrefabComposition{
                .nestedPlacements = {{.placementLocalId = {17}, .sourcePrefab = dependency, .authoredAgainst = revision}}};
        }
        auto owner = Prefab::PrefabDocument::Create(std::move(data), ScenePrefabLimits());
        REQUIRE(owner.HasValue());
        const auto encoded = owner.Value().SerializeCanonical().Value();
        std::ofstream(project.source, std::ios::binary | std::ios::trunc) << encoded;
        const bool mistyped = GENERATE(false, true);
        if (mistyped) {
            const Assets::AssetRecord mesh{target, Assets::AssetTypeId::Parse("core.mesh").Value(),
                                           ProjectPath::Parse("assets/mesh.obj").Value(),
                                           ProjectPath::Parse("assets/mesh.obj.horo").Value()};
            REQUIRE(project.registry.Publish({project.record, mesh}).status == Assets::AssetRegistryBuildStatus::Complete);
        }
        const auto registry = project.registry.Snapshot();
        const std::array roots{project.asset};
        const auto result = project.Capture(registry, roots, ScenePrefabLimits(), {});
        REQUIRE(result.HasError());
        const auto &error = result.ErrorValue();
        const auto &reason = mistyped ? Prefab::PrefabErrors::DependencyTypeMismatch : Prefab::PrefabErrors::DependencyUnavailable;
        CHECK(error.code.Value() == reason.code.Value());
        REQUIRE(error.diagnostics.size() == 1);
        const auto &diagnostic = error.diagnostics.front();
        CHECK(diagnostic.code.Value() == reason.code.Value());
        CHECK(diagnostic.location.source == project.record.sourcePath.String());
        CHECK(diagnostic.path == (variant ? "/composition/variantParent" : "/composition/nestedPlacements"));
        CHECK(diagnostic.message.find(target.ToString()) != std::string::npos);
        if (!variant)
            CHECK(diagnostic.message.find("placement=17") != std::string::npos);
        CHECK(project.registry.Snapshot().Revision() == registry.Revision());

        REQUIRE(project.registry.Publish({project.record, child}).status == Assets::AssetRegistryBuildStatus::Complete);
        const auto repaired = project.Capture(project.registry.Snapshot(), roots, ScenePrefabLimits(), {});
        REQUIRE(repaired.HasValue());
        CHECK(repaired.Value().sources.inputs.Sources().size() == 2);
        CHECK(diagnostic.message.find(target.ToString()) != std::string::npos);
    }

    TEST_CASE("Hierarchy source capture follows actual nested edges and retains source-qualified identities",
              "[editor][prefab][hierarchy][native]") {
        Project project;
        const auto childAsset = PrefabAsset(2).Asset();
        const auto childRecord = ScenePrefabRecord(childAsset, "nested");
        const auto childRevision = WriteDependency(project, childRecord);
        auto parent =
            Prefab::PrefabDocument::Create({.projectVersion = ScenePrefabVersion(),
                                            .assetId = project.asset,
                                            .objects = {{.localId = {0}, .name = "Outer root"}},
                                            .composition =
                                                Prefab::PrefabComposition{.nestedPlacements = {{.placementLocalId = {1},
                                                                                                .sourcePrefab = PrefabAsset(2),
                                                                                                .authoredAgainst = childRevision}}},
                                            .referencedAssets = {childAsset}},
                                           ScenePrefabLimits());
        REQUIRE(parent.HasValue());
        std::ofstream(project.source, std::ios::trunc) << parent.Value().SerializeCanonical().Value();
        REQUIRE(project.registry.Publish({project.record, childRecord}).status == Assets::AssetRegistryBuildStatus::Complete);
        const std::array roots{project.asset};
        auto captured = project.Capture(project.registry.Snapshot(), roots, ScenePrefabLimits(), {});
        REQUIRE(captured.HasValue());
        CHECK(captured.Value().sources.inputs.Sources().size() == 2);
        auto candidate = captured.Value().sources.resolver.Resolve(project.asset, project.instance, ScenePrefabLimits());
        REQUIRE(candidate.HasValue());
        REQUIRE(candidate.Value().Objects().size() == 3);
        CHECK(candidate.Value().Objects().back().sourcePrefab == childAsset);
        CHECK(candidate.Value().Objects().back().key.instance == project.instance);
        CHECK(candidate.Value().Objects().back().parent.has_value());
        CHECK(candidate.Value().Objects().back().key.object != candidate.Value().Objects().front().key.object);
    }
}  // namespace Horo::Editor
