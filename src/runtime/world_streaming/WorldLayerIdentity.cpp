#include "Horo/WorldStreaming/WorldLayerIdentity.h"

#include <algorithm>

namespace Horo::WorldStreaming {
    namespace {
        using namespace WorldStreamingErrors;

        Result<void> ValidateMount(const StreamingRuntimeOwnerToken &world, WorldLayerStateAuthorityState lifecycle) {
            if (!world.IsValid() || lifecycle > WorldLayerStateAuthorityState::Closed)
                return Result<void>::Failure(MakeError(LayerStateInvalid));
            if (lifecycle != WorldLayerStateAuthorityState::Active)
                return Result<void>::Failure(MakeError(LayerStateLifecycleUnavailable));
            return Result<void>::Success();
        }

        Result<void> ValidateInstance(const WorldLayerInstance &instance, const StreamingRuntimeOwnerToken &world) {
            const auto &record = instance.current;
            if (!instance.instance.IsValid() || !instance.content.IsValid() || !record.IsValid() || !instance.expected.IsValid())
                return Result<void>::Failure(MakeError(LayerStateInvalid));
            if (world != instance.expected.world || instance.expected != record.Fence())
                return Result<void>::Failure(MakeError(LayerStateStale));
            if (record.ownership.audience != WorldLayerAudience::Runtime)
                return Result<void>::Failure(MakeError(LayerStateUnsupported));
            return Result<void>::Success();
        }

        WorldLayerIdentity Project(const WorldLayerInstance &instance) {
            return {instance.expected.world.partition, instance.expected.layer, instance.instance, instance.content};
        }

        bool Follows(const WorldLayerInstance &previous, const WorldLayerInstance &next) {
            if (previous.expected.layer != next.expected.layer)
                return previous.expected.layer < next.expected.layer;
            return previous.instance < next.instance && previous.current == next.current && previous.content == next.content;
        }
    }  // namespace

    /** @copydoc ProjectWorldLayerIdentities */
    Result<std::size_t> ProjectWorldLayerIdentities(std::span<const WorldLayerInstance> instances, const StreamingRuntimeOwnerToken &world,
                                                    WorldLayerStateAuthorityState lifecycle, std::span<WorldLayerIdentity> output) {
        using Count = Result<std::size_t>;
        if (const auto mount = ValidateMount(world, lifecycle); mount.HasError())
            return Count::Failure(mount.ErrorValue());
        if (instances.size() > output.size())
            return Count::Failure(MakeError(LayerStateCapacityExceeded));
        for (std::size_t i = 0; i < instances.size(); ++i) {
            if (const auto valid = ValidateInstance(instances[i], world); valid.HasError())
                return Count::Failure(valid.ErrorValue());
            if (i && !Follows(instances[i - 1], instances[i]))
                return Count::Failure(MakeError(LayerStateInvalid));
        }
        std::ranges::transform(instances, output.begin(), Project);
        return Count::Success(instances.size());
    }

    /** @copydoc ResolveWorldLayerIdentity */
    Result<WorldLayerStateFence> ResolveWorldLayerIdentity(const WorldLayerIdentity &identity, const WorldLayerInstance &instance,
                                                           const StreamingRuntimeOwnerToken &world,
                                                           WorldLayerStateAuthorityState lifecycle) {
        using Fence = Result<WorldLayerStateFence>;
        if (const auto mount = ValidateMount(world, lifecycle); mount.HasError())
            return Fence::Failure(mount.ErrorValue());
        if (const auto valid = ValidateInstance(instance, world); valid.HasError())
            return Fence::Failure(valid.ErrorValue());
        if (!identity.partition.IsValid() || !identity.layer.IsValid() || !identity.instance.IsValid() || !identity.content.IsValid())
            return Fence::Failure(MakeError(LayerStateInvalid));
        if (identity != Project(instance))
            return Fence::Failure(MakeError(LayerStateStale));
        return Fence::Success(instance.expected);
    }
}  // namespace Horo::WorldStreaming
