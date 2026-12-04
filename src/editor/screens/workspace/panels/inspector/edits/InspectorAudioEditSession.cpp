#include "InspectorEditSession.h"
#include "editor/core/document/SceneDocumentValidation.h"
#include "editor/core/project_model/SceneObjectPresentation.h"

#include <memory>

namespace Horo::Editor {
    /** @copydoc InspectorEditSession::IsAudioSourceValid */
    bool InspectorEditSession::IsAudioSourceValid() const noexcept {
        return m_draft.audioSource.has_value() && IsValidAudioSourceComponent(*m_draft.audioSource);
    }

    /** @copydoc InspectorEditSession::IsAudioListenerValid */
    bool InspectorEditSession::IsAudioListenerValid() const noexcept {
        return m_draft.audioListener.has_value() && IsValidAudioListenerComponent(*m_draft.audioListener);
    }

    /** @copydoc InspectorEditSession::ApplyAudioSourceEdit */
    InspectorEditAction InspectorEditSession::ApplyAudioSourceEdit(const InspectorAudioSourceEdit &edit, const SceneObject &object,
                                                                   const bool allowCommands) {
        if (m_baselines.size() != 1 || m_draft.object != object.id || !object.components.audioSource.has_value() ||
            !m_draft.audioSource.has_value()) {
            return {};
        }
        if (edit.cancelRequested) {
            ResetAudioSourceDraft(object);
            return {};
        }
        if (!allowCommands || !edit.committed || !IsValidAudioSourceComponent(*m_draft.audioSource) ||
            *m_draft.audioSource == *object.components.audioSource)
            return {};

        return InspectorActions::UpdateAudioSource{object.id, std::make_shared<const Runtime::AudioSourceComponent>(*m_draft.audioSource)};
    }

    /** @copydoc InspectorEditSession::ApplyAudioListenerEdit */
    InspectorEditAction InspectorEditSession::ApplyAudioListenerEdit(const InspectorAudioListenerEdit &edit, const SceneObject &object,
                                                                     const bool allowCommands) {
        if (m_baselines.size() != 1 || m_draft.object != object.id || !object.components.audioListener.has_value() ||
            !m_draft.audioListener.has_value()) {
            return {};
        }
        if (edit.cancelRequested) {
            ResetAudioListenerDraft(object);
            return {};
        }
        if (!allowCommands || !edit.committed || !IsValidAudioListenerComponent(*m_draft.audioListener) ||
            *m_draft.audioListener == *object.components.audioListener)
            return {};

        return InspectorActions::UpdateAudioListener{object.id,
                                                      std::make_shared<const Runtime::AudioListenerComponent>(*m_draft.audioListener)};
    }
}  // namespace Horo::Editor
