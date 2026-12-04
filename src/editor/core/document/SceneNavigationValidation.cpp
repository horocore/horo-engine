#include "editor/core/document/SceneNavigationValidation.h"

#include "Horo/Runtime/Scene/NavigationSceneComponents.h"

#include <vector>

namespace Horo::Editor::SceneDocumentDetail {
    /** @copydoc ValidateSceneNavigationComponents */
    Result<void> ValidateSceneNavigationComponents(
        std::span<const SceneSource::SceneObjectSnapshot> objects,
        std::optional<std::pair<SceneSource::SceneObjectId, const SceneSource::SceneObjectComponentSet *>> replacement,
        const SceneSource::SceneObjectComponentSet *appended) {
        std::vector<Runtime::NavigationSceneComponentView> views;
        views.reserve(objects.size() + (appended != nullptr ? 1U : 0U));
        const auto collect = [&](const SceneSource::SceneObjectComponentSet &components) {
            views.push_back({.surface = components.navigationSurface ? &*components.navigationSurface : nullptr,
                             .region = components.navigationRegion ? &*components.navigationRegion : nullptr,
                             .modifier = components.navigationModifier ? &*components.navigationModifier : nullptr,
                             .link = components.navigationLink ? &*components.navigationLink : nullptr,
                             .agent = components.navigationAgent ? &*components.navigationAgent : nullptr,
                             .sources = components.navigationSources,
                             .colliders = components.colliders});
        };
        for (const SceneSource::SceneObjectSnapshot &object : objects) {
            collect(replacement && replacement->first == object.id ? *replacement->second : object.components);
        }
        if (appended != nullptr)
            collect(*appended);
        return Runtime::ValidateNavigationSceneComponentViews(views);
    }
}  // namespace Horo::Editor::SceneDocumentDetail
