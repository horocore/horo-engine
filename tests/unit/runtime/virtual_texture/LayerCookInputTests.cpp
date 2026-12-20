#include "Horo/Assets/AssetArchive.h"
#include "Horo/TerrainVirtualTexture/LayerCookInput.h"
#include "Horo/VirtualTexture/PageProviderSlot.h"
#include "RecordingImmutableFiles.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <span>
#include <utility>
#include <vector>

namespace Horo::TerrainVirtualTexture {
    namespace {
        using namespace Terrain;
        namespace Vtx = VirtualTexture;

        template <class T> T Identity(std::uint8_t value) {
            return T::Create(SerializedTerrainIdentity{value}).Value();
        }

        struct Fixture {
            TerrainConfigurationSnapshot configuration =
                TerrainConfigurationSnapshot::Create({.configuration = TerrainConfigurationRevision::Create(1).Value(),
                                                      .capability = TerrainCapabilityRevision::Create(1).Value(),
                                                      .tier = TerrainFeatureTier::Baseline,
                                                      .limits = GetTerrainTierProfile(TerrainFeatureTier::Baseline).Value().limits})
                    .Value();
            TerrainAuthoringLayerSet layers{.asset = Assets::AssetId::FromBytes({2}),
                                            .layers = {.id = Identity<TerrainLayerSetId>(3),
                                                       .revision = TerrainContentRevision::Create(7).Value(),
                                                       .layerCount = 2,
                                                       .layers = {{{Identity<TerrainLayerId>(8), Identity<TerrainMaterialAssetId>(6)},
                                                                   {Identity<TerrainLayerId>(4), Identity<TerrainMaterialAssetId>(7)}}}}};
            std::vector<std::byte> layerBytes = EncodeTerrainAuthoringLayerSet(layers, configuration).Value();
            TerrainAuthoringSource terrain;
            std::vector<std::byte> bytes;
            TestSupport::RecordingImmutableFiles files;
            Assets::AssetCookCache cache{files};

            Fixture() {
                terrain.source = {.dataset = Identity<TerrainDatasetId>(9),
                                  .sourceAsset = Assets::AssetId::FromBytes({1}),
                                  .revision = TerrainSourceRevision::Create(5).Value(),
                                  .capability = configuration.Data().capability,
                                  .width = 66,
                                  .height = 2,
                                  .heightsMeters = std::vector<float>(132),
                                  .weights = std::vector<std::uint16_t>(264),
                                  .layerCount = 2};
                terrain.layers = TerrainAuthoringLayerBinding{layers.asset,
                                                              layers.layers.id,
                                                              layers.layers.revision,
                                                              ComputeSha256(layerBytes),
                                                              {layers.layers.layers[0].id, layers.layers.layers[1].id}};
                for (std::size_t sample = 0; sample < 132; ++sample)
                    Paint(sample, 257);
            }

            void Paint(std::size_t sample, std::uint16_t value) {
                terrain.source.weights[2 * sample] = 65535 - value;
                terrain.source.weights[2 * sample + 1] = value;
            }

            LayerCookInput Input() {
                bytes = EncodeTerrainAuthoringSource(terrain).Value();
                return {bytes,
                        terrain.source.sourceAsset,
                        terrain.source.dataset,
                        terrain.source.revision,
                        ComputeSha256(bytes),
                        layerBytes,
                        ComputeSha256(layerBytes),
                        Identity<TerrainLayerId>(4),
                        ComputeSha256({}),
                        configuration,
                        {},
                        {Assets::AssetId::FromBytes({3}), Vtx::Semantic::Mask, Vtx::AddressMode::Clamp, Vtx::MipPolicy::FullChain,
                         Vtx::TextureTier::Atlas},
                        {Vtx::ImportSchemaVersion, 64, 1, Vtx::MipPolicy::FullChain, Vtx::Compression::Raw, Vtx::Semantic::Mask},
                        Vtx::TextureTier::Atlas,
                        {AssetCookTargetId::Parse("linux-x64").Value(), 9, 66, 132, 8, false},
                        10};
            }
        };
    }  // namespace

    TEST_CASE("Terrain masks respect the configured sample limit on either axis", "[terrain][vtx][layer-admission]") {
        Fixture f;
        SECTION("wide surface") {
            f.terrain.source.width = 66;
            f.terrain.source.height = 2;
        }
        SECTION("tall surface") {
            f.terrain.source.width = 2;
            f.terrain.source.height = 66;
        }
        auto input = f.Input();
        auto config = input.configuration.Data();
        config.limits.maximumTileInteriorQuads = 64;
        config.limits.maximumSamplesPerAxis = 66;
        input.configuration = TerrainConfigurationSnapshot::Create(config).Value();
        REQUIRE(CaptureLayerMask(input).HasValue());

        --config.limits.maximumSamplesPerAxis;
        input.configuration = TerrainConfigurationSnapshot::Create(config).Value();
        const auto rejected = CaptureLayerMask(input);
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == Vtx::ImportErrors::Capacity.code.Value());
    }

    TEST_CASE("Terrain mask capture recovers from incompatible settings and stale evidence at the exact sample limit",
              "[terrain][vtx][layer-admission]") {
        Fixture f;
        auto input = f.Input();
        auto config = input.configuration.Data();
        config.limits.maximumTileInteriorQuads = 64;
        config.limits.maximumSamplesPerAxis = 65;
        input.configuration = TerrainConfigurationSnapshot::Create(config).Value();
        input.sourceRevision = TerrainSourceRevision::Create(4).Value();
        input.settings.semantic = Vtx::Semantic::LinearColor;
        const auto reject = [&](const ErrorCodeDescriptor &expected) {
            const auto result = CaptureLayerMask(input);
            REQUIRE(result.HasError());
            CHECK(result.ErrorValue().code.Value() == expected.code.Value());
            CHECK(f.files.stores == 0);
            ++input.operation;
        };
        reject(Vtx::ImportErrors::Unsupported);
        input.settings.semantic = Vtx::Semantic::Mask;
        reject(Vtx::ImportErrors::Stale);
        input.sourceRevision = f.terrain.source.revision;
        reject(Vtx::ImportErrors::Capacity);

        config.limits.maximumSamplesPerAxis = f.terrain.source.width;
        input.configuration = TerrainConfigurationSnapshot::Create(config).Value();
        const auto mask = CaptureLayerMask(input).Value();
        const auto revision = mask->Revision();
        CHECK(revision.sourceRevision == input.sourceRevision.Value());
        CHECK(revision.operation == input.operation);
        const Vtx::PageCookOptions options{4, 65536, 131072, {}, revision.dependencyFingerprint};
        REQUIRE(mask->Cook(revision, input.profile, options, f.cache).HasValue());
        CHECK(f.files.stores > 0);
    }

    TEST_CASE("Terrain masks reject a source bound to its own asset as the layer set", "[terrain][vtx][layer-admission]") {
        Fixture f;
        f.terrain.source.sourceAsset = f.layers.asset;
        const auto rejected = CaptureLayerMask(f.Input());
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == Vtx::ImportErrors::InvalidSource.code.Value());
    }

    TEST_CASE("A projected terrain mask cannot accept edits bypassing its source evidence", "[terrain][vtx][recapture]") {
        Fixture f;
        const auto input = f.Input();
        const auto mask = CaptureLayerMask(input).Value();
        const auto base = mask->Revision();
        auto next = base;
        ++next.sourceRevision;
        ++next.operation;
        const std::array pixel{std::byte{127}};
        const auto edited = mask->ReplaceRegion(base, next, {0, 0, 1, 1, pixel});
        REQUIRE(edited.HasError());
        CHECK(edited.ErrorValue().code.Value() == Vtx::ImportErrors::Unsupported.code.Value());
        CHECK(mask->Revision() == base);
        CHECK(f.files.stores == 0);
        Vtx::PageCookOptions options{4, 65536, 131072, {}, base.dependencyFingerprint};
        CHECK(mask->Cook(base, input.profile, options, f.cache).HasValue());
    }

    TEST_CASE("Terrain mask retains exact layer bytes and recooks the edited border and mip", "[terrain][vtx]") {
        Fixture f;
        const auto input = f.Input();
        const auto original = CaptureLayerMask(input).Value();
        const auto base = original->Revision();
        CHECK(base.asset == input.reference.asset);
        CHECK(base.sourceRevision == 5);
        f.terrain.source.revision = TerrainSourceRevision::Create(6).Value();
        f.Paint(64, 65535);
        auto edited = f.Input();
        ++edited.operation;
        const auto replacement = CaptureLayerMask(edited).Value();
        const auto next = replacement->Revision();
        CHECK(next.dependencyFingerprint != base.dependencyFingerprint);
        CHECK(next.sourceRevision == 6);
        f.bytes.clear();
        f.layerBytes.clear();

        Vtx::PageCookOptions options{4, 65536, 131072, {}, base.dependencyFingerprint};
        CHECK(original->Cook(next, input.profile, options, f.cache).HasError());
        CHECK(f.files.stores == 0);
        const auto first = original->Cook(base, input.profile, options, f.cache).Value();
        REQUIRE(first->pages.size() == 8);
        const std::vector<std::byte> exactPage(66 * 66, std::byte{1});
        CHECK(first->pages[0].receipt.decodedDigest == ComputeSha256(exactPage));
        options.previous = first;
        options.dependencyFingerprint = next.dependencyFingerprint;
        const auto second = replacement->Cook(next, edited.profile, options, f.cache).Value();
        REQUIRE(second->pages.size() == first->pages.size());
        CHECK(first->manifest.key.digest != second->manifest.key.digest);
        for (std::size_t page = 0; page < 3; ++page)
            CHECK(first->pages[page].receipt.decodedDigest != second->pages[page].receipt.decodedDigest);
        CHECK(first->pages[0].receipt.decodedDigest == ComputeSha256(exactPage));
    }

    TEST_CASE("Terrain mask keys bind stable semantic selection and dependencies independently of operation", "[terrain][vtx]") {
        Fixture f;
        auto input = f.Input();
        const auto base = CaptureLayerMask(input).Value()->Revision();
        ++input.operation;
        CHECK(CaptureLayerMask(input).Value()->Revision().dependencyFingerprint == base.dependencyFingerprint);
        SECTION("different layer") {
            input.layer = Identity<TerrainLayerId>(8);
        }
        SECTION("material replacement") {
            input.materialDependencies.bytes[0] ^= 1;
        }
        CHECK(CaptureLayerMask(input).Value()->Revision().dependencyFingerprint != base.dependencyFingerprint);
    }

    TEST_CASE("Terrain mask fails closed on stale bindings and invalid capture", "[terrain][vtx]") {
        Fixture f;
        auto input = f.Input();
        CancellationSource stop;
        SECTION("stale revision") {
            input.sourceRevision = TerrainSourceRevision::Create(6).Value();
        }
        SECTION("different source at same revision") {
            input.sourceDigest.bytes[0] ^= 1;
        }
        SECTION("replaced layer asset with current digest and stale binding") {
            f.layers.layers.revision = TerrainContentRevision::Create(8).Value();
            f.layerBytes = EncodeTerrainAuthoringLayerSet(f.layers, f.configuration).Value();
            input.layerSetBytes = f.layerBytes;
            input.layerSetDigest = ComputeSha256(f.layerBytes);
        }
        SECTION("layer no longer present") {
            input.layer = Identity<TerrainLayerId>(5);
        }
        SECTION("over capacity") {
            --input.profile.maxSourceBytes;
        }
        SECTION("cancelled") {
            stop.RequestCancellation();
        }
        SECTION("no implicit rounding of UNORM16") {
            f.Paint(131, 32768);
            input = f.Input();
            const auto result = CaptureLayerMask(input);
            REQUIRE(result.HasError());
            CHECK(result.ErrorValue().code.Value() == Vtx::ImportErrors::Unsupported.code.Value());
            return;
        }
        CHECK(CaptureLayerMask(input, stop.Token()).HasError());
    }

    TEST_CASE("Terrain archive replacement retains the live mask until every pack fits and verifies", "[terrain][vtx][qualification]") {
        Fixture f;
        const auto cook = [&](const LayerCookInput &input, const Vtx::PageGenerationLease &previous) {
            const auto mask = CaptureLayerMask(input).Value();
            const auto revision = mask->Revision();
            const Vtx::PageCookOptions options{4, 65536, 131072, {}, revision.dependencyFingerprint, previous};
            const auto generation = mask->Cook(revision, input.profile, options, f.cache).Value();
            auto bytes = generation->manifest.envelope.size();
            for (const auto &pack : generation->packs)
                bytes += pack.envelope.size();
            const Vtx::PageOpenRequest request{revision.asset,
                                               generation->manifest.digest,
                                               revision.dependencyFingerprint,
                                               input.profile,
                                               options.limits,
                                               bytes};
            return std::pair{generation, request};
        };
        const auto [first, original] = cook(f.Input(), {});
        f.terrain.source.revision = TerrainSourceRevision::Create(6).Value();
        f.Paint(64, 65535);
        auto edited = f.Input();
        ++edited.operation;
        const auto [second, replacement] = cook(edited, first);
        REQUIRE(second->packs.size() == 2);
        REQUIRE(original.dependencyFingerprint != replacement.dependencyFingerprint);

        // A valid generic archive can still lack a pack named by the texture manifest.
        const auto archive = [](const Vtx::PageGeneration &generation, std::size_t packCount) {
            Assets::AssetChunkDefinition chunk{.id = Assets::AssetChunkId::Parse("base").Value(), .assets = {generation.manifest.id}};
            std::vector<Assets::AssetArchiveInput> members{{generation.manifest.id, generation.manifest.envelope}};
            for (const auto &pack : std::span{generation.packs}.first(packCount)) {
                chunk.assets.push_back(pack.id);
                members.push_back({pack.id, pack.envelope});
            }
            const auto plan = Assets::AssetChunkPlan::Create(std::span{&chunk, 1}).Value();
            const auto &target = generation.image.profile.target;
            const auto bytes = Assets::BuildAssetArchive(plan, target, members).Value();
            return Assets::AssetArchiveProvider::Open(bytes, target).Value();
        };
        constexpr std::size_t edge = 66;  // 64 mask samples plus one border texel per side.
        Vtx::PageProviderSlot slot{original.asset,
                                   {1, edge * edge, 131072},
                                   original.maximumGenerationBytes + replacement.maximumGenerationBytes};
        auto initial = slot.Begin(original).Value();
        REQUIRE(initial.Prepare(archive(*first, first->packs.size())).HasValue());
        const auto previous = slot.Commit(std::move(initial), original).Value();
        const Vtx::PageReadRequest request{previous, {}, 1, edge * edge};
        auto incomplete = slot.Begin(replacement).Value();
        const auto failure = incomplete.Prepare(archive(*second, second->packs.size() - 1));
        REQUIRE(failure.HasError());
        CHECK(failure.ErrorValue().code.Value() == Vtx::PageReadErrors::Unavailable.code.Value());
        REQUIRE(slot.Current()->Identity() == previous);
        const auto old = slot.Current()->BeginRead(request).Value().Complete().Value();
        constexpr auto border = edge + edge - 1;
        CHECK(old.bytes.at(border) == std::byte{1});
        auto pending = slot.Current()->BeginRead({previous, {}, 2, edge * edge}).Value();

        auto retry = slot.Begin(replacement).Value();
        REQUIRE(retry.Prepare(archive(*second, second->packs.size())).HasValue());
        const auto current = slot.Commit(std::move(retry), replacement).Value();
        CHECK_FALSE(slot.Current()->Matches(request, old));
        const auto denied = slot.Begin(replacement);
        REQUIRE(denied.HasError());
        CHECK(denied.ErrorValue().code.Value() == Vtx::PageReadErrors::Busy.code.Value());
        const auto page = slot.Current()->BeginRead({current, {}, 3, edge * edge}).Value().Complete().Value();
        CHECK(page.bytes.at(border) == std::byte{255});
        CHECK(page.bytes.at(border - 1) == std::byte{1});
        const auto retired = pending.Complete();
        REQUIRE(retired.HasError());
        CHECK(retired.ErrorValue().code.Value() == Vtx::PageReadErrors::Closed.code.Value());
        CHECK(slot.Begin(replacement).HasValue());
        slot.Shutdown();
        CHECK(slot.Drained());
    }
}  // namespace Horo::TerrainVirtualTexture
