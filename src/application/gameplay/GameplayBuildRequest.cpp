#include "Horo/Application/GameplayBuildRequest.h"

namespace Horo::Application {
    /** @copydoc GameplayLocalBuildDirectory */
    std::filesystem::path GameplayLocalBuildDirectory(const std::filesystem::path &projectRoot) {
        return projectRoot / ".horo/local/build/gameplay-debug";
    }
}  // namespace Horo::Application
