#include "../../../support/AllocationProbe.h"
#include "Horo/PCG/PCGErrors.h"
#include "Horo/PCG/PCGGraphAsset.h"

#include <algorithm>
#include <array>
#include <bit>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace Horo::PCG {
    namespace {
        template <typename Identity> Identity Id(const std::uint64_t value) {
            auto id = Identity::Create(value);
            REQUIRE(id.HasValue());
            return id.Value();
        }

        const std::array<PCGNodeTypeSupport, 2> &SupportedTypes() {
            static const std::array types{PCGNodeTypeSupport{Id<NodeTypeId>(1), {1, 0}, {1, 2}},
                                          PCGNodeTypeSupport{Id<NodeTypeId>(2), {2, 0}, {2, 0}}};
            return types;
        }

        PCGGraphSourceContext Context(const PCGUnknownNodePolicy unknownPolicy = PCGUnknownNodePolicy::Reject) {
            return {.tier = PCGOperationalTier::Baseline,
                    .unknownNodePolicy = unknownPolicy,
                    .admission = PCGGraphSourceAdmissionState::Accepting,
                    .limits = {},
                    .supportedNodeTypes = SupportedTypes()};
        }

        PCGGraphPin InputPin(const std::uint64_t id, const PCGPinType type = PCGPinType::Scalar,
                             const PCGPinCardinality cardinality = PCGPinCardinality::Single,
                             std::optional<PCGGraphValue> value = PCGGraphValue{2.0}) {
            return {Id<PinId>(id), PCGPinDirection::Input, type, cardinality, std::move(value)};
        }

        PCGGraphPin OutputPin(const std::uint64_t id, const PCGPinType type = PCGPinType::Scalar) {
            return {Id<PinId>(id), PCGPinDirection::Output, type, PCGPinCardinality::Multiple, std::nullopt};
        }

        PCGGraphNode Node(const std::uint64_t id, const NodeTypeId type, const PCGNodeTypeVersion version, std::vector<PCGGraphPin> pins,
                          std::vector<std::uint8_t> payload = {}) {
            return {Id<NodeId>(id), type, version, std::move(pins), std::move(payload)};
        }

        PCGGraphSourceData ValidData(const std::uint64_t revision = 1) {
            PCGGraphSourceData data;
            data.generation = {Id<GraphId>(10), Id<GraphRevision>(revision)};
            data.tier = PCGOperationalTier::Baseline;
            data.mode = PCGGenerationMode::Offline;
            data.deterministicSeed = 0x123456789abcdef0ULL;
            data.nodes = {Node(20, Id<NodeTypeId>(2), {2, 0}, {InputPin(202)}, {4, 5}),
                          Node(10, Id<NodeTypeId>(1), {1, 1}, {OutputPin(101), InputPin(100)}, {1, 2, 3})};
            data.edges = {{Id<EdgeId>(50), Id<NodeId>(10), Id<PinId>(101), Id<NodeId>(20), Id<PinId>(202)}};
            data.exposedInputs = {{Id<ExposedInputId>(70), "world.density", Id<NodeId>(10), Id<PinId>(100), 3.5}};
            return data;
        }

        PCGGraphAsset ValidAsset(PCGGraphSourceData data = ValidData(),
                                 const PCGUnknownNodePolicy unknownPolicy = PCGUnknownNodePolicy::Reject) {
            auto asset = PCGGraphAsset::Create(std::move(data), Context(unknownPolicy));
            REQUIRE(asset.HasValue());
            return std::move(asset).Value();
        }

        template <typename T> void RequireError(const Result<T> &result, const ErrorCodeDescriptor &descriptor) {
            REQUIRE(result.HasError());
            const Error &actual = result.ErrorValue();
            INFO("PCG error: " << actual.domain.Value() << '/' << actual.code.Value());
            const bool matchesDescriptor =
                actual.domain.Value() == descriptor.domain.Value() && actual.code.Value() == descriptor.code.Value();
            CHECK(matchesDescriptor);
        }

        [[nodiscard]] PCGGraphAsset RoundTrip(const PCGGraphAsset &asset) {
            auto bytes = SerializePCGGraphAsset(asset);
            REQUIRE(bytes.HasValue());
            auto restored = DeserializePCGGraphAsset(bytes.Value(), Context());
            REQUIRE(restored.HasValue());
            return std::move(restored).Value();
        }

        class UpgradeMinorVersion final : public IPCGGraphSourceMigrator {
        public:
            Result<std::vector<std::uint8_t>> Migrate(const std::span<const std::uint8_t> source, const PCGGraphSchemaVersion from,
                                                      const PCGGraphSchemaVersion target, const std::size_t maximumBytes) const override {
                REQUIRE(from == PCGGraphSchemaVersion{1, 0});
                REQUIRE(target == CurrentPCGGraphSchemaVersion);
                REQUIRE(source.size() <= maximumBytes);
                std::vector migrated(source.begin(), source.end());
                migrated[4] = static_cast<std::uint8_t>(target.major >> 8U);
                migrated[5] = static_cast<std::uint8_t>(target.major);
                migrated[6] = static_cast<std::uint8_t>(target.minor >> 8U);
                migrated[7] = static_cast<std::uint8_t>(target.minor);
                return Result<std::vector<std::uint8_t>>::Success(std::move(migrated));
            }
        };
    }  // namespace

    TEST_CASE("PCG graph source canonicalizes topology and round trips deterministically", "[unit][pcg][graph]") {
        const PCGGraphAsset asset = ValidAsset();
        REQUIRE(asset.Data().nodes.size() == 2);
        CHECK(asset.Data().nodes[0].id == Id<NodeId>(10));
        CHECK(asset.Data().nodes[1].id == Id<NodeId>(20));
        CHECK(asset.Data().nodes[0].pins[0].id == Id<PinId>(100));
        CHECK(asset.Data().nodes[0].pins[1].id == Id<PinId>(101));
        CHECK(asset.UnknownNodeCount() == 0);
        CHECK(asset.IsCookEligible());

        auto first = SerializePCGGraphAsset(asset);
        REQUIRE(first.HasValue());
        auto restored = DeserializePCGGraphAsset(first.Value(), Context());
        REQUIRE(restored.HasValue());
        CHECK(restored.Value().Data() == asset.Data());
        auto second = SerializePCGGraphAsset(restored.Value());
        REQUIRE(second.HasValue());
        CHECK(second.Value() == first.Value());

        auto differentlyOrdered = ValidData();
        std::ranges::reverse(differentlyOrdered.nodes);
        std::ranges::reverse(differentlyOrdered.nodes.back().pins);
        auto reorderedBytes = SerializePCGGraphAsset(ValidAsset(std::move(differentlyOrdered)));
        REQUIRE(reorderedBytes.HasValue());
        CHECK(reorderedBytes.Value() == first.Value());
    }

    TEST_CASE("PCG graph source normalizes signed zero and preserves typed defaults", "[unit][pcg][graph][values]") {
        auto data = ValidData();
        data.exposedInputs.front().defaultValue = -0.0;
        data.nodes.front().pins.front().defaultValue = -0.0;
        const PCGGraphAsset asset = ValidAsset(std::move(data));
        const double exposed = std::get<double>(asset.Data().exposedInputs.front().defaultValue);
        CHECK_FALSE(std::signbit(exposed));
        CHECK(RoundTrip(asset).Data() == asset.Data());
    }

    TEST_CASE("PCG graph source uses explicit binary32 vectors and binary64 scalars", "[unit][pcg][graph][values]") {
        auto data = ValidData();
        data.nodes.back().pins.push_back(InputPin(102, PCGPinType::Vector2, PCGPinCardinality::Single, Math::Vec2{1.25F, -2.5F}));
        data.nodes.back().pins.push_back(InputPin(103, PCGPinType::Vector3, PCGPinCardinality::Single, Math::Vec3{3.0F, 4.5F, -6.0F}));
        data.nodes.back().pins.push_back(
            InputPin(104, PCGPinType::Vector4, PCGPinCardinality::Single, Math::Vec4{7.0F, -8.0F, 9.5F, 10.0F}));
        data.exposedInputs.push_back({Id<ExposedInputId>(71), "world.offset", Id<NodeId>(10), Id<PinId>(102), Math::Vec2{1.25F, -2.5F}});
        const PCGGraphAsset asset = ValidAsset(std::move(data));
        CHECK(RoundTrip(asset).Data() == asset.Data());
    }

    TEST_CASE("PCG graph source rejects malformed and oversized encoded bytes transactionally", "[unit][pcg][graph][decode]") {
        auto bytes = SerializePCGGraphAsset(ValidAsset());
        REQUIRE(bytes.HasValue());

        for (const std::size_t size : std::array<std::size_t, 4>{0, 4, 20, bytes.Value().size() - 1})
            RequireError(DeserializePCGGraphAsset(std::span{bytes.Value()}.first(size), Context()), PCGErrors::GraphSourceMalformed);

        auto trailing = bytes.Value();
        trailing.push_back(0);
        RequireError(DeserializePCGGraphAsset(trailing, Context()), PCGErrors::GraphSourceMalformed);

        auto oversizedCount = bytes.Value();
        oversizedCount[34] = 0;
        oversizedCount[35] = 0;
        oversizedCount[36] = 0;
        oversizedCount[37] = 33;
        RequireError(DeserializePCGGraphAsset(oversizedCount, Context()), PCGErrors::GraphSourceCapacityExceeded);

        auto context = Context();
        context.limits = GraphSourceLimitsForTier(PCGOperationalTier::Baseline).Value();
        context.limits.maximumSourceBytes = bytes.Value().size() - 1;
        RequireError(DeserializePCGGraphAsset(bytes.Value(), context), PCGErrors::GraphSourceCapacityExceeded);
        RequireError(SerializePCGGraphAsset(ValidAsset(), bytes.Value().size() - 1), PCGErrors::GraphSourceCapacityExceeded);
    }

    TEST_CASE("PCG graph source checks remaining wire bytes before reserving declared records", "[unit][pcg][graph][decode]") {
        auto context = Context();
        context.tier = PCGOperationalTier::High;
        auto data = ValidData();
        data.tier = context.tier;
        const auto asset = PCGGraphAsset::Create(std::move(data), context).Value();
        const auto source = SerializePCGGraphAsset(asset).Value();
        auto truncated = source;
        // Schema 1.1 stores three big-endian section counts after the 34-byte prefix.
        constexpr std::size_t header = 46;
        std::fill(truncated.begin() + 34, truncated.begin() + header, 0);
        const auto limits = GraphSourceLimitsForTier(context.tier).Value();
        auto declareCount = [&](std::size_t offset, std::size_t count) {
            truncated[offset] = static_cast<std::uint8_t>(count >> 8U);
            truncated[offset + 1] = static_cast<std::uint8_t>(count);
        };
        SECTION("missing nodes") {
            truncated.resize(header);
            declareCount(36, limits.maximumNodes);
        }
        SECTION("missing edges") {
            truncated.resize(header);
            declareCount(40, limits.maximumEdges);
        }
        SECTION("missing exposed inputs") {
            truncated.resize(header);
            declareCount(44, limits.maximumExposedInputs);
        }
        SECTION("pin headers leave no bytes for the declared payload") {
            declareCount(36, 1);
            declareCount(header + 20, limits.maximumPinsPerNode);
            truncated.resize(header + 26 + limits.maximumPinsPerNode * 12);
        }
        Horo::Tests::AllocationProbe::Measurement allocations;
        const auto rejected = [&] {
            Horo::Tests::AllocationProbe::ScopedMeasurement probe;
            auto result = DeserializePCGGraphAsset(truncated, context);
            allocations = probe.Snapshot();
            return result;
        }();
        RequireError(rejected, PCGErrors::GraphSourceMalformed);
        CHECK(allocations.largestRequest < limits.maximumPinsPerNode * sizeof(PCGGraphPin));
        REQUIRE(DeserializePCGGraphAsset(source, context).HasValue());
    }

    TEST_CASE("PCG graph decode allocation failures preserve source bytes for retry", "[unit][pcg][graph][migration][allocation]") {
        struct Migrator final : IPCGGraphSourceMigrator {
            Result<std::vector<std::uint8_t>> Migrate(std::span<const std::uint8_t> source, PCGGraphSchemaVersion,
                                                      PCGGraphSchemaVersion target, std::size_t) const override {
                std::vector<std::uint8_t> bytes(source.begin(), source.end());
                bytes[7] = static_cast<std::uint8_t>(target.minor);
                return Result<std::vector<std::uint8_t>>::Success(std::move(bytes));
            }
        };

        const Migrator migrator;
        const auto context = Context();
        const auto asset = ValidAsset();
        auto source = SerializePCGGraphAsset(asset).Value();
        SECTION("current schema") {
            REQUIRE(source[7] == CurrentPCGGraphSchemaVersion.minor);
        }
        SECTION("migrated schema") {
            source[7] = 0;
        }
        const auto original = source;
        for (std::size_t failAt = 0; failAt < 128; ++failAt) {
            CAPTURE(failAt);
            const auto decoded = [&] {
                Horo::Tests::AllocationProbe::ScopedFailure failure(failAt);
                return DeserializePCGGraphAsset(source, context, &migrator);
            }();
            REQUIRE(source == original);
            if (decoded.HasValue()) {
                CHECK(failAt > 1);
                CHECK(decoded.Value().Data() == asset.Data());
                return;
            }
            RequireError(decoded, PCGErrors::GraphSourceCapacityExceeded);
        }
        FAIL("Graph decode did not recover within the bounded allocation sweep");
    }

    TEST_CASE("PCG graph schema migration is explicit bounded and revalidated", "[unit][pcg][graph][migration]") {
        CHECK(ClassifyPCGGraphSchemaCompatibility(CurrentPCGGraphSchemaVersion) == PCGGraphSchemaCompatibility::Exact);
        CHECK(ClassifyPCGGraphSchemaCompatibility({1, 0}) == PCGGraphSchemaCompatibility::MigrationRequired);
        CHECK(ClassifyPCGGraphSchemaCompatibility({1, 2}) == PCGGraphSchemaCompatibility::Unsupported);
        CHECK(ClassifyPCGGraphSchemaCompatibility({2, 0}) == PCGGraphSchemaCompatibility::Unsupported);

        auto bytes = SerializePCGGraphAsset(ValidAsset()).Value();
        bytes[6] = 0;
        bytes[7] = 0;
        RequireError(DeserializePCGGraphAsset(bytes, Context()), PCGErrors::GraphMigrationFailed);
        const UpgradeMinorVersion migrator;
        auto migrated = DeserializePCGGraphAsset(bytes, Context(), &migrator);
        REQUIRE(migrated.HasValue());
        CHECK(migrated.Value().Data().version == CurrentPCGGraphSchemaVersion);

        bytes[4] = 0;
        bytes[5] = 2;
        RequireError(DeserializePCGGraphAsset(bytes, Context(), &migrator), PCGErrors::GraphSourceVersionUnsupported);
    }

    TEST_CASE("PCG graph decode rejects incompatible headers before processing node payloads", "[unit][pcg][graph][migration]") {
        auto source = ValidData();
        source.tier = PCGOperationalTier::Standard;
        source.mode = PCGGenerationMode::Runtime;
        auto standard = Context();
        standard.tier = source.tier;
        const auto asset = PCGGraphAsset::Create(source, standard);
        REQUIRE(asset.HasValue());
        auto bytes = SerializePCGGraphAsset(asset.Value()).Value();

        auto baseline = Context();
        baseline.limits = GraphSourceLimitsForTier(baseline.tier).Value();
        baseline.limits.maximumNodePayloadBytes = 2;
        RequireError(PCGGraphAsset::Create(source, baseline), PCGErrors::GraphSourceMalformed);
        const UpgradeMinorVersion migrator;
        SECTION("Current schema") {
            auto restricted = standard;
            restricted.limits = GraphSourceLimitsForTier(standard.tier).Value();
            restricted.limits.maximumNodePayloadBytes = baseline.limits.maximumNodePayloadBytes;
            RequireError(DeserializePCGGraphAsset(bytes, restricted), PCGErrors::GraphSourceCapacityExceeded);
        }
        SECTION("Migrated source") {
            bytes[7] = 0;
        }
        const auto original = bytes;
        RequireError(DeserializePCGGraphAsset(bytes, baseline, &migrator), PCGErrors::GraphSourceMalformed);
        CHECK(bytes == original);
        const auto restored = DeserializePCGGraphAsset(bytes, standard, &migrator);
        REQUIRE(restored.HasValue());
        CHECK(restored.Value().Data() == asset.Value().Data());
    }

    TEST_CASE("PCG unknown nodes are rejected or preserved inert without executable fallback", "[unit][pcg][graph][unknown]") {
        auto data = ValidData();
        data.nodes.front().type = Id<NodeTypeId>(999);
        RequireError(PCGGraphAsset::Create(data, Context()), PCGErrors::GraphNodeTypeUnknown);

        auto preserved = PCGGraphAsset::Create(std::move(data), Context(PCGUnknownNodePolicy::PreserveInert));
        REQUIRE(preserved.HasValue());
        CHECK(preserved.Value().UnknownNodeCount() == 1);
        CHECK_FALSE(preserved.Value().IsCookEligible());
        auto bytes = SerializePCGGraphAsset(preserved.Value());
        REQUIRE(bytes.HasValue());
        auto roundTrip = DeserializePCGGraphAsset(bytes.Value(), Context(PCGUnknownNodePolicy::PreserveInert));
        REQUIRE(roundTrip.HasValue());
        CHECK(roundTrip.Value().Data() == preserved.Value().Data());
        CHECK(roundTrip.Value().UnknownNodeCount() == 1);
    }

    TEST_CASE("PCG graph reload identifies the unavailable node provider and preserves inert authoring bytes",
              "[unit][pcg][graph][compatibility]") {
        const auto asset = ValidAsset(ValidData(7));
        const auto bytes = SerializePCGGraphAsset(asset);
        REQUIRE(bytes.HasValue());
        auto context = Context();
        const auto checkLocation = [](const Error &error) {
            REQUIRE(error.diagnostics.size() == 1);
            const auto &note = error.diagnostics.front();
            CHECK(note.code.Value() == error.code.Value());
            CHECK(note.location.source == "pcg://graph/10/revision/7/node/20");
            CHECK(note.message == error.message);
            CHECK(note.message.find("type 2") != std::string::npos);
            CHECK(note.message.find("version 2.0") != std::string::npos);
        };

        SECTION("missing provider can be restored after an inert round trip") {
            context.supportedNodeTypes = context.supportedNodeTypes.first(1);
            const auto missing = DeserializePCGGraphAsset(bytes.Value(), context);
            RequireError(missing, PCGErrors::GraphNodeTypeUnknown);
            checkLocation(missing.ErrorValue());
            context.unknownNodePolicy = PCGUnknownNodePolicy::PreserveInert;
            const auto preserved = DeserializePCGGraphAsset(bytes.Value(), context);
            REQUIRE(preserved.HasValue());
            CHECK_FALSE(preserved.Value().IsCookEligible());
            CHECK(preserved.Value().UnknownNodeCount() == 1);
            REQUIRE(SerializePCGGraphAsset(preserved.Value()).Value() == bytes.Value());
        }
        SECTION("known incompatible versions remain rejected under inert policy") {
            auto catalog = SupportedTypes();
            catalog.back().minimumVersion = {2, 1};
            catalog.back().maximumVersion = {2, 4};
            context.supportedNodeTypes = catalog;
            context.unknownNodePolicy = PCGUnknownNodePolicy::PreserveInert;
            const auto skew = DeserializePCGGraphAsset(bytes.Value(), context);
            RequireError(skew, PCGErrors::GraphSourceVersionUnsupported);
            checkLocation(skew.ErrorValue());
            CHECK(skew.ErrorValue().message.find("2.1 to 2.4") != std::string::npos);
        }

        const auto restored = DeserializePCGGraphAsset(bytes.Value(), Context());
        REQUIRE(restored.HasValue());
        CHECK(restored.Value().IsCookEligible());
        CHECK(restored.Value().Data() == asset.Data());
    }

    TEST_CASE("PCG graph validation rejects duplicate semantic identities and exposed bindings", "[unit][pcg][graph][duplicates]") {
        auto data = ValidData();
        data.nodes.push_back(data.nodes.front());
        RequireError(PCGGraphAsset::Create(data, Context()), PCGErrors::GraphSourceDuplicate);

        data = ValidData();
        data.nodes.front().pins.push_back(data.nodes.front().pins.front());
        RequireError(PCGGraphAsset::Create(data, Context()), PCGErrors::GraphSourceDuplicate);

        data = ValidData();
        data.nodes.back().pins.front().id = data.nodes.front().pins.front().id;
        RequireError(PCGGraphAsset::Create(data, Context()), PCGErrors::GraphSourceDuplicate);

        data = ValidData();
        data.edges.push_back(data.edges.front());
        RequireError(PCGGraphAsset::Create(data, Context()), PCGErrors::GraphSourceDuplicate);

        data = ValidData();
        auto duplicateEndpoints = data.edges.front();
        duplicateEndpoints.id = Id<EdgeId>(51);
        data.edges.push_back(duplicateEndpoints);
        RequireError(PCGGraphAsset::Create(data, Context()), PCGErrors::GraphSourceDuplicate);

        data = ValidData();
        data.exposedInputs.push_back({Id<ExposedInputId>(71), "world.density", Id<NodeId>(10), Id<PinId>(100), 2.0});
        RequireError(PCGGraphAsset::Create(data, Context()), PCGErrors::GraphSourceDuplicate);

        data = ValidData();
        data.exposedInputs.push_back({Id<ExposedInputId>(71), "world.scale", Id<NodeId>(10), Id<PinId>(100), 2.0});
        RequireError(PCGGraphAsset::Create(data, Context()), PCGErrors::GraphSourceDuplicate);
    }

    TEST_CASE("PCG graph validation rejects missing reversed mismatched and overfull edges", "[unit][pcg][graph][topology]") {
        auto data = ValidData();
        data.edges.front().sourcePin = Id<PinId>(999);
        RequireError(PCGGraphAsset::Create(data, Context()), PCGErrors::GraphTopologyInvalid);

        data = ValidData();
        std::swap(data.edges.front().sourceNode, data.edges.front().targetNode);
        std::swap(data.edges.front().sourcePin, data.edges.front().targetPin);
        RequireError(PCGGraphAsset::Create(data, Context()), PCGErrors::GraphTopologyInvalid);

        data = ValidData();
        data.nodes.front().pins.front().type = PCGPinType::Vector3;
        data.nodes.front().pins.front().defaultValue = Math::Vec3{};
        RequireError(PCGGraphAsset::Create(data, Context()), PCGErrors::GraphTopologyInvalid);

        data = ValidData();
        data.nodes.push_back(Node(30, Id<NodeTypeId>(1), {1, 0}, {OutputPin(301)}));
        data.edges.push_back({Id<EdgeId>(51), Id<NodeId>(30), Id<PinId>(301), Id<NodeId>(20), Id<PinId>(202)});
        RequireError(PCGGraphAsset::Create(data, Context()), PCGErrors::GraphTopologyInvalid);
    }

    TEST_CASE("PCG graph validation rejects cycles and invalid pin default contracts", "[unit][pcg][graph][topology]") {
        auto data = ValidData();
        data.nodes.front().pins.push_back(OutputPin(203));
        data.edges.push_back({Id<EdgeId>(51), Id<NodeId>(20), Id<PinId>(203), Id<NodeId>(10), Id<PinId>(100)});
        RequireError(PCGGraphAsset::Create(data, Context()), PCGErrors::GraphTopologyInvalid);

        data = ValidData();
        data.nodes.front().pins.front().defaultValue = Math::Vec3{};
        RequireError(PCGGraphAsset::Create(data, Context()), PCGErrors::GraphSourceMalformed);

        data = ValidData();
        data.exposedInputs.front().defaultValue = std::numeric_limits<double>::infinity();
        RequireError(PCGGraphAsset::Create(data, Context()), PCGErrors::GraphSourceMalformed);

        data = ValidData();
        data.nodes.back().pins.front().defaultValue = 1.0;
        RequireError(PCGGraphAsset::Create(data, Context()), PCGErrors::GraphSourceMalformed);
    }

    TEST_CASE("PCG graph limits reject hostile structure before publication", "[unit][pcg][graph][limits]") {
        auto context = Context();
        context.limits = GraphSourceLimitsForTier(PCGOperationalTier::Baseline).Value();
        context.limits.maximumNodes = 1;
        RequireError(PCGGraphAsset::Create(ValidData(), context), PCGErrors::GraphSourceCapacityExceeded);

        context = Context();
        context.limits = GraphSourceLimitsForTier(PCGOperationalTier::Baseline).Value();
        context.limits.maximumPinsPerNode = 1;
        RequireError(PCGGraphAsset::Create(ValidData(), context), PCGErrors::GraphSourceCapacityExceeded);

        context = Context();
        context.limits = GraphSourceLimitsForTier(PCGOperationalTier::Baseline).Value();
        context.limits.maximumTotalPins = 3;
        REQUIRE(PCGGraphAsset::Create(ValidData(), context).HasValue());
        context.limits.maximumTotalPins = 2;
        RequireError(PCGGraphAsset::Create(ValidData(), context), PCGErrors::GraphSourceCapacityExceeded);

        context = Context();
        context.limits = GraphSourceLimitsForTier(PCGOperationalTier::Baseline).Value();
        context.limits.maximumNodePayloadBytes = 3;
        REQUIRE(PCGGraphAsset::Create(ValidData(), context).HasValue());
        context.limits.maximumNodePayloadBytes = 2;
        RequireError(PCGGraphAsset::Create(ValidData(), context), PCGErrors::GraphSourceCapacityExceeded);

        const std::size_t exactSourceBytes = SerializePCGGraphAsset(ValidAsset()).Value().size();
        context = Context();
        context.limits = GraphSourceLimitsForTier(PCGOperationalTier::Baseline).Value();
        context.limits.maximumSourceBytes = exactSourceBytes;
        REQUIRE(PCGGraphAsset::Create(ValidData(), context).HasValue());
        context.limits.maximumSourceBytes = exactSourceBytes - 1;
        RequireError(PCGGraphAsset::Create(ValidData(), context), PCGErrors::GraphSourceCapacityExceeded);

        context = Context();
        context.limits = GraphSourceLimitsForTier(PCGOperationalTier::Baseline).Value();
        context.limits.maximumEdges = 1;
        auto extraEdge = ValidData();
        extraEdge.edges.push_back(extraEdge.edges.front());
        RequireError(PCGGraphAsset::Create(std::move(extraEdge), context), PCGErrors::GraphSourceCapacityExceeded);

        context = Context();
        context.limits = GraphSourceLimitsForTier(PCGOperationalTier::Baseline).Value();
        context.limits.maximumExposedInputs = 1;
        auto extraInput = ValidData();
        extraInput.exposedInputs.push_back(extraInput.exposedInputs.front());
        RequireError(PCGGraphAsset::Create(std::move(extraInput), context), PCGErrors::GraphSourceCapacityExceeded);

        context = Context();
        context.limits = GraphSourceLimitsForTier(PCGOperationalTier::Baseline).Value();
        context.limits.maximumNodes = 0;
        RequireError(PCGGraphAsset::Create(ValidData(), context), PCGErrors::GraphSourceCapacityExceeded);

        auto high = GraphSourceLimitsForTier(PCGOperationalTier::High);
        REQUIRE(high.HasValue());
        CHECK(high.Value().maximumNodes == 1'024);
        CHECK(high.Value().maximumEdges == 2'048);
        RequireError(GraphSourceLimitsForTier(static_cast<PCGOperationalTier>(99)), PCGErrors::GraphSourceCapacityExceeded);
    }

    TEST_CASE("PCG graph lifecycle and replacement are explicit and preserve current state on failure", "[unit][pcg][graph][lifecycle]") {
        const PCGGraphAsset current = ValidAsset();
        auto context = Context();
        context.admission = PCGGraphSourceAdmissionState::CancellationRequested;
        RequireError(PCGGraphAsset::Create(ValidData(), context), PCGErrors::GraphLifecycleUnavailable);
        context.admission = PCGGraphSourceAdmissionState::ShuttingDown;
        RequireError(DeserializePCGGraphAsset(SerializePCGGraphAsset(current).Value(), context), PCGErrors::GraphLifecycleUnavailable);
        context.admission = PCGGraphSourceAdmissionState::Count;
        RequireError(PCGGraphAsset::Create(ValidData(), context), PCGErrors::GraphSourceMalformed);

        context = Context();
        context.unknownNodePolicy = PCGUnknownNodePolicy::Count;
        RequireError(PCGGraphAsset::Create(ValidData(), context), PCGErrors::GraphSourceMalformed);

        auto stale = ValidData(1);
        RequireError(ReplacePCGGraphAsset(current, stale, Context()), PCGErrors::GraphReplacementInvalid);
        auto foreign = ValidData(2);
        foreign.generation.graph = Id<GraphId>(11);
        RequireError(ReplacePCGGraphAsset(current, foreign, Context()), PCGErrors::GraphReplacementInvalid);
        CHECK(current.Data().generation.revision == Id<GraphRevision>(1));

        auto replacement = ReplacePCGGraphAsset(current, ValidData(2), Context());
        REQUIRE(replacement.HasValue());
        CHECK(replacement.Value().Data().generation.revision == Id<GraphRevision>(2));
        CHECK(current.Data().generation.revision == Id<GraphRevision>(1));
    }

    TEST_CASE("PCG graph rejects incompatible catalog version tier and identifiers", "[unit][pcg][graph][compatibility]") {
        auto data = ValidData();
        data.nodes.front().version = {3, 0};
        RequireError(PCGGraphAsset::Create(data, Context()), PCGErrors::GraphSourceVersionUnsupported);

        data = ValidData();
        data.tier = PCGOperationalTier::Standard;
        RequireError(PCGGraphAsset::Create(data, Context()), PCGErrors::GraphSourceMalformed);

        data = ValidData();
        data.mode = PCGGenerationMode::Runtime;
        RequireError(PCGGraphAsset::Create(data, Context()), PCGErrors::GraphSourceMalformed);

        auto standardContext = Context();
        standardContext.tier = PCGOperationalTier::Standard;
        data.tier = PCGOperationalTier::Standard;
        REQUIRE(PCGGraphAsset::Create(data, standardContext).HasValue());

        const std::array duplicateSupport{SupportedTypes()[0], SupportedTypes()[0]};
        auto invalidCatalog = Context();
        invalidCatalog.supportedNodeTypes = duplicateSupport;
        RequireError(PCGGraphAsset::Create(ValidData(), invalidCatalog), PCGErrors::GraphSourceMalformed);

        const std::array invalidSupport{PCGNodeTypeSupport{Id<NodeTypeId>(1), {2, 0}, {1, 0}}};
        invalidCatalog.supportedNodeTypes = invalidSupport;
        RequireError(PCGGraphAsset::Create(ValidData(), invalidCatalog), PCGErrors::GraphSourceMalformed);

        const std::array unsortedSupport{SupportedTypes()[1], SupportedTypes()[0]};
        auto unsortedCatalog = Context();
        unsortedCatalog.supportedNodeTypes = unsortedSupport;
        REQUIRE(PCGGraphAsset::Create(ValidData(), unsortedCatalog).HasValue());

        std::vector<PCGNodeTypeSupport> oversizedCatalog(PCGGraphSourceHardLimits::NodeTypes + 1, SupportedTypes()[0]);
        invalidCatalog.supportedNodeTypes = oversizedCatalog;
        RequireError(PCGGraphAsset::Create(ValidData(), invalidCatalog), PCGErrors::GraphSourceCapacityExceeded);

        data = ValidData();
        data.nodes.front().type = {};
        RequireError(PCGGraphAsset::Create(data, Context()), PCGErrors::GraphSourceMalformed);
        data = ValidData();
        data.exposedInputs.front().key = "not canonical";
        RequireError(PCGGraphAsset::Create(data, Context()), PCGErrors::GraphSourceMalformed);
    }

    TEST_CASE("PCG graph errors are stable unique public descriptors", "[unit][pcg][graph][errors]") {
        const std::array descriptors{&PCGErrors::GraphSourceMalformed,          &PCGErrors::GraphSourceDuplicate,
                                     &PCGErrors::GraphSourceVersionUnsupported, &PCGErrors::GraphSourceCapacityExceeded,
                                     &PCGErrors::GraphTopologyInvalid,          &PCGErrors::GraphNodeTypeUnknown,
                                     &PCGErrors::GraphMigrationFailed,          &PCGErrors::GraphReplacementInvalid,
                                     &PCGErrors::GraphLifecycleUnavailable};
        for (std::size_t index = 0; index < descriptors.size(); ++index) {
            CHECK(descriptors[index]->domain.Value() == "horo.pcg");
            CHECK_FALSE(descriptors[index]->code.Value().empty());
            for (std::size_t prior = 0; prior < index; ++prior)
                CHECK(descriptors[index]->code.Value() != descriptors[prior]->code.Value());
        }
    }
}  // namespace Horo::PCG
