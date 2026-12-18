#include "Horo/Physics/CharacterStateProjection.h"

namespace Horo::Character {
    namespace {
        bool SameRotation(const Math::Quaternion &a, const Math::Quaternion &b) {
            return a == b || a == Math::Quaternion{-b.x, -b.y, -b.z, -b.w};
        }

        bool CurrentSupport(const CharacterSupportResolution &source, const CharacterPhysicsQueryContext &query) {
            if (!query.physicsSnapshotRevision || !query.physicsWorld.IsValid() || !source.binding.shape || !source.shape.IsValid() ||
                source.shape.world != query.physicsWorld)
                return false;
            if (!source.binding.body)
                return !source.body;
            return source.body && source.body->IsValid() && source.body->world == query.physicsWorld;
        }
    }  // namespace

    /** @copydoc ResolveCharacterSupport */
    Result<std::optional<CharacterPlatformAttachment>> ResolveCharacterSupport(const CharacterGroundState &state,
                                                                               const CharacterSupportResolution &resolved,
                                                                               const CharacterPhysicsQueryContext &query,
                                                                               std::uint64_t sourceTick) {
        using Attachment = Result<std::optional<CharacterPlatformAttachment>>;
        if (state.binding != resolved.binding || !CurrentSupport(resolved, query) || sourceTick > query.tick)
            return Attachment::Failure(MakeError(CharacterErrors::HandleStale));
        if (!state.platform)
            return Attachment::Success(std::nullopt);
        if (!resolved.body || !query.platformBody)
            return Attachment::Failure(MakeError(CharacterErrors::CapabilityUnavailable));
        auto observed = query.platformBody(query.context, *resolved.body, resolved.shape, query.physicsSnapshotRevision);
        if (observed.HasError())
            return Attachment::Failure(observed.ErrorValue());
        const auto &live = observed.Value();
        const auto &base = *state.platform;
        if (!live || live->body != *resolved.body || live->shape != resolved.shape || live->motion != base.motion ||
            live->pose.translation != base.sampledPose.translation || !SameRotation(live->pose.rotation, base.sampledPose.rotation))
            return Attachment::Failure(MakeError(CharacterErrors::QuerySnapshotStale));
        CharacterPlatformAttachment attached{.body = live->body,
                                             .shape = live->shape,
                                             .localContactPoint = base.localContact,
                                             .localContactNormal = base.localNormal,
                                             .localRoot = base.localRoot,
                                             .sampledBodyPose = live->pose,
                                             .sourceTick = sourceTick,
                                             .physicsSnapshotRevision = query.physicsSnapshotRevision,
                                             .motion = live->motion};
        if (state.binding.child)
            attached.subshape = Physics::PhysicsShapeSubresourceId::FromValue(state.binding.child);
        return Attachment::Success(attached);
    }
}  // namespace Horo::Character
