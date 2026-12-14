#include "Horo/Audio/AudioRoomTopology.h"

#include <algorithm>

namespace Horo::Audio {
    namespace {
        /** @brief Index the canonical room order. Missing rooms return the end index. */
        std::size_t Index(const std::span<const AudioRoom> rooms, const AudioRoomId id) noexcept {
            const auto found = std::ranges::lower_bound(rooms, id, {}, &AudioRoom::id);
            return found != rooms.end() && found->id == id ? static_cast<std::size_t>(found - rooms.begin()) : rooms.size();
        }

        /** @brief Validate closed portals too. Parallel portals are legal when their stable IDs differ. */
        bool ValidPortals(const std::span<const AudioRoom> rooms, const std::span<const AudioPortal> portals) noexcept {
            for (std::size_t i = 0; i < portals.size(); ++i) {
                const auto &portal = portals[i];
                const auto previous = portals.first(i);
                if (!portal.id.IsValid() || portal.first == portal.second || portal.openness > AudioAcousticUnity ||
                    portal.transmission > AudioAcousticUnity || Index(rooms, portal.first) == rooms.size() ||
                    Index(rooms, portal.second) == rooms.size() ||
                    std::ranges::find(previous, portal.id, &AudioPortal::id) != previous.end())
                    return false;
            }
            return true;
        }

        /** @brief Reject duplicate or unknown memberships, including entries shadowed by a higher-priority room. */
        bool Select(const std::span<const AudioRoom> rooms, const std::span<const AudioRoomId> memberships,
                    std::size_t &selected) noexcept {
            std::array<bool, MaximumAudioRooms> seen{};
            selected = rooms.size();
            for (const auto id : memberships) {
                const auto index = Index(rooms, id);
                if (index == rooms.size() || seen[index])
                    return false;
                seen[index] = true;
                if (selected == rooms.size() || rooms[index].priority > rooms[selected].priority ||
                    (rooms[index].priority == rooms[selected].priority && index < selected))
                    selected = index;
            }
            return true;
        }
    }  // namespace

    /** @copydoc AudioRoomTopology::AudioRoomTopology */
    AudioRoomTopology::AudioRoomTopology(const AudioRuntimeId owner, const std::uint32_t sceneSlot) noexcept
        : scene_{owner, sceneSlot, 0} {}

    /** @copydoc AudioRoomTopology::Update(const AudioRoomUpdate&) */
    AudioRoomStatus AudioRoomTopology::Update(const AudioRoomUpdate &update) noexcept {
        using enum AudioRoomStatus;
        if (update.rooms.size() > MaximumAudioRooms || update.portals.size() > MaximumAudioPortals)
            return Capacity;
        if (!update.scene.IsValid() || update.scene.owner != scene_.owner || update.scene.slot != scene_.slot ||
            (revision_ ? update.scene != scene_ : update.scene.generation <= scene_.generation))
            return StaleScene;
        if (update.revision <= revision_)
            return StaleRevision;

        std::array<AudioRoom, MaximumAudioRooms> ordered{};
        std::ranges::copy(update.rooms, ordered.begin());
        const auto rooms = std::span(ordered).first(update.rooms.size());
        std::ranges::sort(rooms, {}, &AudioRoom::id);
        if ((!rooms.empty() && !rooms.front().id.IsValid()) || std::ranges::adjacent_find(rooms, {}, &AudioRoom::id) != rooms.end())
            return InvalidRoom;
        if (!ValidPortals(rooms, update.portals))
            return InvalidPortal;

        // All fallible checks precede the mutation. Control owns this model exclusively.
        scene_ = update.scene;
        revision_ = update.revision;
        count_ = rooms.size();
        rooms_ = ordered;
        energy_ = {};
        for (std::size_t i = 0; i < count_; ++i)
            energy_[i][i] = 1.0;
        for (const auto &portal : update.portals) {
            const auto a = Index(rooms, portal.first);
            const auto b = Index(rooms, portal.second);
            const double fraction = static_cast<double>(portal.openness) * portal.transmission / (AudioAcousticUnity * AudioAcousticUnity);
            energy_[a][b] = energy_[b][a] = std::max(energy_[a][b], fraction);
        }
        // Max-product Floyd-Warshall in stable ID order. Passive cycles cannot increase energy.
        for (std::size_t via = 0; via < count_; ++via)
            for (std::size_t a = 0; a < count_; ++a)
                for (std::size_t b = 0; b < count_; ++b)
                    energy_[a][b] = std::max(energy_[a][b], energy_[a][via] * energy_[via][b]);
        return Ok;
    }

    /** @copydoc AudioRoomTopology::Update(const AudioRoomUpdate&,AudioRoomSnapshot&) */
    AudioRoomStatus AudioRoomTopology::Update(const AudioRoomUpdate &update, AudioRoomSnapshot &snapshot) noexcept {
        if (const auto status = Update(update); status != AudioRoomStatus::Ok)
            return status;
        AudioRoomSnapshot next{scene_, revision_, rooms_, count_};
        std::ranges::copy(update.portals, next.portals.begin());
        next.portalCount = update.portals.size();
        snapshot = next;
        return AudioRoomStatus::Ok;
    }

    /** @copydoc AudioRoomTopology::Retire */
    bool AudioRoomTopology::Retire(const AudioSceneContextHandle scene) noexcept {
        if (!revision_ || scene != scene_)
            return false;
        revision_ = 0;
        count_ = 0;
        return true;
    }

    /** @copydoc AudioRoomTopology::IsCurrent */
    bool AudioRoomTopology::IsCurrent(const AudioSceneContextHandle scene, const std::uint64_t revision) const noexcept {
        return revision_ && scene == scene_ && revision == revision_;
    }

    /** @copydoc AudioRoomTopology::ContainsRoom */
    bool AudioRoomTopology::ContainsRoom(const AudioSceneContextHandle scene, const std::uint64_t revision,
                                         const AudioRoomId room) const noexcept {
        return IsCurrent(scene, revision) && Index(std::span(rooms_).first(count_), room) != count_;
    }

    /** @copydoc AudioRoomTopology::Resolve */
    AudioRoomPath AudioRoomTopology::Resolve(const AudioAcousticQueryInput &query, const AudioRoomObservation &observation) const noexcept {
        using enum AudioRoomStatus;
        if (!revision_ || observation.scene != scene_)
            return {StaleScene, {}, {}, {}};
        if (observation.revision != revision_)
            return {StaleRevision, {}, {}, {}};
        if (observation.sourceRooms.size() > MaximumAudioRooms || observation.listenerRooms.size() > MaximumAudioRooms)
            return {Capacity, {}, {}, {}};
        if (!query.controlUpdate || query.controlUpdate != observation.controlUpdate || !query.source.IsValid() ||
            !query.listener.IsValid() || query.source.owner != scene_.owner || query.listener.owner != scene_.owner ||
            query.source != observation.source || query.listener != observation.listener)
            return {StaleObservation, {}, {}, {}};

        const auto rooms = std::span(rooms_).first(count_);
        std::size_t source{}, listener{};
        if (!Select(rooms, observation.sourceRooms, source) || !Select(rooms, observation.listenerRooms, listener))
            return {InvalidRoom, {}, {}, {}};
        if (source == count_ || listener == count_)
            return {Outside,
                    source < count_ ? rooms[source].id : AudioRoomId{},
                    listener < count_ ? rooms[listener].id : AudioRoomId{},
                    {}};
        return {Ok, rooms[source].id, rooms[listener].id, energy_[source][listener]};
    }
}  // namespace Horo::Audio
