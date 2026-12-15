#include "Horo/Editor/NavigationBakeWorkspace.h"

#include <type_traits>

namespace Horo::Application {
    class NavigationBakeApplication;
    class NavigationBakeService;
}  // namespace Horo::Application

static_assert(std::is_default_constructible_v<Horo::Editor::NavigationBakeWorkspaceSnapshot>);
static_assert(std::is_copy_constructible_v<Horo::Editor::NavigationBakeWorkspaceAccess>);

namespace {
    template <typename T>
    concept CompleteType = requires { sizeof(T); };

    static_assert(!CompleteType<Horo::Application::NavigationBakeApplication>);
    static_assert(!CompleteType<Horo::Application::NavigationBakeService>);
    static_assert(!CompleteType<Horo::Application::NavigationBakePublication>);
    static_assert(!CompleteType<Horo::Editor::NavigationViewportSnapshot>);
}  // namespace
