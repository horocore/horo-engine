#pragma once

#include "Horo/Navigation/NavigationDefinition.h"
#include "NavigationTestIdentities.h"

namespace Horo::Tests::NavigationSettingsSupport {
    namespace N = Navigation;

    inline N::NavigationDefinitionInput Definition() {
        const N::NavigationDescriptorSource source{N::NavigationDescriptorSourceKind::Project, Id<N::NavigationDescriptorSourceId>(20)};
        return {.profiles = {{Id<N::NavigationAgentProfileId>(1), "Walker"}, {Id<N::NavigationAgentProfileId>(2), "Large"}},
                .areas = {{Id<N::NavigationAreaId>(3), source, 1, {1}}, {Id<N::NavigationAreaId>(5), source, 2, {2}}},
                .filters = {{Id<N::NavigationFilterId>(4), source, {1}, {}, {{Id<N::NavigationAreaId>(3), 2}}},
                            {Id<N::NavigationFilterId>(6), source, {2}, {}, {}}}};
    }
}  // namespace Horo::Tests::NavigationSettingsSupport
