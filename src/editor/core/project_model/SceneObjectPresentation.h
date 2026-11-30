#pragma once

#include "Horo/Scene/SceneSourceModel.h"

#include <cstdint>
#include <optional>
#include <string>

namespace Horo::Editor {
    enum class SceneObjectKind : std::uint8_t {
        Mesh,
        GameObject,
        Camera,
        Light,
        TriggerVolume,
        AudioSource,
    };

    /** @brief Read-only presentation projection of one authored scene object. */
    struct SceneObject {
        SceneSource::SceneObjectId id;
        std::optional<SceneSource::SceneObjectId> parent;
        std::string name;
        SceneObjectKind kind{SceneObjectKind::GameObject};
        Math::Transform localTransform;
        SceneSource::SceneObjectComponentSet components;
        SceneSource::SceneObjectEditorState editorState;
        bool effectivelyVisible{true};
        bool effectivelyLocked{false};
        bool hiddenByParent{false};
        bool lockedByParent{false};
    };
}  // namespace Horo::Editor
