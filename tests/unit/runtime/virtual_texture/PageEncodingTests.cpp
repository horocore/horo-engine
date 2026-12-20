#include "Horo/VirtualTexture/PageEncoding.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <vector>

namespace Horo::VirtualTexture {
    namespace {
        struct EncodingFixture {
            std::array<std::byte, 3> samples{std::byte{1}, std::byte{7}, std::byte{127}};
            TargetProfile profile{AssetCookTargetId::Parse("linux-x64").Value(), 9, 64, 128, 8, true};
            ImportRequest request{Assets::AssetId::FromBytes({1}),
                                  3,
                                  profile.target,
                                  9,
                                  {ImportSchemaVersion, 64, 1, MipPolicy::BaseOnly, Compression::Lossless, Semantic::Mask},
                                  3,
                                  1,
                                  PixelFormat::R8,
                                  samples};

            PageEncoding Resolve() const {
                auto selected = PageEncoding::Resolve(request, 3, profile);
                REQUIRE(selected.HasValue());
                return selected.Value();
            }
        };
    }  // namespace

    TEST_CASE("A selected virtual texture format round trips extracted page bytes deterministically", "[vtx][encoding]") {
        EncodingFixture fixture;
        SECTION("raw") {
            fixture.request.settings.compression = Compression::Raw;
        }
        SECTION("lossless") {
            fixture.request.settings.compression = Compression::Lossless;
        }
        const auto plan = fixture.Resolve();
        REQUIRE(plan.PageBytes() == 66 * 66);
        const bool raw = fixture.request.settings.compression == Compression::Raw;
        CHECK(plan.Codec() == (raw ? PageCodec::Raw : PageCodec::Deflate));
        std::vector<std::byte> page(plan.PageBytes());
        REQUIRE(ExtractPages(fixture.request, 3, fixture.profile, page, {}).HasValue());
        std::vector<std::byte> storage(plan.MaximumStoredBytes());
        const auto encoded = plan.Encode(page, storage);
        REQUIRE(encoded.HasValue());
        const auto &receipt = encoded.Value();
        CHECK(receipt.settingsDigest == plan.SettingsDigest());
        CHECK(receipt.decodedDigest == ComputeSha256(page));
        if (raw)
            CHECK(receipt.storedBytes == page.size());
        else
            CHECK(receipt.storedBytes < page.size());
        const auto prefix = std::span{storage}.first(receipt.storedBytes);
        CHECK(receipt.storedDigest == ComputeSha256(prefix));
        std::vector<std::byte> decoded(plan.PageBytes());
        REQUIRE(plan.Decode(receipt, prefix, decoded).HasValue());
        CHECK(decoded == page);
        std::vector<std::byte> second(storage.size(), std::byte{123});
        const auto again = plan.Encode(decoded, second);
        REQUIRE(again.HasValue());
        CHECK(again.Value().storedBytes == receipt.storedBytes);
        CHECK(std::ranges::equal(prefix, std::span{second}.first(receipt.storedBytes)));
    }

    TEST_CASE("Virtual texture encoding identity includes effective settings and target configuration", "[vtx][encoding]") {
        EncodingFixture fixture;
        const auto original = fixture.Resolve().SettingsDigest();
        // A tool or schema change must deliberately invalidate the host's effective settings key.
        CHECK(FormatSha256(original) == "sha256:b4efb34d99a33d1ffac18615471853c9286ce6fd0b31f2dba7bd608b043945f1");
        CHECK(fixture.Resolve().SettingsDigest() == original);
        SECTION("compression") {
            fixture.request.settings.compression = Compression::Raw;
        }
        SECTION("addressing") {
            fixture.request.settings.address = AddressMode::Repeat;
        }
        SECTION("target") {
            fixture.request.target = fixture.profile.target = AssetCookTargetId::Parse("windows-x64").Value();
        }
        SECTION("capability revision") {
            fixture.request.profileRevision = ++fixture.profile.revision;
        }
        SECTION("profile limits") {
            ++fixture.profile.maxPages;
        }
        SECTION("mip policy") {
            fixture.request.settings.mips = MipPolicy::FullChain;
        }
        SECTION("border") {
            ++fixture.request.settings.border;
        }
        CHECK(fixture.Resolve().SettingsDigest() != original);
    }

    TEST_CASE("Only reduced sRGB textures require the revised filtering key", "[vtx][encoding]") {
        EncodingFixture fixture;
        const std::array<std::byte, 12> rgba{};
        auto &request = fixture.request;
        request.pixels = rgba;
        request.format = PixelFormat::Rgba8;
        request.settings.semantic = Semantic::SrgbColor;
        request.settings.compression = Compression::Raw;
        // Base-only and single-texel textures retain their original settings keys.
        CHECK(FormatSha256(fixture.Resolve().SettingsDigest()) ==
              "sha256:20b6da6ffb9533546877bfc86561894ca2322550a68fc507fe11ef7e107a9607");
        request.settings.mips = MipPolicy::FullChain;
        CHECK(FormatSha256(fixture.Resolve().SettingsDigest()) ==
              "sha256:04ae11e63a48fc51b33ab76cace8908bec8a8ad4f8a8bc9088ffb57686093989");
        request.width = 1;
        request.pixels = request.pixels.first(4);
        CHECK(FormatSha256(fixture.Resolve().SettingsDigest()) ==
              "sha256:f5c5ea4ea23e01ac0df6446704e2e656c7e7bdf35abc7c7d7ca23afb833bb9f7");
    }

    TEST_CASE("Virtual texture encoding refuses implicit downgrade and obsolete targets", "[vtx][encoding]") {
        EncodingFixture fixture;
        fixture.profile.supportsLossless = false;
        const auto unsupported = PageEncoding::Resolve(fixture.request, 3, fixture.profile);
        REQUIRE(unsupported.HasError());
        CHECK(unsupported.ErrorValue().code.Value() == ImportErrors::Unsupported.code.Value());
        fixture.request.settings.compression = Compression::Raw;
        REQUIRE(PageEncoding::Resolve(fixture.request, 3, fixture.profile).HasValue());
        ++fixture.profile.revision;
        const auto stale = PageEncoding::Resolve(fixture.request, 3, fixture.profile);
        REQUIRE(stale.HasError());
        CHECK(stale.ErrorValue().code.Value() == ImportErrors::Stale.code.Value());
    }

    TEST_CASE("Target page formats constrain both raw and lossless storage without conversion", "[vtx][encoding][formats]") {
        EncodingFixture fixture;
        std::array<std::byte, 12> rgba{};
        bool color{};
        SECTION("raw mask") {
            fixture.request.settings.compression = Compression::Raw;
        }
        SECTION("lossless mask") {}
        SECTION("raw color") {
            color = true;
            fixture.request.settings.compression = Compression::Raw;
        }
        SECTION("lossless color") {
            color = true;
        }
        if (color) {
            fixture.request.format = PixelFormat::Rgba8;
            fixture.request.settings.semantic = Semantic::SrgbColor;
            fixture.request.pixels = rgba;
        }
        const auto unrestricted = fixture.Resolve();
        fixture.profile.formats = color ? PageFormats::R8Only : PageFormats::Rgba8Only;
        const auto denied = PageEncoding::Resolve(fixture.request, 3, fixture.profile);
        REQUIRE(denied.HasError());
        CHECK(denied.ErrorValue().code.Value() == ImportErrors::Unsupported.code.Value());
        REQUIRE(denied.ErrorValue().diagnostics.size() == 1);
        CHECK(denied.ErrorValue().diagnostics.front().path == "/profile/formats");
        fixture.profile.formats = color ? PageFormats::Rgba8Only : PageFormats::R8Only;
        const auto supported = fixture.Resolve();
        CHECK(supported.Codec() == unrestricted.Codec());
        CHECK(supported.SettingsDigest() != unrestricted.SettingsDigest());
        CHECK(supported.SettingsDigest() == fixture.Resolve().SettingsDigest());
        fixture.profile.formats = static_cast<PageFormats>(255);
        CHECK(PageEncoding::Resolve(fixture.request, 3, fixture.profile).HasError());
    }

    TEST_CASE("Virtual texture encoding refuses invalid worker buffers and cancellation", "[vtx][encoding]") {
        const auto plan = EncodingFixture{}.Resolve();
        std::vector<std::byte> page(plan.PageBytes());
        std::vector<std::byte> storage(plan.MaximumStoredBytes(), std::byte{42});
        CHECK(plan.Encode(page, std::span{storage}.subspan(1)).HasError());
        CHECK(plan.Encode(std::span{page}.subspan(1), storage).HasError());
        CHECK(plan.Encode(std::span{storage}.first(page.size()), storage).HasError());
        CancellationSource stop;
        stop.RequestCancellation();
        const auto result = plan.Encode(page, storage, stop.Token());
        REQUIRE(result.HasError());
        CHECK(result.ErrorValue().code.Value() == ExtractionCancelled.code.Value());
        CHECK(std::ranges::all_of(storage, [](auto byte) {
            return byte == std::byte{42};
        }));
    }

    TEST_CASE("Virtual texture decoding enforces exact streams and both page digests", "[vtx][encoding]") {
        const auto plan = EncodingFixture{}.Resolve();
        std::vector<std::byte> page(plan.PageBytes(), std::byte{17});
        std::vector<std::byte> storage(plan.MaximumStoredBytes());
        auto receipt = plan.Encode(page, storage).Value();
        storage.resize(receipt.storedBytes);
        SECTION("wrong target settings") {
            receipt.settingsDigest = {};
        }
        SECTION("changed stored byte") {
            storage.front() ^= std::byte{1};
        }
        SECTION("changed decoded digest") {
            receipt.decodedDigest = {};
        }
        SECTION("truncated stream with matching stored hash") {
            storage.pop_back();
            receipt.storedBytes = storage.size();
            receipt.storedDigest = ComputeSha256(storage);
        }
        SECTION("trailing bytes with matching stored hash") {
            storage.push_back(std::byte{0});
            receipt.storedBytes = storage.size();
            receipt.storedDigest = ComputeSha256(storage);
        }
        CHECK(plan.Decode(receipt, storage, page).HasError());
    }
}  // namespace Horo::VirtualTexture
