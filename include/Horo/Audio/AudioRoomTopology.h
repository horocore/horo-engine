#pragma once

/** @file AudioRoomTopology.h
 * @brief Control-owned room connectivity for off-callback acoustic queries.
 */

#include "Horo/Audio/AudioAcousticMaterial.h"
#include "Horo/Audio/AudioAcousticQuery.h"

namespace Horo::Audio {
    inline constexpr std::size_t MaximumAudioRooms = 32;
    inline constexpr std::size_t MaximumAudioPortals = 128;

    struct AudioRoomIdentityTag;
    struct AudioPortalIdentityTag;
    using AudioRoomId = AudioStableIdentity<AudioRoomIdentityTag>;
    using AudioPortalId = AudioStableIdentity<AudioPortalIdentityTag>;

    /** @brief Overlap resolves to highest priority, then lowest stable room ID. */
    struct AudioRoom final {
        AudioRoomId id;
        std::int32_t priority{};
    };

    /** @brief Bidirectional coupling between two distinct rooms, in basis points.
     * @details Zero openness closes the portal. Open area scales fully open transmitted energy linearly.
     */
    struct AudioPortal final {
        AudioPortalId id;
        AudioRoomId first;
        AudioRoomId second;
        std::uint16_t openness{};
        std::uint16_t transmission{AudioAcousticUnity};
    };

    /** @brief Complete host snapshot. Door changes and removals require a new revision. */
    struct AudioRoomUpdate final {
        AudioSceneContextHandle scene;
        std::uint64_t revision{};
        std::span<const AudioRoom> rooms;
        std::span<const AudioPortal> portals;
    };

    /** @brief Owned diagnostic copy of an admitted topology. Only populated prefixes are valid. */
    struct AudioRoomSnapshot final {
        AudioSceneContextHandle scene;
        std::uint64_t revision{};
        std::array<AudioRoom, MaximumAudioRooms> rooms{};
        std::size_t roomCount{};
        std::array<AudioPortal, MaximumAudioPortals> portals{};
        std::size_t portalCount{};
    };

    /** @brief Room memberships supplied by scene extraction for one exact source/listener observation. */
    struct AudioRoomObservation final {
        AudioSceneContextHandle scene;
        std::uint64_t revision{};
        std::uint64_t controlUpdate{};
        AudioAcousticSourceHandle source;
        AudioAcousticListenerHandle listener;
        std::span<const AudioRoomId> sourceRooms;
        std::span<const AudioRoomId> listenerRooms;
    };

    /** @brief Outside means at least one subject has no room. A valid disconnected pair instead has zero transmission. */
    enum class AudioRoomStatus : std::uint8_t {
        Ok,
        Outside,
        Capacity,
        InvalidRoom,
        InvalidPortal,
        StaleScene,
        StaleRevision,
        StaleObservation
    };

    /** @brief Copied provider facts. Transmission is a dimensionless energy ratio, present only for Ok. */
    struct AudioRoomPath final {
        AudioRoomStatus status{AudioRoomStatus::StaleObservation};
        AudioRoomId sourceRoom;
        AudioRoomId listenerRoom;
        std::optional<double> transmission;
    };

    /**
     * @brief One serialized control owner per scene slot, with no callback API or retained extraction pointers.
     * @details Prepare paths on control before dispatching provider work. Retain the observation's scene and
     * revision alongside asynchronous results and check IsCurrent before accepting them on control.
     */
    class AudioRoomTopology final {
    public:
        /** @brief Bind a runtime scene slot. @param owner Runtime generation. @param sceneSlot Nonzero scene slot. */
        AudioRoomTopology(AudioRuntimeId owner, std::uint32_t sceneSlot) noexcept;
        AudioRoomTopology(const AudioRoomTopology &) = delete;
        AudioRoomTopology &operator=(const AudioRoomTopology &) = delete;

        /** @brief Validate and replace the entire model without allocation. @param update Borrowed scene snapshot.
         * @return Ok or a rejection preserving all current paths and the revision.
         */
        [[nodiscard]] AudioRoomStatus Update(const AudioRoomUpdate &update) noexcept;
        /** @brief Capture the exact admitted room and portal facts alongside a normal topology update.
         * @param update Borrowed scene snapshot. @param snapshot Owned copy, unchanged on rejection.
         * @return The same status as the ordinary update. Use only during control-side topology publication.
         */
        [[nodiscard]] AudioRoomStatus Update(const AudioRoomUpdate &update, AudioRoomSnapshot &snapshot) noexcept;
        /** @brief Close an exact scene generation permanently. @param scene Unloading scene. @return True if retired. */
        [[nodiscard]] bool Retire(AudioSceneContextHandle scene) noexcept;
        /** @brief Revalidate deferred provider work. @param scene Expected scene. @param revision Expected topology.
         * @return True for the active exact generation and revision.
         */
        [[nodiscard]] bool IsCurrent(AudioSceneContextHandle scene, std::uint64_t revision) const noexcept;
        /** @brief Check a baked room association against the exact active model on control.
         * @param scene Owning scene. @param revision Expected topology. @param room Stable baked room identity.
         * @return True only for a room in the current scene and revision.
         */
        [[nodiscard]] bool ContainsRoom(AudioSceneContextHandle scene, std::uint64_t revision, AudioRoomId room) const noexcept;
        /** @brief Select memberships and copy the strongest precomputed path for a provider query on control.
         * @param query Current query inputs. @param observation Extracted membership at that control update.
         * @return Room pair and transmitted energy, outside status or rejection.
         */
        [[nodiscard]] AudioRoomPath Resolve(const AudioAcousticQueryInput &query, const AudioRoomObservation &observation) const noexcept;

    private:
        using Transmission = std::array<std::array<double, MaximumAudioRooms>, MaximumAudioRooms>;
        AudioSceneContextHandle scene_;
        std::uint64_t revision_{};
        std::array<AudioRoom, MaximumAudioRooms> rooms_{};
        std::size_t count_{};
        Transmission energy_{};
    };
}  // namespace Horo::Audio
