#include "Horo/VirtualTexture/SourceImport.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <limits>
#include <string>

namespace Horo::VirtualTexture {
    namespace {
        struct Source {
            std::array<std::byte, 129 * 4> pixels{};
            TargetProfile profile{AssetCookTargetId::Parse("linux-x64").Value(), 9, 129, pixels.size(), 9, false};
            ImportRequest request{Assets::AssetId::FromBytes({1}), 3, profile.target, 9, {}, 129, 1, PixelFormat::Rgba8, pixels};

            void Reject(const ErrorCodeDescriptor &expected) const {
                const auto result = ValidateImport(request, 3, profile);
                REQUIRE(result.HasError());
                CHECK(result.ErrorValue().code.Value() == expected.code.Value());
                CHECK(result.ErrorValue().message.find(request.asset.ToString()) != std::string::npos);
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
        source.Reject(ImportErrors::Capacity);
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
        source.Reject(ImportErrors::Stale);
        ++source.request.profileRevision;
        source.request.sourceRevision = 4;
        source.Reject(ImportErrors::Stale);
        source.request.settings.address = AddressMode::Repeat;
        REQUIRE(ValidateImport(source.request, 4, source.profile).HasValue());
        CHECK(plan.Value().profile.revision == 9);
        CHECK(plan.Value().sourceRevision == 3);
        CHECK(plan.Value().settings.address == AddressMode::Clamp);
    }

    TEST_CASE("Virtual texture import refuses incompatible profiles and encodings", "[vtx][import]") {
        Source source;
        SECTION("another target") { source.request.target = AssetCookTargetId::Parse("windows-x64").Value(); }
        SECTION("unconfigured profile") { source.profile.maxSourceBytes = 0; }
        SECTION("unknown schema") { ++source.request.settings.version; }
        SECTION("non power of two") { source.request.settings.pageSize = 127; }
        SECTION("zero edge") { source.request.settings.pageSize = 0; }
        SECTION("oversized border") { source.request.settings.border = 65; }
        SECTION("unknown mip policy") { source.request.settings.mips = static_cast<MipPolicy>(255); }
        SECTION("unknown addressing") { source.request.settings.address = static_cast<AddressMode>(255); }
        SECTION("unknown encoding") { source.request.settings.compression = static_cast<Compression>(255); }
        SECTION("no implicit fallback") { source.request.settings.compression = Compression::Lossless; }
        source.Reject(ImportErrors::Unsupported);
    }

    TEST_CASE("Virtual texture import rejects malformed or ambiguous decoded source", "[vtx][import]") {
        Source source;
        SECTION("invalid asset") { source.request.asset = {}; }
        SECTION("missing revision") { source.request.sourceRevision = 0; }
        SECTION("empty image") { source.request.height = 0; }
        SECTION("missing bytes") { source.request.pixels = source.request.pixels.subspan(1); }
        SECTION("trailing bytes") { --source.request.width; }
        SECTION("unknown format") { source.request.format = static_cast<PixelFormat>(255); }
        SECTION("unknown semantic") { source.request.settings.semantic = static_cast<Semantic>(255); }
        SECTION("mask in color image") { source.request.settings.semantic = Semantic::Mask; }
        source.Reject(ImportErrors::InvalidSource);
    }

    TEST_CASE("Virtual texture import checks dimensions and byte products before accessing pixels", "[vtx][import]") {
        Source source;
        SECTION("maximum extent") { --source.profile.maxDimension; }
        SECTION("byte ceiling") { --source.profile.maxSourceBytes; }
        SECTION("channel multiplication would wrap") {
            source.profile.maxDimension = std::numeric_limits<std::uint32_t>::max();
            source.profile.maxSourceBytes = std::numeric_limits<std::uint64_t>::max();
            source.request.width = source.profile.maxDimension;
            source.request.height = source.profile.maxDimension;
        }
        source.Reject(ImportErrors::Capacity);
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
}  // namespace Horo::VirtualTexture
