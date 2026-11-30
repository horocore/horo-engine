#pragma once

/** @file GameplayBuildRequest.h @brief Native gameplay build inputs shared by build and test services. */

#include "Horo/Foundation/CancellationToken.h"
#include "Horo/Foundation/Result.h"

#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace Horo::Packages {
    class GameplaySourceLibrarySet;
}

namespace Horo::Application {
    /** @brief Returns the established project-local gameplay CMake build directory.
     * @param projectRoot Root of the admitted project.
     * @return Location shared by gameplay builds and tools that consume their compile metadata.
     */
    [[nodiscard]] std::filesystem::path GameplayLocalBuildDirectory(const std::filesystem::path &projectRoot);

    /** @brief Per-phase bounded timeout policy. */
    struct GameplayBuildTimeoutPolicy {
        std::chrono::milliseconds configure{std::chrono::minutes{5}};
        std::chrono::milliseconds build{std::chrono::minutes{15}};
        std::chrono::milliseconds externalWait{std::chrono::minutes{20}};
        std::chrono::milliseconds gracefulTermination{std::chrono::seconds{2}};
    };

    /** @brief Explicit host-selected CMake and SDK environment. */
    struct GameplayBuildEnvironment {
        std::filesystem::path gameplaySdkPackage;
        std::string cmakeExecutable{"cmake"};
        std::string configuration{"Debug"};
        std::optional<std::filesystem::path> cxxCompiler;
        std::optional<std::string> generator;
        std::optional<std::string> generatorPlatform;
        std::optional<std::string> generatorToolset;
        std::optional<std::filesystem::path> toolchainFile;
    };

    /** @brief Immutable inputs for one build request. */
    struct GameplayBuildRequest {
        std::filesystem::path projectRoot;
        GameplayBuildEnvironment environment;
        GameplayBuildTimeoutPolicy timeouts;
        std::shared_ptr<const Packages::GameplaySourceLibrarySet> sourceLibraries; /**< Optional owned immutable source selections. */
        /** @brief Optional read-only validation for an isolated approved build and its correlated tests.
         * @details Runs under the build lock on a worker. Capture immutable owned evidence; do not call editor owners from it.
         */
        std::function<Result<void>(const CancellationToken &)> validateSources;
    };
}  // namespace Horo::Application
