#pragma once

#include "Horo/Editor/PCGGraphDocument.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstdint>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace Horo::Editor::PCGDocumentTestSupport {
    template <typename T> T Id(std::uint64_t value) {
        return T::Create(value).Value();
    }

    inline Assets::AssetId Asset(unsigned char value = 1) {
        std::array<std::uint8_t, 16> bytes{};
        bytes[15] = value;
        return Assets::AssetId::FromBytes(bytes);
    }

    inline PCGDocumentCatalog Catalog(std::uint64_t revision = 1) {
        return {.revision = revision, .types = {{Id<PCG::NodeTypeId>(1), {1, 0}, {1, 0}}}};
    }

    inline PCG::PCGGraphSourceData Graph(std::uint64_t revision = 1, std::uint64_t seed = 11) {
        PCG::PCGGraphSourceData data;
        data.generation = {Id<PCG::GraphId>(1), Id<PCG::GraphRevision>(revision)};
        data.deterministicSeed = seed;
        data.nodes = {{Id<PCG::NodeId>(1),
                       Id<PCG::NodeTypeId>(1),
                       {1, 0},
                       {{Id<PCG::PinId>(1), PCG::PCGPinDirection::Input, PCG::PCGPinType::Scalar, PCG::PCGPinCardinality::Single,
                         PCG::PCGGraphValue{2.0}},
                        {Id<PCG::PinId>(2), PCG::PCGPinDirection::Output, PCG::PCGPinType::Scalar, PCG::PCGPinCardinality::Multiple, {}}},
                       {1, 2}},
                      {Id<PCG::NodeId>(2),
                       Id<PCG::NodeTypeId>(1),
                       {1, 0},
                       {{Id<PCG::PinId>(3), PCG::PCGPinDirection::Input, PCG::PCGPinType::Scalar, PCG::PCGPinCardinality::Single, {}}},
                       {3}}};
        data.edges = {{Id<PCG::EdgeId>(1), Id<PCG::NodeId>(1), Id<PCG::PinId>(2), Id<PCG::NodeId>(2), Id<PCG::PinId>(3)}};
        data.exposedInputs = {{Id<PCG::ExposedInputId>(1), "world.density", Id<PCG::NodeId>(1), Id<PCG::PinId>(1), 3.0}};
        return data;
    }

    inline Assets::AssetSourceCapture Capture(PCG::PCGGraphSourceData data = Graph()) {
        const auto catalog = Catalog();
        const PCG::PCGGraphSourceContext context{.unknownNodePolicy = PCG::PCGUnknownNodePolicy::PreserveInert,
                                                 .supportedNodeTypes = catalog.types};
        auto graph = PCG::PCGGraphAsset::Create(std::move(data), context);
        REQUIRE(graph.HasValue());
        auto encoded = PCG::SerializePCGGraphAsset(graph.Value());
        REQUIRE(encoded.HasValue());
        const auto bytes = std::as_bytes(std::span(encoded.Value()));
        return {{true, bytes.size(), ComputeSha256(bytes)}, {bytes.begin(), bytes.end()}};
    }

    inline DocumentIdentity Identity(std::uint64_t instance = 1, std::string_view path = "assets/graphs/图 test.hpcg") {
        return {{DocumentKind::PCGGraph, SourceDocumentId::Parse(path).Value()}, Id<DocumentInstanceId>(instance)};
    }

    inline PCGDocumentCommand Fence(const PCGDocumentSnapshot &snapshot) {
        return {.session = snapshot.session,
                .expectedRevision = snapshot.revision,
                .catalogRevision = snapshot.catalogRevision,
                .canEdit = true};
    }

    inline PCGDocumentCommand Edit(const PCGDocumentSnapshot &snapshot, std::uint64_t seed) {
        auto command = Fence(snapshot);
        command.operations = {SetPCGGraphPolicy{PCG::PCGGenerationMode::Offline, seed}};
        return command;
    }

    template <typename T> void ErrorIs(const Result<T> &result, const ErrorCodeDescriptor &code) {
        REQUIRE(result.HasError());
        CHECK(result.ErrorValue().code.Value() == code.code.Value());
        CHECK(result.ErrorValue().domain.Value() == code.domain.Value());
    }

    // Synthetic current-layout fixture only; this does not define a production legacy migration mapping.
    class SyntheticMigrator final : public PCG::IPCGGraphSourceMigrator {
    public:
        Result<std::vector<std::uint8_t>> Migrate(std::span<const std::uint8_t> bytes, PCG::PCGGraphSchemaVersion from,
                                                  PCG::PCGGraphSchemaVersion to, std::size_t maximum) const override {
            REQUIRE(from == PCG::PCGGraphSchemaVersion{1, 0});
            REQUIRE(to == PCG::PCGGraphSchemaVersion{1, 1});
            REQUIRE(bytes.size() <= maximum);
            std::vector<std::uint8_t> result(bytes.begin(), bytes.end());
            result[7] = 1;
            if (invalidOutput)
                result.push_back(0);
            return Result<std::vector<std::uint8_t>>::Success(std::move(result));
        }

        bool invalidOutput{};
    };
}  // namespace Horo::Editor::PCGDocumentTestSupport
