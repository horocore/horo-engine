#include "Horo/Editor/NavigationOverlayFilter.h"
#include "Horo/Editor/NavigationViewportAccess.h"
#include "Horo/Editor/NavigationViewportGeometry.h"

#include <type_traits>

static_assert(sizeof(Horo::Editor::NavigationOverlayFilter) > 0);
static_assert(std::is_copy_constructible_v<Horo::Editor::NavigationViewportAccess>);

namespace Horo::Runtime {
    struct UiCanvasComponent;
}

namespace Horo::SceneSource {
    struct SceneSourceDocument;
}

namespace {
    template <typename T>
    concept CompleteType = requires { sizeof(T); };

    static_assert(!CompleteType<Horo::Application::NavigationSceneBakeSource>);
    static_assert(!CompleteType<Horo::Navigation::NavigationCookedTileSet>);
    static_assert(!CompleteType<Horo::SceneSource::SceneSourceDocument>);
    static_assert(!CompleteType<Horo::Runtime::UiCanvasComponent>);
}  // namespace
