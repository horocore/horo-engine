#include "Horo/Network/SceneReplicationApplyOwner.h"

#include "SceneReplicationTransformFields.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <new>

namespace Horo::Network {
    namespace {
        /** @brief Detached complete replacements and cancellation evidence owned by one Scene transaction. */
        struct TransformReplacement final {
            Runtime::EntityRef entity;
            std::optional<Math::Transform> transform;
            CancellationToken receipt;
            CancellationToken world;
            std::shared_ptr<const std::atomic_bool> codecAdmission;
        };

        /** @brief Owns a detached transform batch; RuntimeScene publishes only after complete command validation. */
        class SceneCandidate final : public IReplicationApplyCandidate {
        public:
            SceneCandidate(std::shared_ptr<Runtime::RuntimeScene> scene, std::weak_ptr<Runtime::RuntimeSceneService> service,
                           Runtime::RuntimeDispatchEvidence evidence, Runtime::RuntimeSceneView view,
                           std::vector<TransformReplacement> replacements)
                : scene_(std::move(scene)), service_(std::move(service)), evidence_(std::move(evidence)), view_(view),
                  replacements_(std::move(replacements)) {}

            /** @copydoc IReplicationApplyCandidate::Commit */
            Result<void> Commit(const CancellationToken &cancellation) override {
                if (thread_ != std::this_thread::get_id() || committed_)
                    return Result<void>::Failure(MakeError(ReplicationStateErrors::Stale));
                const auto service = service_.lock();
                if ((!scene_ && !service) || !view_.IsCurrent())
                    return Result<void>::Failure(MakeError(ReplicationStateErrors::Stale));
                Runtime::SceneCommandBuffer commands;
                for (const auto &replacement : replacements_) {
                    if (cancellation.IsCancellationRequested() || replacement.receipt.IsCancellationRequested() ||
                        replacement.world.IsCancellationRequested() || !replacement.codecAdmission->load())
                        return Result<void>::Failure(MakeError(ReplicationStateErrors::Stale));
                    if (replacement.transform)
                        commands.SetLocalTransform(replacement.entity, *replacement.transform,
                                                   {view_.RuntimeId(), {}, cancellation, replacement.receipt, replacement.world});
                }
                auto committed = Publish(service, commands);
                committed_ = committed.HasValue();
                return committed;
            }

        private:
            /** @brief Presentation-only updates still require the bound safe point but never create a Scene pose. */
            Result<void> Publish(const std::shared_ptr<Runtime::RuntimeSceneService> &service,
                                 const Runtime::SceneCommandBuffer &commands) const {
                if (commands.Empty())
                    return service ? service->ValidateReplicaPresentation(view_, evidence_) : Result<void>::Success();
                if (service)
                    return service->CommitReplicaTransformBatch(view_, commands, evidence_);
                const auto result = scene_->Commit(commands);
                return result.HasValue() ? Result<void>::Success() : Result<void>::Failure(result.ErrorValue());
            }

            std::shared_ptr<Runtime::RuntimeScene> scene_;
            std::weak_ptr<Runtime::RuntimeSceneService> service_;
            Runtime::RuntimeDispatchEvidence evidence_;
            Runtime::RuntimeSceneView view_;
            std::vector<TransformReplacement> replacements_;
            std::thread::id thread_{std::this_thread::get_id()};
            bool committed_{};
        };

        /** @brief Applies one finite representable network scalar to a declared typed property. */
        Result<void> SetField(Math::Transform &transform, const SceneReplicationProperty property, const ReplicationRuntimeValue &value) {
            if (property == SceneReplicationProperty::AnimationActionTag) {
                if (const auto *tag = std::get_if<std::int64_t>(&value);
                    tag && *tag >= 0 && *tag <= std::numeric_limits<std::int32_t>::max())
                    return Result<void>::Success();
                return Result<void>::Failure(MakeError(ReplicationStateErrors::Invalid));
            }
            const auto *number = std::get_if<double>(&value);
            if (!number || !std::isfinite(*number) || std::abs(*number) > std::numeric_limits<float>::max())
                return Result<void>::Failure(MakeError(ReplicationStateErrors::Invalid));
            if (!Detail::IsVelocityProperty(property))
                Detail::TransformScalar(transform, property) = static_cast<float>(*number);
            return Result<void>::Success();
        }

        /** @brief Revalidates decoded provenance and copies the exact receiving Scene transform before semantic edits. */
        Result<Math::Transform> ResolveLocalTransform(const Runtime::RuntimeSceneView &view, const ReplicationApplyUpdate &update,
                                                      const ReplicationSchemaId schema, const ReplicationSchemaVersion version) {
            if (!update.state.IsCurrent() || update.mapping.provenance.schema != schema ||
                update.mapping.provenance.schemaVersion != version || update.mapping.entity.runtime != view.RuntimeId() ||
                !update.role.IsValid() || update.role.object != update.mapping.object || update.role.schema != schema ||
                update.role.schemaVersion != version ||
                (update.role.role != ReplicationExecutionRole::SimulatedClient &&
                 update.role.role != ReplicationExecutionRole::AutonomousClient))
                return Result<Math::Transform>::Failure(MakeError(ReplicationStateErrors::Stale));
            auto entity = view.Get(update.mapping.entity);
            if (entity.HasError())
                return Result<Math::Transform>::Failure(entity.ErrorValue());
            return Result<Math::Transform>::Success(*entity.Value().PresentationLocalTransform());
        }

        /** @brief Validates stable sorted field identities before indexing their transform properties. */
        bool ValidField(const SceneReplicationFieldBinding &field, const FieldId previous) noexcept {
            return field.field.IsValid() && field.field != previous && field.property <= SceneReplicationProperty::AnimationActionTag;
        }

        /** @brief Owns exactly one field per transform property for both Scene ownership modes. */
        Result<std::vector<SceneReplicationFieldBinding>> ValidateBindings(ReplicationSchemaId schema, ReplicationSchemaVersion version,
                                                                           std::span<const SceneReplicationFieldBinding> fields) {
            using Bindings = Result<std::vector<SceneReplicationFieldBinding>>;
            if (!schema.IsValid() || !version.IsValid() || fields.empty() || fields.size() > Detail::SceneTransformPropertyCount)
                return Bindings::Failure(MakeError(ReplicationStateErrors::Invalid));
            std::vector<SceneReplicationFieldBinding> bindings{fields.begin(), fields.end()};
            std::ranges::sort(bindings, {}, &SceneReplicationFieldBinding::field);
            Detail::SceneTransformProperties properties;
            FieldId previous;
            for (const auto &field : bindings) {
                if (!ValidField(field, previous))
                    return Bindings::Failure(MakeError(ReplicationStateErrors::Invalid));
                const auto index = Detail::TransformPropertyIndex(field.property);
                if (properties.test(index))
                    return Bindings::Failure(MakeError(ReplicationStateErrors::Invalid));
                properties.set(index);
                previous = field.field;
            }
            if (!Detail::HasCompleteRotation(Detail::RotationPropertyCount(properties)))
                return Bindings::Failure(MakeError(ReplicationStateErrors::Invalid));
            return Bindings::Success(std::move(bindings));
        }

        /** @brief Reports whether the decoded update contains a pose after validating every scalar. */
        Result<bool> ProjectFields(Math::Transform &transform, const ReplicationDecodedState &state,
                                   std::span<const SceneReplicationFieldBinding> bindings) {
            Detail::SceneTransformProperties properties;
            bool writesPose{};
            for (const auto &field : state.Fields()) {
                const auto binding = std::ranges::find(bindings, field.field, &SceneReplicationFieldBinding::field);
                if (binding == bindings.end())
                    return Result<bool>::Failure(MakeError(ReplicationStateErrors::Invalid));
                if (const auto set = SetField(transform, binding->property, field.value); set.HasError())
                    return Result<bool>::Failure(set.ErrorValue());
                writesPose = writesPose || binding->property <= SceneReplicationProperty::RotationW;
                properties.set(Detail::TransformPropertyIndex(binding->property));
            }
            const auto rotationCount = Detail::RotationPropertyCount(properties);
            if (!Detail::HasCompleteRotation(rotationCount))
                return Result<bool>::Failure(MakeError(ReplicationStateErrors::Invalid));
            if (rotationCount != 0) {
                const auto rotation = transform.rotation.TryNormalized();
                if (rotation.HasError())
                    return Result<bool>::Failure(MakeError(ReplicationStateErrors::Invalid));
                transform.rotation = rotation.Value();
            }
            return Result<bool>::Success(writesPose);
        }
    }  // namespace

    /** @copydoc SceneReplicationApplyOwner::SceneReplicationApplyOwner */
    SceneReplicationApplyOwner::SceneReplicationApplyOwner(ConstructionKey, std::shared_ptr<Runtime::RuntimeScene> scene,
                                                           const ReplicationSchemaId schema, const ReplicationSchemaVersion version,
                                                           std::vector<SceneReplicationFieldBinding> fields)
        : scene_(std::move(scene)), schema_(schema), version_(version), fields_(std::move(fields)) {}

    /** @copydoc SceneReplicationApplyOwner::SceneReplicationApplyOwner */
    SceneReplicationApplyOwner::SceneReplicationApplyOwner(ConstructionKey, std::weak_ptr<Runtime::RuntimeSceneService> service,
                                                           Runtime::RuntimeSceneView view, Runtime::RuntimeDispatchEvidence evidence,
                                                           const ReplicationSchemaId schema, const ReplicationSchemaVersion version,
                                                           std::vector<SceneReplicationFieldBinding> fields)
        : service_(std::move(service)), serviceView_(std::move(view)), evidence_(std::move(evidence)), schema_(schema), version_(version),
          fields_(std::move(fields)) {}

    /** @copydoc SceneReplicationApplyOwner::Create */
    Result<std::shared_ptr<SceneReplicationApplyOwner>> SceneReplicationApplyOwner::Create(
        std::shared_ptr<Runtime::RuntimeScene> scene, const ReplicationSchemaId schema, const ReplicationSchemaVersion version,
        const std::span<const SceneReplicationFieldBinding> fields) {
        using Owner = Result<std::shared_ptr<SceneReplicationApplyOwner>>;
        if (!scene)
            return Owner::Failure(MakeError(ReplicationStateErrors::Invalid));
        try {
            auto bindings = ValidateBindings(schema, version, fields);
            if (bindings.HasError())
                return Owner::Failure(std::move(bindings).ErrorValue());
            return Owner::Success(std::make_shared<SceneReplicationApplyOwner>(ConstructionKey{}, std::move(scene), schema, version,
                                                                               std::move(bindings).Value()));
        } catch (const std::bad_alloc &) {
            return Owner::Failure(MakeError(ReplicationStateErrors::Capacity));
        }
    }

    /** @copydoc SceneReplicationApplyOwner::CreateForService */
    Result<std::shared_ptr<SceneReplicationApplyOwner>> SceneReplicationApplyOwner::CreateForService(
        std::weak_ptr<Runtime::RuntimeSceneService> service, Runtime::RuntimeSceneView view, Runtime::RuntimeDispatchEvidence evidence,
        const ReplicationSchemaId schema, const ReplicationSchemaVersion version,
        const std::span<const SceneReplicationFieldBinding> fields) {
        using Owner = Result<std::shared_ptr<SceneReplicationApplyOwner>>;
        const auto retained = service.lock();
        if (!retained || !view.IsCurrent())
            return Owner::Failure(MakeError(ReplicationStateErrors::Stale));
        try {
            auto bindings = ValidateBindings(schema, version, fields);
            if (bindings.HasError())
                return Owner::Failure(std::move(bindings).ErrorValue());
            return Owner::Success(std::make_shared<SceneReplicationApplyOwner>(ConstructionKey{}, std::move(service), std::move(view),
                                                                               std::move(evidence), schema, version,
                                                                               std::move(bindings).Value()));
        } catch (const std::bad_alloc &) {
            return Owner::Failure(MakeError(ReplicationStateErrors::Capacity));
        }
    }

    /** @copydoc SceneReplicationApplyOwner::Prepare */
    Result<std::unique_ptr<IReplicationApplyCandidate>> SceneReplicationApplyOwner::Prepare(
        const std::span<const ReplicationApplyUpdate> updates) {
        if (thread_ != std::this_thread::get_id() || updates.empty() || updates.size() > 4096)
            return Result<std::unique_ptr<IReplicationApplyCandidate>>::Failure(MakeError(ReplicationStateErrors::Invalid));
        const auto service = service_.lock();
        if (!scene_ && !service)
            return Result<std::unique_ptr<IReplicationApplyCandidate>>::Failure(MakeError(ReplicationStateErrors::Stale));
        const auto view = scene_ ? scene_->View() : serviceView_;
        if (!view.IsCurrent())
            return Result<std::unique_ptr<IReplicationApplyCandidate>>::Failure(MakeError(ReplicationStateErrors::Stale));
        std::vector<TransformReplacement> replacements;
        replacements.reserve(updates.size());
        for (const auto &update : updates) {
            if (std::ranges::find(replacements, update.mapping.entity, &TransformReplacement::entity) != replacements.end())
                return Result<std::unique_ptr<IReplicationApplyCandidate>>::Failure(MakeError(ReplicationStateErrors::Invalid));
            if (update.state.mapping_ != update.mapping)
                return Result<std::unique_ptr<IReplicationApplyCandidate>>::Failure(MakeError(ReplicationStateErrors::Stale));
            auto current = ResolveLocalTransform(view, update, schema_, version_);
            if (current.HasError())
                return Result<std::unique_ptr<IReplicationApplyCandidate>>::Failure(current.ErrorValue());
            auto transform = std::move(current).Value();
            const auto projected = ProjectFields(transform, update.state, fields_);
            if (projected.HasError())
                return Result<std::unique_ptr<IReplicationApplyCandidate>>::Failure(projected.ErrorValue());
            replacements.emplace_back(update.mapping.entity, projected.Value() ? std::optional{transform} : std::nullopt,
                                      update.cancellation, update.worldCancellation, update.state.admission_);
        }
        return Result<std::unique_ptr<IReplicationApplyCandidate>>::Success(
            std::make_unique<SceneCandidate>(scene_, service_, evidence_, view, std::move(replacements)));
    }
}  // namespace Horo::Network
