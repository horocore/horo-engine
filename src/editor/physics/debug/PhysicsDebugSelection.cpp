#include "PhysicsDebugSelection.h"

#include <variant>

namespace Horo::Editor {
    namespace {
        using Status = PhysicsDebugSelectionStatus;
        using Context = PhysicsDebugSelectionContext;
        using Selection = PhysicsDebugSelection;
        using Object = Runtime::PhysicsSceneComponentView;
        using Key = Physics::PhysicsDiagnosticContextKey;

        /** @brief Require exactly one match before projecting any target, independent of input order. */
        template <typename T> Selection Unique(std::span<const T> rows, auto matches, auto project) noexcept {
            const T *found{};
            for (const auto &row : rows) {
                if (!matches(row))
                    continue;
                if (found)
                    return {Status::Ambiguous};
                found = &row;
            }
            return found ? project(*found) : Selection{Status::Missing};
        }

        /** @brief Only current, enabled authored producers can back a resident binding. */
        Selection Component(const Object &object, const auto &component) noexcept {
            if (!component.id.IsValid() || component.generation == 0)
                return {Status::Invalid};
            if (!component.enabled)
                return {Status::Stale};
            return {Status::Resolved, object.owner, component.id, component.generation};
        }

        /** @brief Match by stable object identity, never by position in a scene projection. */
        Selection OnObject(const Context &context, Runtime::SceneObjectId owner, auto project) noexcept {
            if (!owner.IsValid())
                return {Status::Invalid};
            return Unique(context.objects, [owner](const Object &object) {
                return object.owner == owner;
            }, project);
        }

        /** @brief Distinguish deleted slots from reused slots before looking up the authored object. */
        template <typename Binding>
        Selection Resolve(const Context &context, auto handle, std::span<const Binding> bindings, auto project) noexcept {
            if (!handle.IsValid())
                return {Status::Invalid};
            if (context.world != handle.world)
                return {Status::Stale};
            return Unique(bindings, [handle](const Binding &binding) {
                return binding.handle.slot.index == handle.slot.index;
            }, [&](const Binding &binding) -> Selection {
                if (binding.handle != handle)
                    return {Status::Stale};
                return OnObject(context, binding.object, [&](const Object &object) {
                    return project(binding, object);
                });
            });
        }

        /** @brief Match the rigid body slot on its authored owner. */
        Selection Body(const Context &context, Physics::BodyHandle handle,
                       std::optional<Runtime::PhysicsBodyReference> expected = std::nullopt) noexcept {
            return Resolve(context, handle, context.bodies, [expected](const auto &binding, const Object &object) -> Selection {
                if (!binding.body.IsValid())
                    return {Status::Invalid};
                if (expected && *expected != Runtime::PhysicsBodyReference{binding.object, binding.body})
                    return {Status::Stale};
                if (!object.rigidBody || object.rigidBody->body != binding.body)
                    return {Status::Missing};
                return Component(object, *object.rigidBody);
            });
        }

        /** @brief Follow the collider's explicit body reference even when authored on a different object. */
        Selection Collider(const Context &context, const Physics::PhysicsSceneShapeBinding &binding, const Object &object,
                           const Runtime::ColliderComponent &collider) noexcept {
            const auto body = Body(context, binding.body, collider.body);
            if (body.status != Status::Resolved)
                return {body.status};
            auto selection = Component(object, collider);
            if (const auto *source = std::get_if<Runtime::PhysicsShapeAssetReference>(&collider.source);
                source && selection.status == Status::Resolved) {
                if (!source->asset.IsValid())
                    return {Status::Invalid};
                selection.asset = source->asset;
            }
            return selection;
        }

        /** @brief Prefer the exact collider over any related body or query material. */
        Selection Shape(const Context &context, Physics::ShapeHandle handle, Physics::BodyHandle body = {},
                        std::uint64_t collider = 0) noexcept {
            return Resolve(context, handle, context.shapes, [&](const auto &binding, const Object &object) -> Selection {
                if (!binding.collider.IsValid())
                    return {Status::Invalid};
                if ((body != Physics::BodyHandle{} && body != binding.body) || (collider && collider != binding.collider.value))
                    return {Status::Stale};
                return Unique(object.colliders, [&](const auto &row) {
                    return row.collider == binding.collider;
                }, [&](const auto &row) {
                    return Collider(context, binding, object, row);
                });
            });
        }

        /** @brief Constraint selection belongs to its producer, independently of its endpoints. */
        Selection Constraint(const Context &context, Physics::ConstraintHandle handle) noexcept {
            return Resolve(context, handle, context.constraints, [](const auto &binding, const Object &object) -> Selection {
                if (!binding.constraint.IsValid())
                    return {Status::Invalid};
                return Unique(object.constraints, [&](const auto &row) {
                    return row.constraint == binding.constraint;
                }, [&](const auto &row) {
                    return Component(object, row);
                });
            });
        }

        /** @brief Only typed source evidence is considered. Unrelated message text is never consulted. */
        struct Sources final {
            Physics::PhysicsWorldId world;
            Physics::BodyHandle body;
            Physics::ShapeHandle shape;
            Physics::ConstraintHandle constraint;
            Runtime::SceneObjectId object;
            std::optional<Assets::AssetId> asset;
        };

        /** @brief Decode one identity with the exact key type and reject malformed representations. */
        template <typename T> Status Identity(const Physics::PhysicsDiagnosticContextValue &value, T &target) noexcept {
            const auto *identity = std::get_if<T>(&value);
            if (!identity || !identity->IsValid())
                return Status::Invalid;
            target = *identity;
            return Status::Resolved;
        }

        /** @brief Check generation evidence while unpacking each bounded context entry. */
        Status Decode(const Context &context, const Physics::PhysicsDiagnosticContextEntry &entry, Sources &sources) noexcept {
            const auto *number = std::get_if<std::uint64_t>(&entry.value);
            switch (entry.key) {
                case Key::World:
                    return Identity(entry.value, sources.world);
                case Key::Body:
                    return Identity(entry.value, sources.body);
                case Key::Shape:
                    return Identity(entry.value, sources.shape);
                case Key::Constraint:
                    return Identity(entry.value, sources.constraint);
                case Key::Asset:
                    return Identity(entry.value, sources.asset.emplace());
                case Key::SceneGeneration:
                case Key::SimulationTick:
                    if (!number || !*number)
                        return Status::Invalid;
                    return *number == (entry.key == Key::SceneGeneration ? context.sceneGeneration : context.published.completedTick)
                               ? Status::Resolved
                               : Status::Stale;
                case Key::QuerySnapshotGeneration:
                    return Status::Unsupported;
                case Key::SceneEntity:
                    if (!number || !*number)
                        return Status::Invalid;
                    sources.object = {*number};
                    return Status::Resolved;
                case Key::OperationSequence:
                    return number && *number ? Status::Resolved : Status::Invalid;
                case Key::RequestedCount:
                case Key::Capacity:
                    return number ? Status::Resolved : Status::Invalid;
            }
            return Status::Invalid;
        }

        /** @brief Select one primary target without silently discarding an incompatible handle. */
        Selection Primary(const Context &context, const Sources &sources) noexcept {
            if (sources.world.IsValid() && sources.world != context.world)
                return {Status::Stale};
            if (sources.constraint.IsValid()) {
                if (sources.body.IsValid() || sources.shape.IsValid())
                    return {Status::Ambiguous};
                return Constraint(context, sources.constraint);
            }
            if (sources.shape.IsValid())
                return Shape(context, sources.shape, sources.body);
            if (sources.body.IsValid())
                return Body(context, sources.body);
            if (sources.object.IsValid()) {
                if (!sources.world.IsValid())
                    return {Status::Unsupported};
                return OnObject(context, sources.object, [](const Object &object) {
                    return Selection{Status::Resolved, object.owner};
                });
            }
            return {sources.asset ? Status::Resolved : Status::Unsupported};
        }
    }  // namespace

    /** @copydoc ResolvePhysicsDebugSelection */
    PhysicsDebugSelection ResolvePhysicsDebugSelection(const PhysicsDebugSelectionContext &context,
                                                       const Physics::PhysicsDebugSnapshot &snapshot,
                                                       Physics::PhysicsDebugCategory category, std::size_t index,
                                                       PhysicsDebugEndpoint endpoint) noexcept {
        using Category = Physics::PhysicsDebugCategory;
        if (category >= Category::Count || endpoint > PhysicsDebugEndpoint::Second)
            return {Status::Invalid};
        if (!snapshot.Matches(context.world, context.published))
            return {Status::Stale};
        const auto rows = snapshot.Records(category);
        if (index >= rows.size())
            return {Status::Missing};
        const auto &row = rows[index];
        if (endpoint != PhysicsDebugEndpoint::Row) {
            const bool first = endpoint == PhysicsDebugEndpoint::First;
            if (const auto *contact = std::get_if<Physics::PhysicsDebugContact>(&row)) {
                const auto &side = first ? contact->event.pair.first : contact->event.pair.second;
                if (side.shape != Physics::ShapeHandle{} || side.collider)
                    return Shape(context, side.shape, side.body, side.collider);
                return Body(context, side.body);
            }
            if (const auto *pair = std::get_if<Physics::PhysicsDebugBroadphase>(&row))
                return Body(context, first ? pair->first : pair->second);
            return {Status::Invalid};
        }
        if (const auto *body = std::get_if<Physics::PhysicsDebugBody>(&row))
            return Body(context, body->body);
        if (const auto *shape = std::get_if<Physics::PhysicsDebugShape>(&row))
            return Shape(context, shape->shape, shape->body);
        if (const auto *constraint = std::get_if<Physics::PhysicsDebugConstraint>(&row))
            return Constraint(context, constraint->constraint);
        if (const auto *query = std::get_if<Physics::PhysicsDebugQuery>(&row))
            return Shape(context, query->hit.shape, query->hit.body, query->hit.collider);
        return {category == Category::Contact || category == Category::Broadphase ? Status::Ambiguous : Status::Unsupported};
    }

    /** @copydoc ResolvePhysicsDiagnosticSelection */
    PhysicsDebugSelection ResolvePhysicsDiagnosticSelection(const PhysicsDebugSelectionContext &context,
                                                            const Physics::PhysicsDiagnosticRecord &diagnostic) noexcept {
        if (diagnostic.schemaVersion != 1 || diagnostic.contextCount > diagnostic.context.size())
            return {Status::Invalid};
        Sources sources;
        for (std::size_t i = 0; i < diagnostic.contextCount; ++i) {
            const auto &entry = diagnostic.context[i];
            if (i && entry.key <= diagnostic.context[i - 1].key)
                return {Status::Invalid};
            const auto status = Decode(context, entry, sources);
            if (status != Status::Resolved)
                return {status};
        }
        auto result = Primary(context, sources);
        if (result.status != Status::Resolved)
            return result;
        if (sources.object.IsValid() && sources.object != result.object)
            return {Status::Stale};
        if (sources.asset && result.asset && sources.asset != result.asset)
            return {Status::Ambiguous};
        if (sources.asset)
            result.asset = sources.asset;
        return result;
    }
}  // namespace Horo::Editor
