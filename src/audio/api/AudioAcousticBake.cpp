#include "Horo/Audio/AudioAcousticBake.h"

#include "Horo/Audio/AudioAcousticPaths.h"

#include <algorithm>
#include <concepts>
#include <limits>
#include <new>
#include <utility>

namespace Horo::Audio {
    namespace {
        using Bytes = std::span<const std::uint8_t>;
        using Output = std::span<std::uint8_t>;
        using Faces = std::array<AudioAcousticProperties, 6>;

        constexpr std::array<std::uint8_t, 4> Signature{'H', 'A', 'C', 'B'};
        // Version 1 offsets in bytes. No native struct padding enters either the payload or the digest.
        constexpr std::size_t FormatOffset = 4, ProviderOffset = 8, VersionOffset = 16, PlatformOffset = 20;
        constexpr std::size_t SpeedOffset = 28, ScaleOffset = 32, CountOffset = 34, HeaderBytes = 36;
        constexpr std::size_t RegionOffset = 32, RoomOffset = 40, CenterOffset = 48, ReflectionsOffset = 72;
        constexpr std::size_t ArrivalBytes = 4 + 2 * AudioAcousticBandHz.size();
        constexpr std::size_t RecordBytes = ReflectionsOffset + 6 * ArrivalBytes;
        constexpr auto MaximumDelay = static_cast<std::uint32_t>(MaximumAudioAcousticPathDelaySeconds * 1'000'000);

        /** @brief Store a fixed-width field in an already bounded record. */
        template <std::unsigned_integral T> void Put(const Output bytes, const std::size_t offset, const T value) noexcept {
            for (std::size_t i = 0; i < sizeof(T); ++i)
                bytes[offset + i] = static_cast<std::uint8_t>(value >> (8 * i));
        }

        /** @brief Load a fixed-width field after validating the containing record size. */
        template <std::unsigned_integral T> T Get(const Bytes bytes, const std::size_t offset) noexcept {
            std::uint64_t value{};
            for (std::size_t i = 0; i < sizeof(T); ++i)
                value |= static_cast<std::uint64_t>(bytes[offset + i]) << (8 * i);
            return static_cast<T>(value);
        }

        /** @brief Keep the shipping payload independent of host ABI, runtime generations and admission-only ceilings. */
        void Header(const Output bytes, const AudioAcousticBakeProfile &profile, const std::uint16_t count) noexcept {
            std::ranges::copy(Signature, bytes.begin());
            Put(bytes, FormatOffset, AudioAcousticBakeVersion);
            Put(bytes, ProviderOffset, profile.provider.Value());
            Put(bytes, VersionOffset, profile.providerVersion);
            Put(bytes, PlatformOffset, profile.platformProfile);
            Put(bytes, SpeedOffset, profile.speedMillimetresPerSecond);
            Put(bytes, ScaleOffset, profile.reflectionScale);
            Put(bytes, CountOffset, count);
        }

        /** @brief Hash only this region's dependencies. Adding a sibling must preserve reusable records. */
        Sha256Digest InputKey(const Bytes header, const AudioAcousticRegion &region, const Faces &faces) noexcept {
            constexpr std::size_t faceBytes = 16 + 4 * AudioAcousticBandHz.size();
            std::array<std::uint8_t, 40 + 6 * faceBytes> key{};
            Put(key, 0, region.id.Value());
            Put(key, 8, region.room.Value());
            for (std::size_t axis = 0; axis < 3; ++axis) {
                Put(key, 16 + 8 * axis, static_cast<std::uint32_t>(region.minimumMillimetres[axis]));
                Put(key, 20 + 8 * axis, static_cast<std::uint32_t>(region.maximumMillimetres[axis]));
            }
            for (std::size_t face = 0; face < faces.size(); ++face) {
                const auto offset = 40 + faceBytes * face;
                if (region.faces[face])
                    std::ranges::copy(region.faces[face]->asset.Bytes(), std::span(key).subspan(offset, 16).begin());
                for (std::size_t band = 0; band < faces[face].size(); ++band) {
                    Put(key, offset + 16 + 4 * band, faces[face][band].absorption);
                    Put(key, offset + 18 + 4 * band, faces[face][band].transmission);
                }
            }
            const std::array<std::span<const std::byte>, 2> fragments{std::as_bytes(header.first(CountOffset)),
                                                                      std::as_bytes(std::span(key))};
            return ComputeSha256Fragments(fragments);
        }

        /** @brief Binary search only a previously validated, strictly increasing region index. */
        Bytes Find(const Bytes bytes, const AudioAcousticRegionId region) noexcept {
            if (bytes.empty())
                return {};
            std::size_t first{};
            std::size_t end = Get<std::uint16_t>(bytes, CountOffset);
            while (first < end) {
                const auto mid = first + (end - first) / 2;
                const auto record = bytes.subspan(HeaderBytes + RecordBytes * mid, RecordBytes);
                const auto id = Get<std::uint64_t>(record, RegionOffset);
                if (id == region.Value())
                    return record;
                if (id < region.Value())
                    first = mid + 1;
                else
                    end = mid;
            }
            return {};
        }

        /** @brief Round the travel time of an integer millimetre extent to the nearest microsecond, with ties up. */
        std::uint64_t DelayMicroseconds(const std::uint64_t extent, const std::uint32_t speed) noexcept {
            return (extent * 1'000'000 + speed / 2) / speed;
        }

        /** @brief At the box center, a first reflection travels exactly one box extent along the face normal. */
        bool Solve(const AudioAcousticRegion &region, const Faces &faces, const AudioAcousticBakeProfile &profile,
                   const Output record) noexcept {
            Put(record, RegionOffset, region.id.Value());
            Put(record, RoomOffset, region.room.Value());
            for (std::size_t axis = 0; axis < 3; ++axis) {
                const std::int64_t low = region.minimumMillimetres[axis];
                const std::int64_t high = region.maximumMillimetres[axis];
                if (low >= high)
                    return false;
                const auto delay = DelayMicroseconds(static_cast<std::uint64_t>(high - low), profile.speedMillimetresPerSecond);
                if (!delay || delay > MaximumDelay)
                    return false;
                Put(record, CenterOffset + axis * 8, static_cast<std::uint64_t>(high + low));
                for (std::size_t face = axis * 2; face < axis * 2 + 2; ++face) {
                    const auto offset = ReflectionsOffset + face * ArrivalBytes;
                    Put(record, offset, static_cast<std::uint32_t>(delay));
                    for (std::size_t band = 0; band < faces[face].size(); ++band) {
                        const auto [absorption, transmission] = faces[face][band];
                        const std::uint32_t residual = AudioAcousticUnity - absorption - transmission;
                        const auto scaled = (residual * profile.reflectionScale + AudioAcousticUnity / 2) / AudioAcousticUnity;
                        Put(record, offset + 4 + band * 2, static_cast<std::uint16_t>(scaled));
                    }
                }
            }
            return true;
        }

        /** @brief Check the material generation even for a potential cache hit. */
        bool Build(const AudioAcousticRegion &region, const AudioAcousticMaterialTable &materials, const AudioAcousticBakeProfile &profile,
                   const Bytes previous, AudioAcousticBake &bake, const Output record) {
            Faces faces{};
            for (std::size_t i = 0; i < faces.size(); ++i) {
                const auto contribution = materials.Lookup(region.faces[i]);
                if (!contribution.properties)
                    return false;
                faces[i] = *contribution.properties;
            }
            const auto key = InputKey(bake.bytes, region, faces);
            const auto old = Find(previous, region.id);
            if (!old.empty() && std::ranges::equal(key.bytes, old.first(key.bytes.size()))) {
                std::ranges::copy(old, record.begin());
                ++bake.reusedRegions;
                return true;
            }
            std::ranges::copy(key.bytes, record.begin());
            return Solve(region, faces, profile, record);
        }

        /** @brief Reject invalid record fields before returning any probe, even with a matching digest. */
        bool ValidRecord(const Bytes record, const std::uint16_t scale, const std::uint64_t minimumDelay) noexcept {
            if (!Get<std::uint64_t>(record, RoomOffset))
                return false;
            for (std::size_t axis = 0; axis < 3; ++axis) {
                const auto center = static_cast<std::int64_t>(Get<std::uint64_t>(record, CenterOffset + 8 * axis));
                if (center <= 2LL * std::numeric_limits<std::int32_t>::min() || center >= 2LL * std::numeric_limits<std::int32_t>::max())
                    return false;
            }
            for (std::size_t face = 0; face < 6; ++face) {
                const auto offset = ReflectionsOffset + face * ArrivalBytes;
                const auto delay = Get<std::uint32_t>(record, offset);
                if (delay < minimumDelay || delay > MaximumDelay ||
                    (face % 2 && delay != Get<std::uint32_t>(record, offset - ArrivalBytes)))
                    return false;
                for (std::size_t band = 0; band < AudioAcousticBandHz.size(); ++band)
                    if (Get<std::uint16_t>(record, offset + 4 + 2 * band) > scale)
                        return false;
            }
            return true;
        }
    }  // namespace

    /** @copydoc BakeAudioAcoustics */
    Result<AudioAcousticBake> BakeAudioAcoustics(const AudioAcousticBakeProfile &profile,
                                                 const std::span<const AudioAcousticRegion> regions,
                                                 const AudioAcousticMaterialTable &materials, const AudioAcousticBake *previous) {
        using ResultType = Result<AudioAcousticBake>;
        if (!profile.provider.IsValid() || !profile.providerVersion || !profile.platformProfile || !profile.speedMillimetresPerSecond ||
            profile.reflectionScale > AudioAcousticUnity || !profile.maximumRegions || profile.maximumRegions > MaximumAudioAcousticRegions)
            return ResultType::Failure(MakeError(AudioErrors::CookProfileInvalid));
        if (regions.empty() || regions.size() > profile.maximumRegions || HeaderBytes + RecordBytes * regions.size() > profile.maximumBytes)
            return ResultType::Failure(MakeError(AudioErrors::CookBudgetExceeded));
        std::array<const AudioAcousticRegion *, MaximumAudioAcousticRegions> pointers{};
        const auto order = std::span(pointers).first(regions.size());
        for (std::size_t i = 0; i < regions.size(); ++i)
            order[i] = &regions[i];
        std::ranges::sort(order, {}, &AudioAcousticRegion::id);
        AudioAcousticBake bake;
        try {
            bake.bytes.resize(HeaderBytes + RecordBytes * regions.size());
        } catch (const std::bad_alloc &) {
            return ResultType::Failure(MakeError(AudioErrors::MemoryAllocationFailed));
        }
        Header(bake.bytes, profile, static_cast<std::uint16_t>(regions.size()));
        Bytes cache;
        if (previous && ValidateAudioAcousticBake(previous->bytes, previous->identity))
            cache = previous->bytes;
        for (std::size_t i = 0; i < order.size(); ++i) {
            const auto &region = *order[i];
            const auto record = Output(bake.bytes).subspan(HeaderBytes + RecordBytes * i, RecordBytes);
            if (!region.id.IsValid() || !region.room.IsValid() || (i && region.id == order[i - 1]->id) ||
                !Build(region, materials, profile, cache, bake, record))
                return ResultType::Failure(MakeError(AudioErrors::CookPayloadInvalid));
        }
        bake.identity = {profile.provider, profile.providerVersion, AudioAcousticBakeVersion, profile.platformProfile,
                         ComputeSha256(std::as_bytes(Bytes(bake.bytes)))};
        return ResultType::Success(std::move(bake));
    }

    /** @copydoc ValidateAudioAcousticBake */
    bool ValidateAudioAcousticBake(const Bytes bytes, const AudioAcousticBakeIdentity &expected) noexcept {
        if (!expected.IsValid() || bytes.size() < HeaderBytes || !std::ranges::equal(Signature, bytes.first(Signature.size())))
            return false;
        const auto count = Get<std::uint16_t>(bytes, CountOffset);
        const auto scale = Get<std::uint16_t>(bytes, ScaleOffset);
        const auto speed = Get<std::uint32_t>(bytes, SpeedOffset);
        if (!count || count > MaximumAudioAcousticRegions || bytes.size() != HeaderBytes + count * RecordBytes ||
            Get<std::uint32_t>(bytes, FormatOffset) != expected.formatVersion ||
            Get<std::uint64_t>(bytes, ProviderOffset) != expected.provider.Value() ||
            Get<std::uint32_t>(bytes, VersionOffset) != expected.providerVersion ||
            Get<std::uint64_t>(bytes, PlatformOffset) != expected.platformProfile || !speed || scale > AudioAcousticUnity ||
            ComputeSha256(std::as_bytes(bytes)) != expected.digest)
            return false;
        const auto minimumDelay = std::max<std::uint64_t>(1, DelayMicroseconds(1, speed));
        std::uint64_t previous{};
        for (std::size_t i = 0; i < count; ++i) {
            const auto record = bytes.subspan(HeaderBytes + RecordBytes * i, RecordBytes);
            const auto id = Get<std::uint64_t>(record, RegionOffset);
            if (id <= previous || !ValidRecord(record, scale, minimumDelay))
                return false;
            previous = id;
        }
        return true;
    }

    /** @copydoc ReadAudioAcousticProbe */
    std::optional<AudioAcousticProbe> ReadAudioAcousticProbe(const Bytes bytes, const AudioAcousticBakeIdentity &expected,
                                                             const AudioAcousticRegionId region) {
        if (!region.IsValid() || !ValidateAudioAcousticBake(bytes, expected))
            return std::nullopt;
        const auto record = Find(bytes, region);
        if (record.empty())
            return std::nullopt;
        AudioAcousticProbe probe{region, AudioRoomId::Create(Get<std::uint64_t>(record, RoomOffset)).Value()};
        for (std::size_t axis = 0; axis < 3; ++axis)
            probe.centerHalfMillimetres[axis] = static_cast<std::int64_t>(Get<std::uint64_t>(record, CenterOffset + axis * 8));
        for (std::size_t face = 0; face < probe.reflections.size(); ++face) {
            const auto offset = ReflectionsOffset + face * ArrivalBytes;
            auto &arrival = probe.reflections[face];
            arrival.delayMicroseconds = Get<std::uint32_t>(record, offset);
            for (std::size_t band = 0; band < arrival.energy.size(); ++band)
                arrival.energy[band] = Get<std::uint16_t>(record, offset + 4 + band * 2);
        }
        return probe;
    }
}  // namespace Horo::Audio
