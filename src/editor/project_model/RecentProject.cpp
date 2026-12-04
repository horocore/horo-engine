#include "Horo/Editor/RecentProject.h"

#include <filesystem>

namespace Horo::Editor {
    /** @copydoc IsDisplayableRecentProject */
    bool IsDisplayableRecentProject(const RecentProjectEntry &entry) noexcept {
        return !entry.name.empty() && std::filesystem::path{entry.rootPath}.is_absolute();
    }
}  // namespace Horo::Editor
