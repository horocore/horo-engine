#include "CollisionPolicyTestSupport.h"
#include "OwnedTestDirectory.h"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>

namespace Horo::Tests::CollisionSettings {
    TEST_CASE("Collision document codec is deterministic and display renames preserve semantic identity", "[collision][project][codec]") {
        auto first = Application::ProjectCollisionSettings::Create(Input());
        REQUIRE(first.HasValue());
        auto input = Input();
        std::ranges::reverse(input.schema.profiles);
        std::ranges::reverse(input.profiles);
        input.profiles.front().name = "Renamed stable profile";
        auto second = Application::ProjectCollisionSettings::Create(input);
        REQUIRE(second.HasValue());
        CHECK(second.Value().Schema()->SemanticFingerprint() == first.Value().Schema()->SemanticFingerprint());
        auto encoded = Application::EncodeProjectCollisionSettings(second.Value());
        REQUIRE(encoded.HasValue());
        auto decoded = Application::DecodeProjectCollisionSettings(encoded.Value());
        REQUIRE(decoded.HasValue());
        CHECK(Application::EncodeProjectCollisionSettings(decoded.Value()).Value() == encoded.Value());
        CHECK(decoded.Value().Input().profiles.front().id == IdOf<Physics::CollisionProfileId>(2));
        CHECK(decoded.Value().Capture(0).HasError());
        const auto capture = decoded.Value().Capture(42);
        REQUIRE(capture.HasValue());
        CHECK(capture.Value().schema == decoded.Value().Schema());
        CHECK(capture.Value().generation == 42);
    }

    TEST_CASE("Collision strict codec rejects malformed duplicate versioned and incomplete policy", "[collision][project][codec]") {
        const auto valid = Application::ProjectCollisionSettings::Create(Input());
        REQUIRE(valid.HasValue());
        const auto encoded = Application::EncodeProjectCollisionSettings(valid.Value()).Value();
        auto source = nlohmann::json::parse(encoded);
        SECTION("duplicate") {
            CHECK(Application::DecodeProjectCollisionSettings("{\"formatVersion\":1," + encoded.substr(1)).HasError());
        }
        SECTION("malformed") {
            CHECK(Application::DecodeProjectCollisionSettings("{").HasError());
        }
        SECTION("future") {
            source["formatVersion"] = 2;
        }
        SECTION("revision zero") {
            source["revision"] = 0;
        }
        SECTION("unknown field") {
            source["ambientRegistry"] = true;
        }
        SECTION("missing metadata") {
            source.erase("layerNames");
        }
        SECTION("oversize") {
            CHECK(Application::DecodeProjectCollisionSettings(std::string(4 * 1024 * 1024 + 1, ' ')).HasError());
        }
        if (source != nlohmann::json::parse(encoded))
            CHECK(Application::DecodeProjectCollisionSettings(source.dump()).HasError());
        auto incomplete = Input();
        incomplete.schema.pairs.clear();
        CHECK(Application::ProjectCollisionSettings::Create(incomplete).HasError());
        incomplete = Input();
        incomplete.schema.profiles.front().queryResponses.clear();
        CHECK(Application::ProjectCollisionSettings::Create(incomplete).HasError());
    }

    TEST_CASE("Collision loader never invents missing policy and binds exact project identity", "[collision][project][load]") {
        OwnedTestDirectory directory{"collision codec"};
        const auto root = std::filesystem::canonical(directory.Path());
        const auto source = root / ".horo/collision.json";
        CHECK(Application::LoadProjectCollisionSettings(root, "collision-project").HasError());
        CHECK_FALSE(std::filesystem::exists(source));

        const auto settings = Application::ProjectCollisionSettings::Create(Input());
        REQUIRE(settings.HasValue());
        const auto encoded = Application::EncodeProjectCollisionSettings(settings.Value());
        REQUIRE(encoded.HasValue());
        std::filesystem::create_directories(source.parent_path());
        auto file = std::ofstream(source, std::ios::binary);
        file << encoded.Value();
        file.close();
        REQUIRE(file.good());

        CHECK(Application::LoadProjectCollisionSettings(root, "foreign-project").HasError());
        const auto loaded = Application::LoadProjectCollisionSettings(root, "collision-project");
        REQUIRE(loaded.HasValue());
        CHECK(loaded.Value().identity.exists);
        CHECK(loaded.Value().settings->Schema()->SemanticFingerprint() == settings.Value().Schema()->SemanticFingerprint());

        REQUIRE(std::filesystem::remove(source));
        CHECK(Application::LoadProjectCollisionSettings(root, "collision-project").HasError());
        CHECK_FALSE(std::filesystem::exists(source));
    }
}  // namespace Horo::Tests::CollisionSettings
