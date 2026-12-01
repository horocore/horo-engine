#include "Horo/Scene/SceneSourceModel.h"

namespace Horo::Gameplay {
    class ComponentRegistry;
    struct ComponentDescriptor;
}

namespace {
    template <typename T>
    concept CompleteType = requires { sizeof(T); };

    static_assert(CompleteType<Horo::Gameplay::SerializedComponent>);
    static_assert(!CompleteType<Horo::Gameplay::ComponentDescriptor>);
    static_assert(!CompleteType<Horo::Gameplay::ComponentRegistry>);
}  // namespace
