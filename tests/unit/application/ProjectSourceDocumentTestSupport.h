#pragma once

#include "Horo/Application/ProjectCompatibility.h"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

namespace Horo::Application::ProjectSourceDocumentTestSupport {
    /** @brief Uses the exact registered source contract for portable policy tests. */
    inline nlohmann::json RegisteredSource() {
        const auto version = ParseHoroVersion("0.2.0").Value();
        const auto *decision = BuiltInReleaseCompatibilityRegistry().Find({version});
        REQUIRE(decision != nullptr);
        return {{"horoVersion", "0.2.0"},
                {"persistentContract", FormatPersistentContractHash(decision->persistentContract)},
                {"projectId", "project-source"},
                {"name", "Source capture"},
                {"projectVersion", "1.0.0"},
                {"createdAt", "2026-10-04T00:00:00Z"},
                {"settings", {{"renderBackend", "null"}}}};
    }
}  // namespace Horo::Application::ProjectSourceDocumentTestSupport
