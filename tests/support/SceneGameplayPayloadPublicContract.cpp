#include "Horo/Scene/SceneSourceModel.h"

namespace Horo::Gameplay {
    struct BehaviorDescriptor;
    class ComponentRegistry;
    struct ComponentDescriptor;
}  // namespace Horo::Gameplay

namespace {
    template <typename T>
    concept CompleteType = requires { sizeof(T); };

    static_assert(CompleteType<Horo::Gameplay::SerializedComponent>);
    static_assert(CompleteType<Horo::Gameplay::BehaviorComponent>);
    static_assert(!CompleteType<Horo::Gameplay::BehaviorDescriptor>);
    static_assert(!CompleteType<Horo::Gameplay::ComponentDescriptor>);
    static_assert(!CompleteType<Horo::Gameplay::ComponentRegistry>);
}  // namespace
