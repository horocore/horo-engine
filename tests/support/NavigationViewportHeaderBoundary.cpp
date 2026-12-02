#include "Horo/Editor/NavigationOverlayFilter.h"
#include "Horo/Editor/NavigationViewportAccess.h"
#include "Horo/Editor/NavigationViewportGeometry.h"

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
