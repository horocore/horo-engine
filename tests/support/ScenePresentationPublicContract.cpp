#include "Horo/Prefab/PrefabObjectIdentity.h"
#include "Horo/Scene/SceneObjectEditorState.h"

namespace Horo::Gameplay {
    struct SerializedComponent;
}

namespace {
    template <typename T>
    concept CompleteType = requires { sizeof(T); };

    static_assert(Horo::Prefab::LocalObjectId{}.IsRoot());
    static_assert(!Horo::Prefab::ExpandedPrefabObjectKey{}.IsValid());
    static_assert(Horo::SceneSource::SceneObjectEditorState{}.visible);
    static_assert(!Horo::SceneSource::SceneObjectEditorState{}.locked);
    static_assert(!CompleteType<Horo::Gameplay::SerializedComponent>);
}  // namespace
