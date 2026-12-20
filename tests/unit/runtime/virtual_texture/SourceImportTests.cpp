#include "Horo/VirtualTexture/SourceImport.h"
#include "Horo/VirtualTexture/TextureReference.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <limits>
#include <string>
#include <string_view>

namespace Horo::VirtualTexture {
    namespace {
        struct Source {
            std::array<std::byte, 129 * 4> pixels{};
            TargetProfile profile{AssetCookTargetId::Parse("linux-x64").Value(), 9, 129, pixels.size(), 9, false};
            ImportRequest request{Assets::AssetId::FromBytes({1}), 3, profile.target, 9, {}, 129, 1, PixelFormat::Rgba8, pixels};

            void Reject(const ErrorCodeDescriptor &expected, std::string_view field) const {
                const auto result = ValidateImport(request, 3, profile);
                REQUIRE(result.HasError());
                CHECK(result.ErrorValue().code.Value() == expected.code.Value());
                CHECK(result.ErrorValue().message.find(request.asset.ToString()) != std::string::npos);
                REQUIRE(result.ErrorValue().diagnostics.size() == 1);
                const auto &issue = result.ErrorValue().diagnostics.front();
                CHECK(issue.code.Value() == expected.code.Value());
                CHECK(issue.location.source == request.asset.ToString());
                CHECK(issue.path == field);
                CHECK_FALSE(issue.message.empty());
            }
        };
    }  // namespace

    TEST_CASE("Virtual texture import counts partial pages and every mip at the exact limit", "[vtx][import]") {
        Source source;
        const auto result = ValidateImport(source.request, 3, source.profile);
        REQUIRE(result.HasValue());
        CHECK(result.Value().pageCount == 9);
        CHECK(result.Value().mipCount == 8);
        source.profile.maxPages = 8;
        source.Reject(ImportErrors::Capacity, "/profile/maxPages");
        source.request.settings.mips = MipPolicy::BaseOnly;
        source.profile.maxPages = 2;
        const auto base = ValidateImport(source.request, 3, source.profile);
        REQUIRE(base.HasValue());
        CHECK(base.Value().pageCount == 2);
        CHECK(base.Value().mipCount == 1);
    }

    TEST_CASE("Virtual texture plans detach source and profile state across replacement", "[vtx][import]") {
        Source source;
        const auto plan = ValidateImport(source.request, 3, source.profile);
        REQUIRE(plan.HasValue());
        ++source.profile.revision;
        source.Reject(ImportErrors::Stale, "/profileRevision");
        source.request.sourceRevision = 4;
        source.Reject(ImportErrors::Stale, "/sourceRevision");
        ++source.request.profileRevision;
        source.Reject(ImportErrors::Stale, "/sourceRevision");
        source.request.settings.address = AddressMode::Repeat;
        REQUIRE(ValidateImport(source.request, 4, source.profile).HasValue());
        CHECK(plan.Value().profile.revision == 9);
        CHECK(plan.Value().sourceRevision == 3);
        CHECK(plan.Value().settings.address == AddressMode::Clamp);
    }

    TEST_CASE("Virtual texture normal import reports source format before target compatibility", "[vtx][import]") {
        Source source;
        source.request.settings.semantic = Semantic::TangentNormal;
        source.request.format = PixelFormat::R8;
        source.profile.formats = PageFormats::R8Only;
        source.Reject(ImportErrors::InvalidSource, "/format");
        source.request.format = PixelFormat::Rgba8;
        source.Reject(ImportErrors::Unsupported, "/profile/formats");
        source.profile.formats = PageFormats::Rgba8Only;
        const auto plan = ValidateImport(source.request, 3, source.profile);
        REQUIRE(plan.HasValue());
        CHECK(plan.Value().format == PixelFormat::Rgba8);
        CHECK(plan.Value().settings.semantic == Semantic::TangentNormal);
    }

    TEST_CASE("Virtual texture import refuses incompatible profiles and encodings", "[vtx][import]") {
        Source source;
        SECTION("another target") {
            source.request.target = AssetCookTargetId::Parse("windows-x64").Value();
            source.Reject(ImportErrors::Unsupported, "/target");
        }
        SECTION("invalid profile target precedes a target mismatch") {
            source.profile.target = {};
            source.Reject(ImportErrors::Unsupported, "/profile/target");
        }
        SECTION("missing profile revision precedes a stale capture") {
            source.profile.revision = 0;
            source.Reject(ImportErrors::Unsupported, "/profile/revision");
        }
        SECTION("missing dimension ceiling") {
            source.profile.maxDimension = 0;
            source.Reject(ImportErrors::Unsupported, "/profile/maxDimension");
        }
        SECTION("missing page ceiling") {
            source.profile.maxPages = 0;
            source.Reject(ImportErrors::Unsupported, "/profile/maxPages");
        }
        SECTION("missing byte ceiling") {
            source.profile.maxSourceBytes = 0;
            source.Reject(ImportErrors::Unsupported, "/profile/maxSourceBytes");
        }
        SECTION("unknown schema") {
            ++source.request.settings.version;
            source.Reject(ImportErrors::Unsupported, "/settings/version");
        }
        SECTION("non power of two") {
            source.request.settings.pageSize = 127;
            source.Reject(ImportErrors::Unsupported, "/settings/pageSize");
        }
        SECTION("zero edge") {
            source.request.settings.pageSize = 0;
            source.Reject(ImportErrors::Unsupported, "/settings/pageSize");
        }
        SECTION("oversized border") {
            source.request.settings.border = 65;
            source.Reject(ImportErrors::Unsupported, "/settings/border");
        }
        SECTION("unknown mip policy") {
            source.request.settings.mips = static_cast<MipPolicy>(255);
            source.Reject(ImportErrors::Unsupported, "/settings/mips");
        }
        SECTION("unknown addressing") {
            source.request.settings.address = static_cast<AddressMode>(255);
            source.Reject(ImportErrors::Unsupported, "/settings/address");
        }
        SECTION("unknown encoding") {
            source.request.settings.compression = static_cast<Compression>(255);
            source.Reject(ImportErrors::Unsupported, "/settings/compression");
        }
        SECTION("no implicit fallback") {
            source.request.settings.compression = Compression::Lossless;
            source.Reject(ImportErrors::Unsupported, "/settings/compression");
        }
    }

    TEST_CASE("Virtual texture import rejects malformed or ambiguous decoded source", "[vtx][import]") {
        Source source;
        SECTION("invalid asset") {
            source.request.asset = {};
            source.Reject(ImportErrors::InvalidSource, "/asset");
        }
        SECTION("missing revision") {
            source.request.sourceRevision = 0;
            source.Reject(ImportErrors::InvalidSource, "/sourceRevision");
        }
        SECTION("empty width") {
            source.request.width = 0;
            source.Reject(ImportErrors::InvalidSource, "/width");
        }
        SECTION("empty height") {
            source.request.height = 0;
            source.Reject(ImportErrors::InvalidSource, "/height");
        }
        SECTION("missing bytes") {
            source.request.pixels = source.request.pixels.subspan(1);
            source.Reject(ImportErrors::InvalidSource, "/pixels");
        }
        SECTION("trailing bytes") {
            --source.request.width;
            source.Reject(ImportErrors::InvalidSource, "/pixels");
        }
        SECTION("unknown format") {
            source.request.format = static_cast<PixelFormat>(255);
            source.Reject(ImportErrors::InvalidSource, "/format");
        }
        SECTION("unknown semantic") {
            source.request.settings.semantic = static_cast<Semantic>(255);
            source.Reject(ImportErrors::InvalidSource, "/settings/semantic");
        }
        SECTION("mask in color image") {
            source.request.settings.semantic = Semantic::Mask;
            source.Reject(ImportErrors::InvalidSource, "/format");
        }
    }

    TEST_CASE("Virtual texture import checks dimensions and byte products before accessing pixels", "[vtx][import]") {
        Source source;
        SECTION("maximum extent") {
            --source.profile.maxDimension;
            source.Reject(ImportErrors::Capacity, "/profile/maxDimension");
        }
        SECTION("byte ceiling") {
            --source.profile.maxSourceBytes;
            source.Reject(ImportErrors::Capacity, "/profile/maxSourceBytes");
        }
        SECTION("channel multiplication would wrap") {
            source.profile.maxDimension = std::numeric_limits<std::uint32_t>::max();
            source.profile.maxSourceBytes = std::numeric_limits<std::uint64_t>::max();
            source.request.width = source.profile.maxDimension;
            source.request.height = source.profile.maxDimension;
            source.Reject(ImportErrors::Capacity, "/profile/maxSourceBytes");
        }
    }

    TEST_CASE("Virtual texture import accepts a one texel lossless mask on a supporting target", "[vtx][import]") {
        Source source;
        source.request.width = 1;
        source.request.pixels = source.request.pixels.first(1);
        source.request.format = PixelFormat::R8;
        source.request.settings = {ImportSchemaVersion, 64, 32, MipPolicy::FullChain, Compression::Lossless, Semantic::Mask};
        source.profile.supportsLossless = true;
        const auto plan = ValidateImport(source.request, 3, source.profile);
        REQUIRE(plan.HasValue());
        CHECK(plan.Value().mipCount == 1);
        CHECK(plan.Value().pageCount == 1);
    }

    TEST_CASE("An authored virtual texture reference persists only stable sampling intent", "[vtx][reference]") {
        Source source;
        const TextureReference slot{source.request.asset, Semantic::LinearColor, AddressMode::Clamp, MipPolicy::FullChain,
                                    TextureTier::Atlas};
        const auto bytes = SerializeTextureReference(slot);
        REQUIRE(bytes.HasValue());
        constexpr SerializedTextureReference expected{'V', 'T', 'R', '1', 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 1};
        CHECK(bytes.Value() == expected);
        const auto decoded = DeserializeTextureReference(expected);
        REQUIRE(decoded.HasValue());
        CHECK(decoded.Value() == slot);
        const auto initial = ResolveTextureReference(slot, &source.request, 3, source.profile, TextureTier::Atlas);
        REQUIRE(initial.HasValue());
        ++source.request.sourceRevision;
        ++source.request.profileRevision;
        ++source.profile.revision;
        const auto updated = ResolveTextureReference(decoded.Value(), &source.request, 4, source.profile, TextureTier::Atlas);
        REQUIRE(updated.HasValue());
        CHECK(updated.Value().sourceRevision == 4);
        CHECK(initial.Value().sourceRevision == 3);
        CHECK(SerializeTextureReference(decoded.Value()).Value() == expected);
    }

    TEST_CASE("Virtual texture reference decoding rejects partial and unknown fields", "[vtx][reference]") {
        TextureReference slot{Assets::AssetId::FromBytes({42}), Semantic::Mask, AddressMode::Repeat, MipPolicy::BaseOnly,
                              TextureTier::Sparse};
        auto bytes = SerializeTextureReference(slot).Value();
        CHECK(DeserializeTextureReference(bytes).Value() == slot);
        for (std::size_t size = 0; size < bytes.size(); ++size)
            CHECK(DeserializeTextureReference(std::span{bytes}.first(size)).HasError());
        std::array<std::uint8_t, 25> extended{};
        std::ranges::copy(bytes, extended.begin());
        CHECK(DeserializeTextureReference(extended).HasError());
        for (const auto offset : {0, 3, 20, 21, 22, 23}) {
            auto damaged = bytes;
            damaged[offset] = 255;
            CHECK(DeserializeTextureReference(damaged).HasError());
        }
        bytes[4] = 0;
        CHECK(DeserializeTextureReference(bytes).HasError());
        slot.required = TextureTier::Unavailable;
        CHECK(SerializeTextureReference(slot).HasError());
    }

    TEST_CASE("A mismatched texture source cannot redirect authored reference diagnostics", "[vtx][reference]") {
        Source source;
        const TextureReference slot{source.request.asset, Semantic::LinearColor, AddressMode::Clamp, MipPolicy::FullChain,
                                    TextureTier::Atlas};
        const auto decoded = DeserializeTextureReference(SerializeTextureReference(slot).Value());
        REQUIRE(decoded.HasValue());
        auto other = source.request;
        other.asset = Assets::AssetId::FromBytes({9});
        ++other.sourceRevision;
        const auto rejected = ResolveTextureReference(decoded.Value(), &other, 3, source.profile, TextureTier::Atlas);
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == ImportErrors::InvalidSource.code.Value());
        CHECK(rejected.ErrorValue().message.find(other.asset.ToString()) == std::string::npos);
        REQUIRE(rejected.ErrorValue().diagnostics.size() == 1);
        CHECK(rejected.ErrorValue().diagnostics.front().location.source == slot.asset.ToString());
        CHECK(rejected.ErrorValue().diagnostics.front().path == "/asset");
        CHECK(ResolveTextureReference(decoded.Value(), &source.request, 3, source.profile, TextureTier::Atlas).HasValue());
    }

    TEST_CASE("Virtual texture references require the exact authoring source and independent tier", "[vtx][reference]") {
        Source source;
        const ImportRequest *resolved = &source.request;
        TextureReference slot{source.request.asset, Semantic::LinearColor, AddressMode::Clamp, MipPolicy::FullChain, TextureTier::Sparse};
        auto tier = TextureTier::Sparse;
        std::string_view field = "/required";
        REQUIRE(ResolveTextureReference(slot, resolved, 3, source.profile, tier).HasValue());
        SECTION("missing") {
            field = "/asset";
            resolved = nullptr;
        }
        SECTION("wrong identity") {
            field = "/asset";
            source.request.asset = Assets::AssetId::FromBytes({9});
        }
        SECTION("different addressing") {
            field = "/address";
            slot.address = AddressMode::Repeat;
        }
        SECTION("different mip chain") {
            field = "/mips";
            slot.mips = MipPolicy::BaseOnly;
        }
        SECTION("incompatible color space") {
            field = "/semantic";
            slot.semantic = Semantic::SrgbColor;
        }
        SECTION("unavailable") {
            tier = TextureTier::Unavailable;
        }
        SECTION("atlas cannot authorize sparse") {
            tier = TextureTier::Atlas;
        }
        SECTION("sparse cannot authorize atlas") {
            slot.required = TextureTier::Atlas;
        }
        SECTION("source superseded") {
            field = "/sourceRevision";
            ++source.request.sourceRevision;
        }
        SECTION("profile superseded") {
            field = "/profileRevision";
            ++source.profile.revision;
        }
        SECTION("profile capacity") {
            field = "/profile/maxPages";
            --source.profile.maxPages;
        }
        const auto result = ResolveTextureReference(slot, resolved, 3, source.profile, tier);
        REQUIRE(result.HasError());
        CHECK(result.ErrorValue().message.find(slot.asset.ToString()) != std::string::npos);
        REQUIRE(result.ErrorValue().diagnostics.size() == 1);
        const auto &issue = result.ErrorValue().diagnostics.front();
        CHECK(issue.location.source == slot.asset.ToString());
        CHECK(issue.code.Value() == result.ErrorValue().code.Value());
        CHECK(issue.path == field);
    }
}  // namespace Horo::VirtualTexture
