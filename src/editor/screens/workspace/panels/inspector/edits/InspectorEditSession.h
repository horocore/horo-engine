#pragma once

#include "Horo/Editor/SceneTransactionContext.h"
#include "Horo/Runtime/Scene/CharacterSceneComponents.h"
#include "Horo/Runtime/Scene/SceneComponents.h"
#include "Horo/Scene/SceneObjectId.h"
#include "InspectorEditAction.h"
#include "editor/core/document/EditorDocumentRevision.h"
#include "editor/screens/workspace/panels/inspector/edits/InspectorComponentEdit.h"

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace Horo::Editor {
    struct SceneObject;

    /** @brief Per-axis mixed-value state projected from the selected object set. */
    struct InspectorTransformMixedValues {
        std::array<bool, 3> position{};
        std::array<bool, 3> rotation{};
        std::array<bool, 3> scale{};
    };

    /** @brief Per-axis fields changed by one transform widget interaction. */
    struct InspectorTransformAxisMask {
        std::array<bool, 3> position{};
        std::array<bool, 3> rotation{};
        std::array<bool, 3> scale{};

        /** @brief Reports whether at least one transform axis is included. */
        [[nodiscard]] bool Any() const noexcept;
    };

    /** @brief UI-independent draft values owned by one Inspector edit session. */
    struct InspectorObjectDraft {
        std::optional<SceneSource::SceneObjectId> object;
        std::size_t selectedObjectCount{0};
        DocumentRevision revision;
        std::string name;
        std::array<float, 3> position{};
        std::array<float, 3> rotationDegrees{};
        std::array<float, 3> scale{1.0F, 1.0F, 1.0F};
        InspectorTransformMixedValues mixed;
        std::optional<Runtime::CameraComponent> camera;
        std::optional<Runtime::LightComponent> light;
        std::optional<Runtime::TriggerVolumeComponent> triggerVolume;
        std::optional<Runtime::AudioSourceComponent> audioSource;
        std::optional<Runtime::CharacterControllerComponent> characterController;
        InspectorCharacterBindings characterBindings;
        std::string audioSoundIdentity; /**< Uncommitted UUID text; only validated typed source values become commands. */
        std::optional<Runtime::AudioListenerComponent> audioListener;
    };

    /** @brief Semantic name-widget events consumed without an ImGui dependency. */
    struct InspectorNameEdit {
        bool cancelled{false};
        bool committed{false};
    };

    /** @brief Semantic transform-widget events consumed without an ImGui dependency. */
    struct InspectorTransformEdit {
        bool changed{false};
        bool committed{false};
        bool cancelRequested{false};
        bool resetRequested{false};
        InspectorTransformAxisMask changedAxes;
    };

    /**
     * @brief Owns Inspector draft and preview lifecycle independently from rendering.
     *
     * Widget code may update the exposed draft values. Reducer methods translate
     * semantic widget events into at most one detached edit action.
     */
    class InspectorEditSession {
    public:
        /** @brief Returns the mutable presentation draft used by Inspector widgets. */
        [[nodiscard]] InspectorObjectDraft &Draft() noexcept;

        /** @brief Returns the current presentation draft. */
        [[nodiscard]] const InspectorObjectDraft &Draft() const noexcept;

        /**
         * @brief Reconciles selection/revision changes and refreshes the draft.
         * @param object Current projection of the single selected object.
         * @param revision Current document revision.
         * @return A preview-cancellation action when the previous edit session owned one.
         */
        [[nodiscard]] InspectorEditAction BeginObject(const SceneObject &object, DocumentRevision revision);

        /**
         * @brief Reconciles a complete ordered selection projection.
         * @param objects All current scene-object projections.
         * @param selectedObjects Ordered selected object identities.
         * @param primary Primary selected identity, when one exists.
         * @param revision Current document revision.
         * @param opening Scene document owner and replacement epoch for all drafts. Detached editors may omit it.
         * @return A preview-cancellation action when the previous edit session owned one.
         */
        [[nodiscard]] InspectorEditAction BeginSelection(std::span<const SceneObject> objects,
                                                         std::span<const SceneSource::SceneObjectId> selectedObjects,
                                                         std::optional<SceneSource::SceneObjectId> primary, DocumentRevision revision,
                                                         SceneTransactionSession opening = {});

        /**
         * @brief Clears the current edit session.
         * @return A preview-cancellation action when a transient preview was active.
         */
        [[nodiscard]] InspectorEditAction Clear();

        /** @brief Reduces one name edit into a typed rename action. */
        [[nodiscard]] InspectorEditAction ApplyNameEdit(const InspectorNameEdit &edit, const SceneObject &object, bool allowCommands);

        /** @brief Reduces one transform edit into preview, commit, or cancel. */
        [[nodiscard]] InspectorEditAction ApplyTransformEdit(const InspectorTransformEdit &edit, bool allowCommands);

        /** @brief Reduces one Camera edit into a typed component action. */
        [[nodiscard]] InspectorEditAction ApplyCameraEdit(const InspectorCameraEdit &edit, const SceneObject &object, bool allowCommands);

        /** @brief Reduces one Light edit into preview, commit, or cancel. */
        [[nodiscard]] InspectorEditAction ApplyLightEdit(const InspectorLightEdit &edit, const SceneObject &object, bool allowCommands);

        /** @brief Reduces one TriggerVolume edit into a typed component action. */
        [[nodiscard]] InspectorEditAction ApplyTriggerVolumeEdit(const InspectorTriggerVolumeEdit &edit, const SceneObject &object,
                                                                 bool allowCommands);

        /** @brief Reduces one AudioSource edit into a typed component action. */
        [[nodiscard]] InspectorEditAction ApplyAudioSourceEdit(const InspectorAudioSourceEdit &edit, const SceneObject &object,
                                                               bool allowCommands);
        /** @brief Reduces one listener edit into a typed component action. */
        [[nodiscard]] InspectorEditAction ApplyAudioListenerEdit(const InspectorAudioListenerEdit &edit, const SceneObject &object,
                                                                 bool allowCommands);

        /** @brief Reduces a Character edit into a validated action. New surface overrides must exist in the current catalog.
         * @param edit Widget gestures. @param object Current authored source. @param allowCommands Host admission.
         * @param surfaces Current project snapshot, absent when unavailable. @return Owned typed action or no change. */
        [[nodiscard]] InspectorEditAction ApplyCharacterEdit(const InspectorCharacterEdit &edit, const SceneObject &object,
                                                             bool allowCommands, const Physics::SurfaceCatalogSnapshot *surfaces = nullptr);
        /** @brief Reports finite geometry/policy, binding-text validity and enabled completeness. */
        [[nodiscard]] bool IsCharacterValid() const;

        /** @brief Reports whether the current transform draft is valid. */
        [[nodiscard]] bool IsTransformValid() const noexcept;

        /** @brief Reports whether the session owns a transient transform preview. */
        [[nodiscard]] bool HasTransformPreview() const noexcept;

        /** @brief Reports whether the session owns a transient Light-component preview. */
        [[nodiscard]] bool HasLightPreview() const noexcept;

        /** @brief Reports whether the current Camera draft is valid. */
        [[nodiscard]] bool IsCameraValid() const noexcept;

        /** @brief Reports whether the current Light draft is valid. */
        [[nodiscard]] bool IsLightValid() const noexcept;

        /** @brief Reports whether the current TriggerVolume draft is valid (always true when present). */
        [[nodiscard]] bool IsTriggerVolumeValid() const noexcept;

        /** @brief Reports whether the current AudioSource draft is valid. */
        [[nodiscard]] bool IsAudioSourceValid() const noexcept;
        /** @brief Reports whether the authored listener draft obeys runtime bounds. */
        [[nodiscard]] bool IsAudioListenerValid() const noexcept;

    private:
        struct ObjectTransformBaseline {
            SceneSource::SceneObjectId object;
            Math::Transform localTransform;
            std::array<float, 3> rotationDegrees{};
        };

        [[nodiscard]] static SceneSource::SceneObjectId ResolvePrimaryId(std::span<const ObjectTransformBaseline> baselines,
                                                                         std::optional<SceneSource::SceneObjectId> primary) noexcept;

        void RebuildDraft(std::span<const SceneObject> objects, std::span<const SceneSource::SceneObjectId> selectedObjects,
                          std::optional<SceneSource::SceneObjectId> primary, DocumentRevision revision);
        void ResetTransformDraft();
        void ResetLightDraft(const SceneObject &object);
        void ResetAudioSourceDraft(const SceneObject &object);
        void ResetCharacterDraft(const SceneObject &object);
        void ResetAudioListenerDraft(const SceneObject &object);
        void ClearTransformInteraction() noexcept;
        [[nodiscard]] InspectorEditAction RejectInvalidTransform(bool committed);
        [[nodiscard]] InspectorEditAction ResetTransformToIdentity();
        [[nodiscard]] InspectorEditAction CommitTransformDraft();
        [[nodiscard]] InspectorEditAction PreviewTransformDraft();
        [[nodiscard]] std::optional<std::vector<SceneObjectTransformUpdate>> BuildTransformUpdates() const;

        InspectorObjectDraft m_draft;
        SceneTransactionSession m_opening{};                       /**< Scene opening shared by every selected transform baseline. */
        std::optional<SceneTransactionSession> m_characterOpening; /**< Present only for one resolved Character edit target. */
        std::vector<ObjectTransformBaseline> m_baselines;
        InspectorTransformAxisMask m_editedAxes;
        InspectorTransformAxisMask m_relativeAxes;
        std::array<float, 3> m_referencePosition{};
        std::array<float, 3> m_referenceRotationDegrees{};
        std::array<float, 3> m_referenceScale{1.0F, 1.0F, 1.0F};
        bool m_hasTransformPreview{false};
        bool m_hasLightPreview{false};
    };
}  // namespace Horo::Editor
