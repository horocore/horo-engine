#pragma once

/** @file GameplayTestEnvironment.h @brief Host-selected environment for native gameplay tests. */

#include <filesystem>
#include <string>

namespace Horo::Application {
    /** @brief Host-selected CTest executable and build configuration. */
    struct GameplayTestEnvironment final {
        std::filesystem::path ctest;
        std::string configuration{"Debug"};
    };
}  // namespace Horo::Application
