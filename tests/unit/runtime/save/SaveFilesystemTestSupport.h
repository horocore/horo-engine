#pragma once

/** @file SaveFilesystemTestSupport.h
 * @brief Shared isolated filesystem fixtures for root and locking qualification. */

#include "Horo/Foundation/Platform.h"
#include "Horo/Runtime/Save/SaveErrors.h"
#include "Horo/Runtime/Save/SaveFilesystemStorage.h"
#include "Horo/Runtime/Save/SaveRootResolver.h"
#include "SaveTemporaryDirectory.h"
#include "SaveTestUtils.h"

#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>

namespace Horo::Runtime::SaveFilesystemTest {
    constexpr std::string_view kProductUuid = "00112233-4455-6677-8899-aabbccddeeff";

    class FixedEnvironment final : public ProcessService {
    public:
        [[nodiscard]] ProcessMetadata CurrentProcess() const override {
            return {.id = 1, .executableName = "save-root-test"};
        }

        [[nodiscard]] std::optional<std::string> EnvironmentValue(const std::string_view name) const override {
            ++environmentLookups;
            if (name == "LOCALAPPDATA")
                return localApplicationData;
            if (name == "HOME")
                return home;
            if (name == "XDG_STATE_HOME")
                return xdgStateHome;
            return std::nullopt;
        }

        std::optional<std::string> localApplicationData;
        std::optional<std::string> home;
        std::optional<std::string> xdgStateHome;
        mutable std::size_t environmentLookups{0};
    };

    [[nodiscard]] inline ProductStorageId Product() {
        auto parsed = ProductStorageId::Parse(kProductUuid);
        REQUIRE(parsed.HasValue());
        return parsed.Value();
    }

    [[nodiscard]] inline ProductSaveRoot Resolve(const SaveRootResolutionRequest &request, const FixedEnvironment &environment) {
        auto resolved = ResolveProductSaveRoot(request, environment);
        REQUIRE(resolved.HasValue());
        return resolved.Value();
    }

    struct StorageFixture final {
        TemporaryDirectory temporary;
        FixedEnvironment environment;
        ProductSaveRoot root =
            Resolve({.product = Product(), .platform = SaveRootPlatform::Test, .testStateRoot = temporary.Path() / "approved"},
                    environment);
        SaveNamespaceId name{.product = Product(),
                             .environment = Test::Id<EnvironmentStorageId>(2),
                             .owner = ServerWorldOwner{Test::Id<ServerStorageOwnerId>(3)}};

        [[nodiscard]] std::filesystem::path Slots() const {
            return root.CanonicalPath() / name.environment.ToString() / "server" / std::get<ServerWorldOwner>(name.owner).owner.ToString() /
                   "slots";
        }
    };

}  // namespace Horo::Runtime::SaveFilesystemTest
