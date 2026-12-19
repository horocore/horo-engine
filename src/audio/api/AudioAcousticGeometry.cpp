#include "Horo/Audio/AudioAcousticGeometry.h"

#include <algorithm>
#include <utility>

namespace Horo::Audio {
    namespace {
        /** @brief Require consistent profile and provider metadata across the full replacement. */
        bool ValidBindings(const std::span<const AudioAcousticRegionBinding> regions, const AudioAcousticProviderId provider) noexcept {
            for (std::size_t i = 0; i < regions.size(); ++i) {
                const auto &region = regions[i];
                const auto previous = regions.first(i);
                if (!region.id.IsValid() || !region.bake.IsValid() || region.bake.provider != provider ||
                    region.bake.providerVersion != regions.front().bake.providerVersion ||
                    region.bake.platformProfile != regions.front().bake.platformProfile ||
                    std::ranges::find(previous, region.id, &AudioAcousticRegionBinding::id) != previous.end())
                    return false;
            }
            return true;
        }

        /** @brief Only immutable dependencies may survive a geometry revision. */
        bool SameContext(const AudioAcousticGeometryStamp &a, const AudioAcousticGeometryStamp &b) noexcept {
            return a.scene == b.scene && a.topologyRevision == b.topologyRevision && a.provider == b.provider &&
                   a.providerGeneration == b.providerGeneration;
        }

        /** @brief Reject a late result without consuming another query's identity. */
        AudioAcousticPathResult Cancel(const AudioAcousticQuery &query) noexcept {
            return {{query.id, query.provider, query.providerGeneration, query.input.source, query.input.listener, query.input.feature,
                     AudioAcousticResultState::Cancelled, 0.0F},
                    AudioAcousticPathState::Unavailable,
                    {}};
        }
    }  // namespace

    /** @copydoc AudioAcousticGeometry::AudioAcousticGeometry */
    AudioAcousticGeometry::AudioAcousticGeometry(const AudioRoomTopology &topology) noexcept : topology_(topology) {}

    /** @brief Close admission before releasing the registry's resource leases. Preserve the high-water mark. */
    void AudioAcousticGeometry::Clear() noexcept {
        // Retiring geometry does not reset the last admitted generation of the selected provider.
        current_.scene = {};
        current_.topologyRevision = 0;
        current_.geometryRevision = 0;
        const auto oldCount = std::exchange(count_, 0);
        for (std::size_t i = 0; i < oldCount; ++i)
            entries_[i] = {};
    }

    /** @brief Synchronize with room teardown at every mutating control boundary. */
    bool AudioAcousticGeometry::Active() noexcept {
        if (IsCurrent(current_))
            return true;
        Clear();
        return false;
    }

    /** @brief Bounded scan. The active prefix contains each region at most once. */
    std::size_t AudioAcousticGeometry::Index(const AudioAcousticRegionId id) const noexcept {
        for (std::size_t i = 0; i < count_; ++i)
            if (entries_[i].ticket.region == id)
                return i;
        return count_;
    }

    /** @copydoc AudioAcousticGeometry::IsCurrent */
    bool AudioAcousticGeometry::IsCurrent(const AudioAcousticGeometryStamp &stamp) const noexcept {
        return stamp == current_ && topology_.IsCurrent(stamp.scene, stamp.topologyRevision);
    }

    /** @copydoc AudioAcousticGeometry::Matches */
    bool AudioAcousticGeometry::Matches(const AudioAcousticGeometryStamp &stamp, const AudioAcousticRegionId region,
                                        const AudioAcousticBakeIdentity &bake) const noexcept {
        const auto index = Index(region);
        return IsCurrent(stamp) && index != count_ && entries_[index].ticket.bake == bake;
    }

    /** @copydoc AudioAcousticGeometry::Reconcile */
    AudioGeometryStatus AudioAcousticGeometry::Reconcile(const AudioAcousticGeometryStamp &stamp,
                                                         const std::span<const AudioAcousticRegionBinding> regions) noexcept {
        using enum AudioGeometryStatus;
        const bool active = Active();
        // Zero cannot identify an older activation. A fresh edit with no generation must close admission.
        if (!topology_.IsCurrent(stamp.scene, stamp.topologyRevision) || stamp.geometryRevision <= lastRevision_ ||
            (stamp.providerGeneration != 0 && stamp.provider == current_.provider &&
             stamp.providerGeneration < current_.providerGeneration))
            return Stale;

        // A current world edit cannot leave the old model active even when its replacement is malformed.
        lastRevision_ = stamp.geometryRevision;
        if (regions.size() > MaximumAudioAcousticRegions || !stamp.provider.IsValid() || !stamp.providerGeneration ||
            !ValidBindings(regions, stamp.provider)) {
            Clear();
            return regions.size() > MaximumAudioAcousticRegions ? Capacity : InvalidRegion;
        }

        std::array<Entry, MaximumAudioAcousticRegions> next{};
        const bool compatible = active && SameContext(stamp, current_);
        for (std::size_t i = 0; i < regions.size(); ++i) {
            const auto &region = regions[i];
            const auto previous = compatible ? Index(region.id) : count_;
            if (previous != count_ && entries_[previous].ticket.bake == region.bake)
                next[i] = std::move(entries_[previous]);
            else
                next[i].ticket = {stamp, region.id, region.bake};
            next[i].blocked = region.blocked;
        }
        Clear();
        entries_ = std::move(next);
        count_ = regions.size();
        current_ = stamp;
        return Ok;
    }

    /** @copydoc AudioAcousticGeometry::Pending */
    std::optional<AudioAcousticRebake> AudioAcousticGeometry::Pending(const AudioAcousticRegionId id) noexcept {
        if (!Active())
            return std::nullopt;
        const auto index = Index(id);
        if (index == count_ || entries_[index].resource)
            return std::nullopt;
        return entries_[index].ticket;
    }

    /** @copydoc AudioAcousticGeometry::Install */
    AudioGeometryStatus AudioAcousticGeometry::Install(const AudioAcousticRebake &ticket, const std::span<const std::uint8_t> bytes,
                                                       std::shared_ptr<const void> resource) {
        if (Pending(ticket.region) != ticket)
            return AudioGeometryStatus::Stale;
        if (!resource || resource.use_count() == 0)
            return AudioGeometryStatus::InvalidResource;
        const auto probe = ReadAudioAcousticProbe(bytes, ticket.bake, ticket.region);
        if (!probe || !topology_.ContainsRoom(current_.scene, current_.topologyRevision, probe->room))
            return AudioGeometryStatus::InvalidResource;
        entries_[Index(ticket.region)].resource = std::move(resource);
        return AudioGeometryStatus::Ok;
    }

    /** @copydoc AudioAcousticGeometry::Begin */
    std::optional<AudioGeometryJob> AudioAcousticGeometry::Begin(const AudioAcousticRegionId id, const AudioAcousticQuery &query) noexcept {
        const auto owner = current_.scene.owner;
        if (!Active() || !query.id.IsValid() || query.id.owner != owner || query.provider != current_.provider ||
            query.providerGeneration != current_.providerGeneration || query.input.feature != AudioAcousticFeature::Occlusion ||
            !query.input.source.IsValid() || query.input.source.owner != owner || !query.input.listener.IsValid() ||
            query.input.listener.owner != owner || !query.input.controlUpdate)
            return std::nullopt;
        const auto index = Index(id);
        if (index == count_)
            return std::nullopt;
        const auto &entry = entries_[index];
        AudioGeometryJob job;
        job.stamp_ = current_;
        job.query_ = query;
        if (entry.blocked)
            job.mode_ = AudioGeometryMode::DynamicBlocker;
        else if (entry.resource) {
            job.mode_ = AudioGeometryMode::Baked;
            job.resource_ = entry.resource;
        }
        return job;
    }

    /** @copydoc AudioAcousticGeometry::Project */
    AudioAcousticPathResult AudioAcousticGeometry::Project(const AudioGeometryJob &job, const AudioAcousticPathResult &result) noexcept {
        const auto &query = job.query_;
        const auto &direct = result.occlusion;
        if (!Active() || job.stamp_ != current_ || direct.query != query.id || direct.provider != query.provider ||
            direct.providerGeneration != query.providerGeneration || direct.source != query.input.source ||
            direct.listener != query.input.listener || direct.feature != query.input.feature)
            return Cancel(query);
        if (job.mode_ != AudioGeometryMode::Baked || !job.resource_)
            return {direct, AudioAcousticPathState::Unavailable, {}};
        return result;
    }

    /** @copydoc AudioAcousticGeometry::Retire */
    bool AudioAcousticGeometry::Retire(const AudioAcousticGeometryStamp &stamp) noexcept {
        if (!current_.geometryRevision || current_ != stamp)
            return false;
        Clear();
        return true;
    }
}  // namespace Horo::Audio
