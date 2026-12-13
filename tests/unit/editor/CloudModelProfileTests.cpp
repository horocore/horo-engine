#include "../../../apps/HoroEditor/app/EditorCloudModelProfile.h"
#include "../../support/CloudModelCredentialProbe.h"
#include "../../support/OwnedTestDirectory.h"
#include "Horo/Platform/SecureRandom.h"

#include <catch2/catch_test_macros.hpp>
#include <fstream>
#include <iterator>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;
    using Horo::TestSupport::CloudCredentialProbe;

    TEST_CASE("Cloud profile preserves the active binding through stale and failed writes", "[editor][agent][cloud]") {
        Horo::Tests::OwnedTestDirectory directory{"cloud-profile-write"};
        const auto path = directory.Path() / "connection.profile";
        const auto probe = std::make_shared<CloudCredentialProbe>();
        EditorCloudModelProfileStore
            store{path, std::make_shared<Security::PersistentCredentialStore>(probe, Platform::CreateNativeSecureRandomSource())};
        const auto key = [] {
            return Security::SecureBytes{std::as_bytes(std::span{CloudCredentialProbe::Key})};
        };
        CHECK(store.Enroll(std::nullopt, "https://example.invalid/?other=route", "model-a", key()).HasError());
        std::ofstream{path} << "horo-cloud-model-v1\nhttps://first.invalid\nmodel-a\ninvalid-reference\n\n";
        CHECK(store.Load().HasError());
        CHECK(store.Enroll(std::nullopt, "https://first.invalid", "model-a", key()).HasError());
        CHECK(probe->stored.empty());
        REQUIRE(std::filesystem::remove(path));
        const auto original = store.Enroll(std::nullopt, "https://first.invalid", "model-a", key());
        REQUIRE(original.HasValue());
        std::ifstream serializedProfile{path, std::ios::binary};
        REQUIRE(serializedProfile.is_open());
        const std::string serialized{std::istreambuf_iterator<char>{serializedProfile}, std::istreambuf_iterator<char>{}};
        serializedProfile.close();
        CHECK(serialized.find(CloudCredentialProbe::Key) == std::string::npos);
        CHECK(serialized.find(original.Value().credential.Value()) != std::string::npos);
        CHECK(probe->resolutions == 0);
        CHECK(store.Enroll(std::nullopt, "https://second.invalid", "model-b", key()).HasError());
        REQUIRE(probe->stored.size() == 1);

        auto blocked = path;
        blocked += ".pending";
        REQUIRE(std::filesystem::create_directory(blocked));
        std::ofstream{blocked / "active"} << "owned fixture";
        CHECK(store.Enroll(original.Value(), "https://second.invalid", "model-b", key()).HasError());
        REQUIRE(probe->stored.size() == 1);
        CHECK(probe->stored.front() == original.Value().credential);
        const auto retained = store.Load();
        REQUIRE(retained.HasValue());
        CHECK(retained.Value() == original.Value());

        REQUIRE(std::filesystem::remove(blocked / "active"));
        REQUIRE(std::filesystem::remove(blocked));
        const auto replaced = store.Enroll(original.Value(), "https://second.invalid", "model-b", key());
        REQUIRE(replaced.HasValue());
        REQUIRE(probe->stored.size() == 1);
        CHECK(probe->stored.front() == replaced.Value().credential);
        CHECK(store.Revoke(original.Value()).HasError());
        REQUIRE(store.Revoke(replaced.Value()).HasValue());
        CHECK(probe->stored.empty());
    }
}  // namespace
