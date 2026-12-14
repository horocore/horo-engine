#pragma once

/** @file EditorXrSceneSourcePort.h @brief Non-installed attachment fence over canonical Workspace geometry sources. */

#include "Horo/Foundation/Result.h"
#include "Horo/Runtime/Scene/SceneIdentity.h"

#include <memory>

namespace Horo::Runtime {
    class PrimitiveMeshCache;
    class RuntimeSceneView;
}  // namespace Horo::Runtime

namespace Horo::Editor {
    class EditorAssetMeshCache;
    class PreparedEditorXrGeometry;
    class SceneDocument;

    namespace XrSceneDetail {
        struct SourceState;
    }

    /** @brief Requests optional built-in creation preview resources for a cold Edit graph. */
    enum class EditorXrGeometryCapture {
        AuthoredOnly,
        AuthoredAndReviewPrimitives
    };

    /** @brief Weak, attachment-owned preparation port; it cannot publish a Scene or load another asset authority. */
    class EditorXrSceneSourcePort final {
    public:
        EditorXrSceneSourcePort() = default;
        /** @brief Captures both primitive/imported geometry from the SAME canonical Workspace owners.
         * @param revision Exact definition revision passed through the actual Play factory.
         * @param candidate Exact unpublished Scene whose authored objects must all resolve to generation-safe EntityRef values.
         * @param capture Whether to pin optional default primitive meshes for staged creation previews.
         * @return Owned bounded preparation, or atomic original missing/stale/capacity/mesh/mapping failure.
         * @pre Creating owner lane; no source/document/cache borrow escapes. Missing imported meshes never silently disappear.
         * @throws std::bad_alloc For bounded cold ownership/topology storage only.
         */
        [[nodiscard]] Result<std::unique_ptr<PreparedEditorXrGeometry>> Capture(
            Runtime::SceneDefinitionRevision revision, const Runtime::RuntimeSceneView &candidate,
            EditorXrGeometryCapture capture = EditorXrGeometryCapture::AuthoredOnly) const;

    private:
        friend class EditorXrSceneSourceOwner;
        std::weak_ptr<XrSceneDetail::SourceState> state_;
    };

    /** @brief Workspace-owned fence over its real document/caches; destruction revokes before those parents die.
     * @details Declare after the document and caches. Shared fence storage never owns or prolongs those parents.
     * All capture/update/destruction run on the creating lane. Source edits are checked against the document's
     * existing revision/state authority; reload/leave/cancellation explicitly revoke retained prepared work.
     */
    class EditorXrSceneSourceOwner final {
    public:
        /** @brief Borrows the existing canonical owners; no loading, source publication or backend selection occurs. */
        EditorXrSceneSourceOwner(const SceneDocument &document, Runtime::PrimitiveMeshCache &primitives,
                                 const EditorAssetMeshCache &assets);
        ~EditorXrSceneSourceOwner();
        EditorXrSceneSourceOwner(const EditorXrSceneSourceOwner &) = delete;
        EditorXrSceneSourceOwner &operator=(const EditorXrSceneSourceOwner &) = delete;
        /** @brief Returns the same weak preparation port, without pinning the Controller/document/caches. */
        [[nodiscard]] EditorXrSceneSourcePort Port() const noexcept;

    private:
        std::shared_ptr<XrSceneDetail::SourceState> state_;
    };
}  // namespace Horo::Editor
