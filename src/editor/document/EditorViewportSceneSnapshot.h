#pragma once

/** @file EditorViewportSceneSnapshot.h @brief Owning viewport draw data and composition handoff. */

#include "EditorAssetMeshTypes.h"
#include "Horo/Foundation/Result.h"
#include "Horo/Runtime/Render/SceneColorEncoding.h"
#include "Horo/Runtime/Scene/EntityIdentity.h"
#include "Horo/Runtime/Scene/PrimitiveMesh.h"
#include "Horo/Runtime/Scene/SceneIdentity.h"
#include "editor/core/document/EditorDocumentRevision.h"
#include "editor/core/project_model/SceneObjectLightPreview.h"
#include "editor/renderer/EditorViewportPickingView.h"

#include <array>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace Horo::Editor {
    /** @brief Exact cold-extraction object identity, including non-light transform parents. */
    struct EditorViewportEntitySource {
        Runtime::EntityRef entity;
        SceneObjectId object;
    };

    /** @brief Exact light provenance; only absent disabled runtime components retain authored values. */
    struct EditorViewportLightSource {
        Runtime::EntityRef entity;
        SceneObjectId object;
        std::optional<Runtime::LightComponent> disabledAuthoredLight;
        DocumentRevision authoredRevision;
        Runtime::SceneDefinitionRevision definitionRevision;
    };

    /** @brief Derived visual transform override indexed by actual entity slot; never authored state. */
    struct EditorViewportTransformOverride {
        Runtime::EntityRef entity;
        Math::Transform localTransform;
        bool present{};
    };

    /** @brief Reusable unpublished light bank. Full cold size preserves capacity when snapshots are copied. */
    struct EditorViewportLightStaging {
        std::vector<Render::RenderLight> lights;
        std::vector<SceneObjectId> objects;

        EditorViewportLightStaging() = default;

        // Scratch contents have no published meaning. Cold snapshot copies restore the full
        // bank size so copying a previously previewed snapshot preserves allocation-free updates.
        EditorViewportLightStaging(const EditorViewportLightStaging &)
            : lights(Render::MaximumSceneLights), objects(Render::MaximumSceneLights) {}

        EditorViewportLightStaging &operator=(const EditorViewportLightStaging &) {
            lights.resize(Render::MaximumSceneLights);
            objects.resize(Render::MaximumSceneLights);
            return *this;
        }

        EditorViewportLightStaging(EditorViewportLightStaging &&) noexcept = default;
        EditorViewportLightStaging &operator=(EditorViewportLightStaging &&) noexcept = default;
    };

    /** @brief Owns viewport draw data and mesh leases for one extracted scene revision. */
    struct EditorViewportSceneSnapshot {
        DocumentRevision documentRevision;
        Runtime::SceneRuntimeId runtimeSceneId;
        Render::SceneColorSourcePolicy lightColorSourcePolicy; /**< Explicit Editor interpretation retained for all light previews. */
        EditorViewportCamera camera;
        std::optional<EditorViewportCameraCrossFade> cameraCrossFade;
        std::vector<Runtime::PrimitiveMeshLease> meshLeases;
        std::vector<Render::RenderMeshSourceHandle> creationGhostMeshes; /**< Resources owned only by the current Scene review. */
        std::vector<EditorAssetMeshLease> importedMeshLeases;
        std::vector<EditorViewportMeshResourceView> meshResources;
        std::vector<EditorViewportInstance> instances;
        std::vector<SceneObjectId> instanceObjects;
        std::vector<EditorViewportSurfacePaint> authoredTints; /**< Untouched when selection temporarily overrides a tint. */
        std::optional<Math::Vec3> background;                  /**< Normalized clear RGB from the scene's root preview camera. */
        std::vector<Render::RenderMotionObjectId>
            instanceMotionObjects;                  /**< Tracked draw prefix. Transient editor previews append no IDs. */
        std::vector<std::uint8_t> instancePickable; /**< Parallel 0/1 editor-picking policy for render instances. */
        std::vector<Render::RenderLight> lights;
        std::vector<SceneObjectId> lightObjects;

        // Derived preview metadata and scratch are initialized only by cold extraction.
        std::vector<EditorViewportLightSource> eligibleLights;
        std::vector<EditorViewportEntitySource> authoredEntities; /**< Cold sorted object-to-entity lookup, including non-light parents. */
        std::vector<Runtime::EntityRef> instanceEntities;
        std::vector<EditorViewportTransformOverride> transformOverrides;
        std::vector<EditorViewportTransformOverride> stagedTransformOverrides;
        std::vector<Math::Mat4> stagedInstanceWorlds;
        std::array<EditorViewportLightStaging, 2> stagedLights;
        std::optional<SceneLightPreviewSet> lightOverride;

        /** @brief Projects the current viewport draw data.
         * @return Immutable borrow valid until this snapshot changes or is destroyed.
         */
        [[nodiscard]] EditorViewportSceneView View() const noexcept;

        /** @brief Projects draw data and parallel picking identities.
         * @return Immutable borrow valid until this snapshot changes or is destroyed.
         */
        [[nodiscard]] EditorViewportPickingView PickingView() const & noexcept;
        EditorViewportPickingView PickingView() const && = delete;
    };

    /** @brief Composition-owned handoff of the active screen's latest immutable viewport snapshot. */
    class EditorViewportSceneState final {
    public:
        /** @brief Replaces the active snapshot and advances the mesh generation if its resource identities changed.
         * @param snapshot Complete replacement owned by the handoff after this call.
         */
        void Replace(EditorViewportSceneSnapshot snapshot);

        /** @brief Drops the published snapshot and pending camera error when the active screen closes. */
        void Clear() noexcept;

        /** @brief Projects the active draw data for synchronous render preparation.
         * @return Immutable borrow valid until the next publication, clear or destruction.
         */
        [[nodiscard]] EditorViewportSceneView View() const noexcept;

        /** @brief Returns the authored viewport background, if any. */
        [[nodiscard]] std::optional<Math::Vec3> Background() const noexcept {
            return m_snapshot.background;
        }

        /** @brief Borrows the paint table for the same lifetime and instance order as View(). */
        [[nodiscard]] std::span<const EditorViewportSurfacePaint> AuthoredTints() const noexcept {
            return m_snapshot.authoredTints;
        }

        /** @brief Copies the selected frontend capability after cold preparation, before preview camera publication. */
        void SetCameraCrossFadeCapacity(EditorViewportCrossFadeCapacity capacity) noexcept {
            m_cameraCrossFadeCapacity = capacity;
        }

        /** @brief Returns the last host observation, if the composition has published one. */
        [[nodiscard]] std::optional<EditorViewportCrossFadeCapacity> CameraCrossFadeCapacity() const noexcept {
            return m_cameraCrossFadeCapacity;
        }

        /** @brief Copies the visual accessibility scale for the workspace's next camera extraction. */
        void SetCameraShakeScale(float scale) noexcept {
            m_cameraShakeScale = scale;
        }

        /** @brief Returns the scale captured by the composition. */
        [[nodiscard]] float CameraShakeScale() const noexcept {
            return m_cameraShakeScale;
        }

        /** @brief Carries the workspace camera publication failure to the next desktop extraction. */
        void SetCameraPreviewError(Error error) noexcept {
            m_cameraPreviewError = std::move(error);
        }

        /** @brief Consumes the exact typed failure before admitting any viewport work. */
        [[nodiscard]] std::optional<Error> TakeCameraPreviewError() noexcept {
            return std::exchange(m_cameraPreviewError, std::nullopt);
        }

        /** @brief Returns the document revision represented by the current handoff snapshot. */
        [[nodiscard]] DocumentRevision Revision() const noexcept {
            return m_snapshot.documentRevision;
        }

        /** @brief Returns the runtime-scene identity represented by the current handoff snapshot. */
        [[nodiscard]] Runtime::SceneRuntimeId RuntimeSceneId() const noexcept {
            return m_snapshot.runtimeSceneId;
        }

        /**
         * @brief Returns the generation changed when mesh-resource identities change.
         *
         * Camera, instance, and light updates preserve this generation because they do not require
         * resource preparation before the latest snapshot can be rendered.
         */
        [[nodiscard]] std::uint64_t MeshResourceGeneration() const noexcept {
            return m_meshResourceGeneration;
        }

    private:
        EditorViewportSceneSnapshot m_snapshot{};
        std::uint64_t m_meshResourceGeneration{};
        std::optional<EditorViewportCrossFadeCapacity> m_cameraCrossFadeCapacity;
        std::optional<Error> m_cameraPreviewError;
        float m_cameraShakeScale{1.0F};
    };
}  // namespace Horo::Editor
