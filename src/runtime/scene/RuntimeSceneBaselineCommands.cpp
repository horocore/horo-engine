#include "Horo/Assets/AssetCook.h"
#include "Horo/Assets/AssetRegistry.h"
#include "Horo/Foundation/JobSystem.h"
#include "Horo/Runtime/Scene/RuntimeScene.h"
#include "RuntimeSceneErrors.h"

#include <algorithm>
#include <utility>

namespace Horo::Runtime {
    namespace {
        /** @brief Bound the baseline and require one prepared lease per declared dependency before decoding. */
        Result<void> ValidateBaselineShape(const RuntimeSceneDefinition &definition, std::size_t resourceCount,
                                           const SceneBaselineAttachmentLimits &limits) {
            if (limits.maximumAttachments == 0 || limits.maximumEntities == 0 || limits.maximumResources == 0)
                return Result<void>::Failure(MakeError(SceneErrors::BaselineInvalid));
            if (!definition.ChildScenes().empty())
                return Result<void>::Failure(
                    MakeError(SceneErrors::BaselineUnsupported, "A baseline cannot own an Activated Scene child."));
            if (definition.Entities().size() > limits.maximumEntities || resourceCount > limits.maximumResources)
                return Result<void>::Failure(MakeError(SceneErrors::BaselineCapacityExceeded));
            if (resourceCount != definition.AssetDependencies().size())
                return Result<void>::Failure(MakeError(SceneErrors::BaselineInvalid));
            return Result<void>::Success();
        }

        /** @brief Verify both the lease metadata and decoded envelope against the same dependency. */
        Result<void> ValidateBaselineResource(const RuntimeGroupAssetLease &resource, const SceneAssetDependency &dependency) {
            if (resource.metadata.id != dependency.id || resource.metadata.expectedType != dependency.expectedType ||
                resource.artifact.Bytes().empty())
                return Result<void>::Failure(MakeError(SceneErrors::BaselineInvalid));
            auto artifact = Assets::DecodeCookedArtifactBytes(resource.artifact.Bytes());
            if (artifact.HasError())
                return Result<void>::Failure(artifact.ErrorValue());
            if (artifact.Value().id != dependency.id || artifact.Value().type != dependency.expectedType ||
                artifact.Value().payload.empty())
                return Result<void>::Failure(MakeError(SceneErrors::BaselineInvalid));
            return Result<void>::Success();
        }

        /** @brief Respect operation, parent and module cancellation between resource decodes. */
        bool AttachmentCancelled(const SceneStructuralAdmission &admission) noexcept {
            return admission.cancellation.IsCancellationRequested() || admission.ownerCancellation.IsCancellationRequested() ||
                   admission.scopeCancellation.IsCancellationRequested();
        }
    }  // namespace

    /** @copydoc SceneCommandBuffer::AttachBaseline */
    Result<void> SceneCommandBuffer::AttachBaseline(RuntimeSceneDefinition definition, std::vector<RuntimeGroupAssetLease> resources,
                                                    const SceneStructuralAdmission &admission, const SceneBaselineAttachmentLimits limits,
                                                    const SceneDefinitionRevision expectedRevision,
                                                    std::shared_ptr<const ScenePublicationCheck> publicationCheck,
                                                    std::shared_ptr<const SceneBaselineOwnership> ownership) {
        if (!publicationCheck || !ownership || !admission.scene.IsValid())
            return Result<void>::Failure(MakeError(SceneErrors::BaselineInvalid));
        if (const auto valid = ValidateBaselineShape(definition, resources.size(), limits); valid.HasError())
            return valid;
        const auto dependencies = definition.AssetDependencies();
        for (std::size_t index = 0; index < dependencies.size(); ++index) {
            if (AttachmentCancelled(admission))
                return JobCancelled();
            if (const auto valid = ValidateBaselineResource(resources[index], dependencies[index]); valid.HasError())
                return valid;
        }
        if (AttachmentCancelled(admission))
            return JobCancelled();
        if (const auto valid = publicationCheck->ValidatePublication(); valid.HasError())
            return valid;
        commands_.emplace_back(AttachBaselineCommand{std::move(definition), std::move(resources), admission, limits, expectedRevision,
                                                     std::move(publicationCheck), std::move(ownership)});
        return Result<void>::Success();
    }

    /** @copydoc SceneCommandBuffer::DetachBaseline */
    Result<void> SceneCommandBuffer::DetachBaseline(const SceneDefinitionId id, const SceneDefinitionRevision revision,
                                                    const SceneStructuralAdmission &admission,
                                                    std::shared_ptr<const ScenePublicationCheck> publicationCheck,
                                                    std::shared_ptr<const SceneBaselineOwnership> ownership) {
        if (!id.IsValid() || revision.value == 0 || !publicationCheck || !ownership || !admission.scene.IsValid())
            return Result<void>::Failure(MakeError(SceneErrors::BaselineInvalid));
        if (admission.cancellation.IsCancellationRequested() || admission.ownerCancellation.IsCancellationRequested())
            return JobCancelled();
        if (const auto valid = publicationCheck->ValidatePublication(); valid.HasError())
            return valid;
        commands_.emplace_back(DetachBaselineCommand{id, revision, admission, std::move(publicationCheck), std::move(ownership)});
        return Result<void>::Success();
    }

    /** @copydoc SceneCommandBuffer::ValidateBaselineResources */
    Result<void> SceneCommandBuffer::ValidateBaselineResources(const Assets::AssetRegistry *registry) const {
        for (const auto &command : commands_) {
            const auto *baseline = std::get_if<AttachBaselineCommand>(&command);
            if (!baseline || baseline->resources.empty())
                continue;
            if (!registry)
                return Result<void>::Failure(MakeError(SceneErrors::AssetServicesUnavailable));
            const auto snapshot = registry->Snapshot();
            for (const auto &resource : baseline->resources) {
                const auto *record = snapshot.Find(resource.metadata.id);
                if (!record)
                    return Result<void>::Failure(MakeError(SceneErrors::AssetMissing));
                if (record->type != resource.metadata.expectedType)
                    return Result<void>::Failure(MakeError(SceneErrors::AssetTypeMismatch));
            }
        }
        return Result<void>::Success();
    }
}  // namespace Horo::Runtime
