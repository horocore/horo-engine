#pragma once

#include "Horo/Scene/SceneSourceModel.h"
#include "NavigationDefinitionTestSupport.h"

namespace Horo::Tests::NavigationSettingsSupport {
    namespace N = Navigation;

    inline std::vector<SceneSource::SceneObjectSnapshot> Objects() {
        SceneSource::SceneObjectSnapshot surface{.id = {1}, .name = "Surface"};
        surface.components.navigationSurface = Runtime::NavigationSurfaceComponent{.id = Id<N::SurfaceId>(10),
                                                                                   .definition = Asset(1),
                                                                                   .profiles = {Id<N::NavigationAgentProfileId>(1)}};
        SceneSource::SceneObjectSnapshot agent{.id = {2}, .name = "Agent"};
        agent.components.navigationAgent =
            Runtime::NavigationAgentComponent{.profile = Id<N::NavigationAgentProfileId>(1), .filter = Id<N::NavigationFilterId>(4)};
        SceneSource::SceneObjectSnapshot modifier{.id = {3}, .name = "Modifier"};
        modifier.components.navigationModifier =
            Runtime::NavigationModifierComponent{.id = Id<N::NavigationModifierId>(30),
                                                 .surface = Id<N::SurfaceId>(10),
                                                 .operation = Runtime::NavigationModifierOperation::OverrideArea,
                                                 .area = Id<N::NavigationAreaId>(3)};
        return {surface, agent, modifier};
    }
}  // namespace Horo::Tests::NavigationSettingsSupport
