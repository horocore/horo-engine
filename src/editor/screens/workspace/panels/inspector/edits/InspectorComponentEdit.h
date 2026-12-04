#pragma once

/** @file InspectorComponentEdit.h @brief Shared component widget and edit-session values. */

#include <array>
#include <string>

namespace Horo::Editor {
    /** @brief Persistent editing text for stable Character bindings; invalid text never enters the document. */
    struct InspectorCharacterBindings final {
        std::array<std::string, 9> text;
        bool valid{true};
        bool componentValid{};
    };

    /** @brief Semantic Character-widget interactions, separate from typed authored values. */
    struct InspectorCharacterEdit final {
        bool changed{};
        bool committed{};
        bool cancelRequested{};
        bool removeRequested{};
    };

    /** @brief Semantic Camera-widget events consumed without an ImGui dependency. */
    struct InspectorCameraEdit {
        bool cancelRequested{false};
        bool committed{false};
        bool removeRequested{false};
    };

    /** @brief Semantic Light-widget events consumed without an ImGui dependency. */
    struct InspectorLightEdit {
        bool changed{false};
        bool committed{false};
        bool cancelRequested{false};
        bool removeRequested{false};
    };

    /** @brief Semantic TriggerVolume-widget events consumed without an ImGui dependency. */
    struct InspectorTriggerVolumeEdit {
        bool cancelRequested{false};
        bool committed{false};
        bool removeRequested{false};
    };

    /** @brief Semantic AudioSource-widget events consumed without an ImGui dependency. */
    struct InspectorAudioSourceEdit {
        bool cancelRequested{false};
        bool committed{false};
        bool removeRequested{false};
    };

    /** @brief Semantic listener edit, translated to a typed component action. */
    using InspectorAudioListenerEdit = InspectorAudioSourceEdit;
}  // namespace Horo::Editor
