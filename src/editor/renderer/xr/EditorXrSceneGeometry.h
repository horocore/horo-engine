#pragma once
/** @file EditorXrSceneGeometry.h
 * @brief Non-installed camera-free canonical geometry handoff from Workspace into the actual Play Scene.
 */
#include "EditorXrSceneSourcePort.h"
#include "Horo/Foundation/Result.h"
#include "Horo/Math/SceneMath.h"
#include "Horo/Runtime/Render/MotionHistory.h"
#include "Horo/Runtime/Render/RenderScene.h"
#include "Horo/Runtime/Scene/SceneIdentity.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace Horo::Editor {
    /** @brief An authored draw hit in the current Play presentation. */
    struct EditorXrGeometryHit final {
        Runtime::SceneObjectId object;
        float distanceMeters{};
        Math::Vec3 worldPosition;
    };

    namespace XrSceneDetail {
        /** @brief Intersects one bounded table of already admitted draws and corresponding authored identities.
         * @param ray Finite world-space segment.
         * @param instances Prepared draw transforms and mesh handles.
         * @param objects Draw identities in the same order as instances.
         * @param meshes Validated and retained CPU mesh resources.
         * @param output Caller-owned storage for complete results.
         * @return Ordered hit count or an error that preserves output. */
        [[nodiscard]] Result<std::size_t> QueryPointingDraws(const Math::Ray &ray,
                                                             std::span<const Render::RenderStaticMeshInstance> instances,
                                                             std::span<const Render::RenderMotionObjectId> objects,
                                                             std::span<const Render::RenderMeshResourceView> meshes,
                                                             std::span<EditorXrGeometryHit> output);

        /** @brief Clips a normalized World ray to the nearest opaque depth-writing draw.
         * @param ray Finite World-space segment, measured in metres.
         * @param instances Exact two-sided, core-opaque draws from one admitted projection.
         * @param meshes Immutable CPU meshes retained by that projection's Scene owner.
         * @return Visible ray segment or typed failure when the bounded query cannot prove visibility. */
        [[nodiscard]] Result<Math::Ray> ClipOpaqueCanvasRay(const Math::Ray &ray,
                                                            std::span<const Render::RenderStaticMeshInstance> instances,
                                                            std::span<const Render::RenderMeshResourceView> meshes);

    }  // namespace XrSceneDetail

    /** @brief Owned exact Scene mapping and mesh leases, with cold bounded topology and allocation-free updates. */
    class PreparedEditorXrGeometry final {
        struct Impl;

    public:
        /** @brief Factory-only authority for adopting validated geometry through standard RAII allocation. */
        class ConstructionKey final {
            ConstructionKey() = default;
            friend class EditorXrSceneSourcePort;
        };

        /** @brief Adopts complete cold geometry; only the capturing source port can issue the key. */
        PreparedEditorXrGeometry(const ConstructionKey &key, std::unique_ptr<Impl> impl) noexcept;
        static constexpr std::size_t MaximumInstances = 128;
        static constexpr std::size_t MaximumSceneSlots = 4096;
        ~PreparedEditorXrGeometry();
        PreparedEditorXrGeometry(const PreparedEditorXrGeometry &) = delete;
        PreparedEditorXrGeometry &operator=(const PreparedEditorXrGeometry &) = delete;
        /** @brief Revalidates workspace lane/lifetime and exact committed document revision before publication.
         * @return Original typed stale/unavailable failure; no borrowed document pointer escapes.
         */
        [[nodiscard]] Result<void> ValidateSource() const;
        /** @brief Borrows owned immutable CPU resources through renderer cold preparation.
         * @return Canonical source generations pinned independently of cache eviction and workspace retirement.
         */
        [[nodiscard]] std::span<const Render::RenderMeshResourceView> Resources() const noexcept;
        /** @brief Borrows the most recent fully validated owned presentation values; no Scene/document pointer escapes.
         * @return Owner-lane borrow invalidated by Update/Revoke/destruction. Revalidate source before frame admission.
         */
        [[nodiscard]] std::span<const Render::RenderStaticMeshInstance> Instances() const noexcept;
        /** @brief Borrows canonical object identities in the same exact order as Instances through this preparation's lifetime. */
        [[nodiscard]] std::span<const Render::RenderMotionObjectId> MotionObjects() const noexcept;
        /** @brief Intersects the latest committed authored draws with a finite World ray.
         * @param ray World-space segment in the same coordinate basis as the draws.
         * @param output Caller-owned space for one nearest triangle hit per intersected object.
         * @return Complete hit count, ordered by distance and then identity, or a source, geometry or capacity failure.
         * @post Failure leaves output unchanged. This query is intended for an explicit pointing press. */
        [[nodiscard]] Result<std::size_t> QueryPointing(const Math::Ray &ray, std::span<EditorXrGeometryHit> output) const;
        /** @brief Updates fixed instance values against the exact candidate Scene and cached parent order.
         * @param scene SAME SceneRuntimeId and entity generations captured cold.
         * @return Synchronous instance borrow, or typed stale/structural/source/transform failure with no partial update.
         * @post No heap, hierarchy search, camera, native call or retained Scene/component pointer. Borrow ends on
         * Update/Revoke/destruction.
         */
        [[nodiscard]] Result<std::span<const Render::RenderStaticMeshInstance>> Update(const Runtime::RuntimeSceneView &scene);
        /** @brief Closes future source/transform reads without discarding owned mesh/native retirement leases. */
        void Revoke() noexcept;

    private:
        friend class EditorXrSceneSourcePort;
        std::unique_ptr<Impl> impl_;
    };

    namespace XrSceneDetail {
        /** @brief Exact canvas-local transform and visible clip volumes submitted for the headset presentation. */
        struct CanvasVisibility final {
            Math::Mat4 canvasFromWorld;
            std::array<Math::Mat4, 2> eyeClips;
            std::array<Math::ClipDepthRange, 2> depthRanges;
        };

        /** @brief Keeps the presented and pending canvas visibility and opaque draws without retaining triangles. */
        class CanvasOcclusionFrames final {
        public:
            /** @brief Stages the exact bound draw transforms and presented canvas geometry in the inactive slot. */
            [[nodiscard]] bool Prepare(std::uint64_t frame, std::span<const Render::RenderStaticMeshInstance> instances,
                                       const CanvasVisibility &visibility) noexcept;
            /** @brief Publishes only a matching successful completion and invalidates the previous presentation. */
            void Complete(std::uint64_t frame, bool presented) noexcept;
            /** @brief Revokes both slots on authoritative presentation or Scene loss. */
            void Invalidate() noexcept;
            /** @brief Resolves a ray against the current eye volumes and opaque draws with the caller's validated owner resources. */
            [[nodiscard]] Result<Math::Ray> Clip(std::uint64_t frame, const Math::Ray &ray,
                                                 std::span<const Render::RenderMeshResourceView> meshes) const;

        private:
            struct Frame final {
                std::array<Render::RenderStaticMeshInstance, PreparedEditorXrGeometry::MaximumInstances> draws;
                CanvasVisibility visibility;
                std::size_t count{};
                std::uint64_t frame{};
            };

            std::array<Frame, 2> slots_;
            std::size_t presented_{};
        };
    }  // namespace XrSceneDetail

}  // namespace Horo::Editor
