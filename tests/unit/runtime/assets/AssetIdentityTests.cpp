#include "Horo/Assets/AssetId.h"

#include <catch2/catch_test_macros.hpp>
#include <string_view>

using Horo::Assets::AssetId;
using Horo::Assets::AssetTypeId;

TEST_CASE("Stable asset identities are canonical", "[unit][runtime][assets]") {
    constexpr std::string_view canonical = "00112233-4455-6677-8899-aabbccddeeff";
    const auto parsed = AssetId::Parse(canonical);
    REQUIRE(parsed.HasValue());
    CHECK(parsed.Value().IsValid());
    CHECK(parsed.Value().ToString() == canonical);
    CHECK(AssetId::Parse("00112233-4455-6677-8899-AABBCCDDEEFF").HasError());
    CHECK(AssetId::Parse("00000000-0000-0000-0000-000000000000").HasError());
    const auto badId = AssetId::Parse("not-an-id");
    REQUIRE(badId.HasError());
    CHECK(badId.ErrorValue().domain.Value() == "horo.asset");
    CHECK(badId.ErrorValue().code.Value() == "asset.identity.invalid");
    CHECK(AssetTypeId::Parse("core.mesh").HasValue());
    const auto badType = AssetTypeId::Parse("Mesh");
    REQUIRE(badType.HasError());
    CHECK(badType.ErrorValue().domain.Value() == "horo.asset");
    CHECK(badType.ErrorValue().code.Value() == "asset.type.invalid");
}
