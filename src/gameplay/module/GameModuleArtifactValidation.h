#pragma once

#include "Horo/AI/EnvironmentQueryGameplayRegistry.h"
#include "Horo/Gameplay/GameModule.h"

#include <filesystem>

namespace Horo::Platform {
    class DynamicLibrary;
}

namespace Horo::Gameplay::Detail {
    /** @brief Owned native EQS declarations copied during image validation. */
    struct NativeQueryDeclarations final {
        std::shared_ptr<const AI::QuerySchemaRegistry> schema;
        std::vector<AI::GameplayQueryPointBinding> bindings;
        std::vector<AI::QueryTestId> deterministic;
    };

    /** @brief Descriptor pointers valid while the owning native image stays loaded. */
    struct ValidatedModuleExports {
        const GameModuleDescriptor *descriptor{};
        const GeneratedGameplayDescriptorBundle *bundle{};
    };

    /** @brief Reads and validates optional native EQS exports from the exact artifact. */
    [[nodiscard]] Result<NativeQueryDeclarations> ReadNativeQueryTests(const Platform::DynamicLibrary &library,
                                                                       const std::filesystem::path &path);

    /** @brief Reads required exports and validates their descriptor identity. */
    [[nodiscard]] Result<ValidatedModuleExports> ReadValidatedExports(const Platform::DynamicLibrary &library,
                                                                      const GameModuleLoadExpectation &expectation);

    /** @brief Validates an absolute artifact's native metadata without creating a gameplay instance or binding runtime services. */
    [[nodiscard]] Result<void> ValidateNativeGameModuleArtifact(const std::filesystem::path &libraryPath,
                                                                const GameModuleLoadExpectation &expectation);
}  // namespace Horo::Gameplay::Detail
