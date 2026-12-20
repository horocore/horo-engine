#include "Horo/TerrainVirtualTexture/LayerCookInput.h"
#include "RecordingImmutableFiles.h"

#include <catch2/catch_test_macros.hpp>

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

    TEST_CASE("Terrain masks reject a source bound to its own asset as the layer set", "[terrain][vtx][layer-admission]") {
        Fixture f;
        f.terrain.source.sourceAsset = f.layers.asset;
        const auto rejected = CaptureLayerMask(f.Input());
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == Vtx::ImportErrors::InvalidSource.code.Value());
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
}  // namespace Horo::TerrainVirtualTexture
