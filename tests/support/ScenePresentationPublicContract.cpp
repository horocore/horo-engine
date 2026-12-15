#include "Horo/Prefab/PrefabObjectIdentity.h"
#include "Horo/Scene/SceneObjectEditorState.h"

namespace Horo::Gameplay {
    struct SerializedComponent;
}

namespace Horo::Prefab {
    class PrefabLimitProfile;
    struct PrefabProjectPolicy;
}  // namespace Horo::Prefab

namespace {
    template <typename T>
    concept CompleteType = requires { sizeof(T); };

    static_assert(Horo::Prefab::LocalObjectId{}.IsRoot());
    static_assert(!Horo::Prefab::ExpandedPrefabObjectKey{}.IsValid());
    static_assert(Horo::Prefab::MaximumPrefabObjectScopeDepth == Horo::Prefab::PrefabHardLimits::NestedPrefabDepth);
    static_assert(!CompleteType<Horo::Prefab::PrefabLimitProfile>);
    static_assert(!CompleteType<Horo::Prefab::PrefabProjectPolicy>);
    static_assert(Horo::SceneSource::SceneObjectEditorState{}.visible);
    static_assert(!Horo::SceneSource::SceneObjectEditorState{}.locked);
    static_assert(!CompleteType<Horo::Gameplay::SerializedComponent>);
}  // namespace
