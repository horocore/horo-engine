#include "Horo/Editor/GuiRoute.h"

namespace Horo::Editor {
    /** @copydoc IsRoutePayloadValid */
    bool IsRoutePayloadValid(const GuiRoute &route) noexcept {
        using enum GuiRouteKind;
        switch (route.kind) {
            case Welcome:
                return std::holds_alternative<WelcomeRouteParameters>(route.parameters);
            case ProjectBrowser:
                return std::holds_alternative<ProjectBrowserRouteParameters>(route.parameters);
            case ProjectCreation:
                return std::holds_alternative<ProjectCreationRouteParameters>(route.parameters);
            case ProjectLoading:
                return std::holds_alternative<ProjectLoadingRouteParameters>(route.parameters);
            case EditorWorkspace:
                if (const auto *parameters = std::get_if<EditorWorkspaceRouteParameters>(&route.parameters))
                    return parameters->session.value != 0;
                return false;
        }

        return false;
    }

    /** @copydoc AreRoutesIdentical */
    bool AreRoutesIdentical(const GuiRoute &lhs, const GuiRoute &rhs) noexcept {
        if (lhs.kind != rhs.kind)
            return false;
        if (lhs.parameters.index() != rhs.parameters.index())
            return false;
        return lhs.parameters == rhs.parameters;
    }
}  // namespace Horo::Editor
