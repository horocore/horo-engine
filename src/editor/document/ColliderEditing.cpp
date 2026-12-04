#include "Horo/Editor/PhysicsInspector.h"
#include "Horo/Physics/PhysicsErrors.h"
#include "editor/core/document/SceneObjectEditorState.h"
#include "editor/core/document/SceneObjectMemory.h"

#include <algorithm>
#include <new>
#include <utility>

namespace Horo::Editor {
    namespace {
        /** @brief Retain the canonical transaction rejection vocabulary. */
        Error Rejected(const SceneTransactionFailure failure) {
            return MakeError(SceneTransactionError(failure));
        }

        /** @brief Resolve the explicit body hierarchy without recursion or runtime/native state. */
        Result<Math::Mat4> BodyMatrix(const std::span<const SceneSource::SceneObjectSnapshot> objects,
                                      const Runtime::PhysicsBodyReference body) {
            Math::Mat4 matrix = Math::Mat4::Identity();
            std::optional<SceneSource::SceneObjectId> next{SceneSource::SceneObjectId{body.object.value}};
            for (std::size_t depth = 0; depth <= objects.size(); ++depth) {
                if (!next)
                    break;
                const auto object = std::ranges::find(objects, *next, &SceneSource::SceneObjectSnapshot::id);
                if (object == objects.end() ||
                    (depth == 0 && (!object->components.rigidBody || object->components.rigidBody->body != body.body)))
                    return Result<Math::Mat4>::Failure(Rejected(SceneTransactionFailure::Invalid));
                const auto local = object->localTransform.TryToMatrix();
                if (local.HasError())
                    return Result<Math::Mat4>::Failure(local.ErrorValue());
                matrix = Math::Multiply(local.Value(), matrix);
                next = object->parent;
            }
            if (next)
                return Result<Math::Mat4>::Failure(Rejected(SceneTransactionFailure::Invalid));
            const auto transform = Math::TryDecomposeAffineTRS(matrix);
            if (transform.HasError())
                return Result<Math::Mat4>::Failure(transform.ErrorValue());
            if (!Math::NearlyEqual(transform.Value().scale, Math::Vec3{1, 1, 1}))
                return Result<Math::Mat4>::Failure(MakeError(Physics::PhysicsErrors::OperationUnsupported,
                                                             "Collider editing requires the explicit body's unit world scale."));
            return Result<Math::Mat4>::Success(matrix);
        }

        /** @brief Validate exact contributor generation, source and inherited body/owner edit permissions. */
        Result<void> ValidateEdit(const SceneTransactionSnapshot &snapshot, const ColliderTransformEdit &edit) {
            using enum SceneTransactionFailure;
            const auto object = std::ranges::find(snapshot.objects, edit.target.object, &SceneSource::SceneObjectSnapshot::id);
            if (const auto state = ResolveSceneObjectEditorState(snapshot.objects, edit.target.object);
                object == snapshot.objects.end() || object->generated || !state || state->effectivelyLocked)
                return Result<void>::Failure(Rejected(Unauthorized));
            const auto child = std::ranges::find(object->components.colliders, edit.target.component, &Runtime::ColliderComponent::id);
            if (child == object->components.colliders.end() || child->generation != edit.generation)
                return Result<void>::Failure(Rejected(Stale));
            if (!std::holds_alternative<Runtime::PhysicsAnalyticCollider>(child->source))
                return Result<void>::Failure(MakeError(Physics::PhysicsErrors::OperationUnsupported,
                                                       "Cooked collider source editing requires its owning shape document."));
            if (const auto bodyState = ResolveSceneObjectEditorState(snapshot.objects, {child->body.object.value});
                !bodyState || bodyState->effectivelyLocked)
                return Result<void>::Failure(Rejected(Unauthorized));
            if (const auto world = BodyMatrix(snapshot.objects, child->body); world.HasError())
                return Result<void>::Failure(world.ErrorValue());
            if (edit.transform.TryToMatrix().HasError())
                return Result<void>::Failure(Rejected(Invalid));
            return Result<void>::Success();
        }

        /** @brief Resolve portable geometry and its explicit body transform without changing authored data. */
        void ResolveColliderSource(ColliderPresentation &value, const Runtime::ColliderComponent &collider,
                                   const std::span<const SceneSource::SceneObjectSnapshot> objects) {
            if (const auto valid = Runtime::ValidateColliderComponent(collider); valid.HasError()) {
                value.diagnostic = valid.ErrorValue();
            } else if (const auto *analytic = std::get_if<Runtime::PhysicsAnalyticCollider>(&collider.source)) {
                value.shape = *analytic;
                const auto world = BodyMatrix(objects, collider.body);
                if (world.HasError())
                    value.diagnostic = world.ErrorValue();
                else
                    value.bodyToWorld = world.Value();
            } else {
                value.diagnostic =
                    MakeError(Physics::PhysicsErrors::OperationUnsupported,
                              "Cooked collider interiors are immutable. Open the owning shape source before editing its children.");
            }
        }

    }  // namespace

    /** @copydoc ProjectPhysicsColliders */
    Result<std::vector<ColliderPresentation>> ProjectPhysicsColliders(const std::span<const SceneSource::SceneObjectSnapshot> objects,
                                                                      const SceneTransactionLimits limits) {
        using Return = Result<std::vector<ColliderPresentation>>;
        if (objects.size() > limits.maximumSnapshotObjects)
            return Return::Failure(Rejected(SceneTransactionFailure::Capacity));
        try {
            std::vector<ColliderPresentation> result;
            for (const auto &object : objects) {
                const auto state = ResolveSceneObjectEditorState(objects, object.id);
                if (!state)
                    return Return::Failure(Rejected(SceneTransactionFailure::Invalid));
                for (const auto &collider : object.components.colliders) {
                    if (result.size() >= limits.maximumPreparedBytes / (sizeof(ColliderPresentation) + 512))
                        return Return::Failure(Rejected(SceneTransactionFailure::Capacity));
                    ColliderPresentation value{.target = {object.id, collider.id},
                                               .body = collider.body,
                                               .generation = collider.generation,
                                               .localTransform = {collider.localPose.translation, collider.localPose.rotation,
                                                                  collider.scale},
                                               .editable = !state->effectivelyLocked && !object.generated,
                                               .visible = state->effectivelyVisible && collider.enabled};
                    const auto body = std::ranges::find(objects, SceneSource::SceneObjectId{collider.body.object.value},
                                                        &SceneSource::SceneObjectSnapshot::id);
                    const auto bodyState = ResolveSceneObjectEditorState(objects, {collider.body.object.value});
                    value.editable = value.editable && bodyState && !bodyState->effectivelyLocked;
                    value.visible = value.visible && bodyState && bodyState->effectivelyVisible && body != objects.end() &&
                                    body->components.rigidBody && body->components.rigidBody->enabled;
                    ResolveColliderSource(value, collider, objects);
                    value.editable = value.editable && !value.diagnostic;
                    result.push_back(std::move(value));
                }
            }
            return Return::Success(std::move(result));
        } catch (const std::bad_alloc &) {
            return Return::Failure(Rejected(SceneTransactionFailure::Capacity));
        }
    }

    /** @copydoc PrepareColliderTransformEdits */
    Result<std::vector<SceneObjectReplacement>> PrepareColliderTransformEdits(const SceneTransactionSnapshot &snapshot,
                                                                              const std::span<const ColliderTransformEdit> edits,
                                                                              const SceneTransactionLimits limits) {
        using Return = Result<std::vector<SceneObjectReplacement>>;
        if (edits.empty() || edits.size() > limits.maximumChanges || snapshot.objects.size() > limits.maximumSnapshotObjects ||
            edits.size() > limits.maximumPreparedBytes / sizeof(SceneObjectReplacement))
            return Return::Failure(Rejected(SceneTransactionFailure::Capacity));
        try {
            std::vector<SceneObjectReplacement> changes;
            std::size_t remainingBytes = limits.maximumPreparedBytes;
            for (std::size_t index = 0; index < edits.size(); ++index) {
                const auto &edit = edits[index];
                for (std::size_t prior = 0; prior < index; ++prior)
                    if (edits[prior].target == edit.target)
                        return Return::Failure(Rejected(SceneTransactionFailure::Invalid));
                if (const auto valid = ValidateEdit(snapshot, edit); valid.HasError())
                    return Return::Failure(valid.ErrorValue());
                const auto object = std::ranges::find(snapshot.objects, edit.target.object, &SceneSource::SceneObjectSnapshot::id);
                // Prepare the entire object's children together so one object appears once in the atomic batch.
                if (std::ranges::any_of(changes, [&](const auto &change) {
                    return change.object == object->id;
                }))
                    continue;
                PhysicsInspectorValues values{object->components.rigidBody, object->components.colliders,
                                              object->components.physicsConstraints};
                for (auto &collider : values.colliders) {
                    const auto replacement = std::ranges::find_if(edits, [&](const auto &candidate) {
                        return candidate.target == ColliderEditTarget{object->id, collider.id};
                    });
                    if (replacement == edits.end())
                        continue;
                    collider.localPose = {replacement->transform.translation, replacement->transform.rotation};
                    collider.scale = replacement->transform.scale;
                }
                auto bounded = limits;
                bounded.maximumPreparedBytes = remainingBytes;
                auto prepared = PreparePhysicsInspectorEdit(snapshot, object->id, values, bounded);
                if (prepared.HasError())
                    return Return::Failure(prepared.ErrorValue());
                // Fingerprinting/owner preparation enforces nested storage ceilings again at Execute.
                const auto bytes =
                    sizeof(SceneObjectReplacement) + SceneDocumentDetail::EstimateSceneObjectOwnedMemoryBytes(*prepared.Value().desired);
                if (bytes > remainingBytes)
                    return Return::Failure(Rejected(SceneTransactionFailure::Capacity));
                remainingBytes -= bytes;
                changes.push_back(std::move(prepared).Value());
            }
            return Return::Success(std::move(changes));
        } catch (const std::bad_alloc &) {
            return Return::Failure(Rejected(SceneTransactionFailure::Capacity));
        }
    }
}  // namespace Horo::Editor
