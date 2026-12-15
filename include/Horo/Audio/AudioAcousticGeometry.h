#pragma once

/** @file AudioAcousticGeometry.h
 * @brief Control-owned region invalidation and stale acoustic response filtering.
 */

#include "Horo/Audio/AudioAcousticBake.h"
#include "Horo/Audio/AudioAcousticPaths.h"
#include "Horo/Audio/AudioRoomTopology.h"

#include <memory>
#include <optional>

namespace Horo::Audio {
    /** @brief Exact identity for geometry work. Geometry revision increases across unload and provider changes. */
    struct AudioAcousticGeometryStamp final {
        AudioSceneContextHandle scene;
        std::uint64_t topologyRevision{};
        AudioAcousticProviderId provider;
        std::uint64_t providerGeneration{};
        std::uint64_t geometryRevision{};
        bool operator==(const AudioAcousticGeometryStamp &) const noexcept = default;
    };

    /** @brief Host-supplied static contribution and dynamic obstruction state for one region. */
    struct AudioAcousticRegionBinding final {
        AudioAcousticRegionId id;
        AudioAcousticBakeIdentity bake;
        bool blocked{}; /**< Moving blockers require fresh basic occlusion, without using baked paths. */
    };

    /** @brief Exact static work request. Unrelated region and blocker edits preserve its identity. */
    struct AudioAcousticRebake final {
        AudioAcousticGeometryStamp requestedAt;
        AudioAcousticRegionId region;
        AudioAcousticBakeIdentity bake;
        bool operator==(const AudioAcousticRebake &) const noexcept = default;
    };

    enum class AudioGeometryStatus : std::uint8_t {
        Ok,
        Capacity,
        Stale,
        InvalidRegion,
        InvalidResource
    };
    enum class AudioGeometryMode : std::uint8_t {
        Baked,
        PendingBake,
        DynamicBlocker
    };

    /** @brief Immutable dispatch pin. Control retains this object until worker cancellation or completion has joined.
     * @details A borrowed resource stays alive for the in-flight job only. It never enters a callback or a path result.
     */
    class AudioGeometryJob final {
    public:
        AudioGeometryJob(AudioGeometryJob &&) noexcept = default;

        /** @brief Inspect selected computation. @return Baked paths or an explicit direct-only reason. */
        [[nodiscard]] AudioGeometryMode Mode() const noexcept {
            return mode_;
        }

        /** @brief Borrow the host-prepared provider resource during worker execution. @return Null for direct-only work. */
        [[nodiscard]] const void *Resource() const noexcept {
            return resource_.get();
        }

        /** @brief Identify deferred output. @return Geometry revision and exact scene and provider identity. */
        [[nodiscard]] AudioAcousticGeometryStamp Stamp() const noexcept {
            return stamp_;
        }

    private:
        friend class AudioAcousticGeometry;
        AudioGeometryJob() = default;
        AudioAcousticGeometryStamp stamp_;
        AudioAcousticQuery query_;
        AudioGeometryMode mode_{AudioGeometryMode::PendingBake};
        std::shared_ptr<const void> resource_;
    };

    /**
     * @brief One serialized control owner per room model. The borrowed topology must outlive this registry.
     * @details Reconcile before dispatch each changed scene snapshot. Retire on unload, cancel and join old jobs,
     * and discard previously staged paths whenever their stamp is no longer current. No callback entry points.
     */
    class AudioAcousticGeometry final {
    public:
        /** @brief Bind scene authority. @param topology Control-owned room model. */
        explicit AudioAcousticGeometry(const AudioRoomTopology &topology) noexcept;
        AudioAcousticGeometry(const AudioAcousticGeometry &) = delete;
        AudioAcousticGeometry &operator=(const AudioAcousticGeometry &) = delete;

        /** @brief Replace the full region set, dropping removed resources and retaining exact unchanged static dependencies.
         * @param stamp New scene snapshot. @param regions Host-resolved dependencies, including affected adjacent regions.
         * @return Update disposition. Invalid current snapshots close admission until a valid newer publication.
         */
        [[nodiscard]] AudioGeometryStatus Reconcile(const AudioAcousticGeometryStamp &stamp,
                                                    std::span<const AudioAcousticRegionBinding> regions) noexcept;
        /** @brief Inspect a missing static resource. @param id Region identity. @return Exact work ticket if dirty. */
        [[nodiscard]] std::optional<AudioAcousticRebake> Pending(AudioAcousticRegionId id) noexcept;
        /** @brief Publish one validated host-owned bake for a room in the current topology.
         * @param ticket Exact pending work. @param bytes Cooked evidence.
         * @param resource Owning lease for the corresponding prepared provider resource.
         * @return Admission outcome. Stale and duplicate completions never replace current resources.
         */
        [[nodiscard]] AudioGeometryStatus Install(const AudioAcousticRebake &ticket, std::span<const std::uint8_t> bytes,
                                                  std::shared_ptr<const void> resource);
        /** @brief Pin one exact dispatch. @param id Region containing all path dependencies. @param query Ledger-issued query.
         * @return Owned job or empty for missing geometry or mismatched identities.
         */
        [[nodiscard]] std::optional<AudioGeometryJob> Begin(AudioAcousticRegionId id, const AudioAcousticQuery &query) noexcept;
        /** @brief Reconcile on control immediately before AdvanceAudioAcousticPaths. The ledger still validates all results.
         * @param job Original host dispatch pin. @param result Worker response.
         * @return Cancelled original query for stale work, direct-only fallback or complete matching result.
         */
        [[nodiscard]] AudioAcousticPathResult Project(const AudioGeometryJob &job, const AudioAcousticPathResult &result) noexcept;
        /** @brief Check previously copied facts before staging. @param stamp Dispatch evidence. @return True only while current. */
        [[nodiscard]] bool IsCurrent(const AudioAcousticGeometryStamp &stamp) const noexcept;
        /** @brief Check a pending or installed dependency for diagnostics. @param stamp Publication evidence.
         * @param region Stable region. @param bake Expected artifact. @return True for an exact live dependency.
         */
        [[nodiscard]] bool Matches(const AudioAcousticGeometryStamp &stamp, AudioAcousticRegionId region,
                                   const AudioAcousticBakeIdentity &bake) const noexcept;
        /** @brief Drop registry pins for one exact publication. @param stamp Unloading snapshot. @return True if retired. */
        [[nodiscard]] bool Retire(const AudioAcousticGeometryStamp &stamp) noexcept;

    private:
        struct Entry final {
            AudioAcousticRebake ticket;
            bool blocked{};
            std::shared_ptr<const void> resource;
        };

        [[nodiscard]] bool Active() noexcept;
        [[nodiscard]] std::size_t Index(AudioAcousticRegionId id) const noexcept;
        void Clear() noexcept;
        const AudioRoomTopology &topology_;
        AudioAcousticGeometryStamp current_;
        std::uint64_t lastRevision_{};
        std::size_t count_{};
        std::array<Entry, MaximumAudioAcousticRegions> entries_{};
    };
}  // namespace Horo::Audio
