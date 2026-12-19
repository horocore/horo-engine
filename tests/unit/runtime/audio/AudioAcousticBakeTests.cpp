#include "AllocationProbe.h"
#include "Horo/Audio/AudioAcousticBake.h"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <limits>

namespace Horo::Audio {
    namespace {
        const AudioAcousticMaterialReference wall{Assets::AssetId::FromBytes({17}), 5};

        AudioAcousticMaterialTable Table(const std::uint16_t absorption = 1000, const std::uint64_t generation = 5) {
            AudioAcousticProperties properties;
            properties.fill({absorption, 2500});
            const auto payload = CookAudioAcousticMaterial(wall.asset, properties);
            REQUIRE(payload.HasValue());
            const std::array binding{AudioAcousticMaterialBinding{{wall.asset, generation}, payload.Value()}};
            auto table = AudioAcousticMaterialTable::Prepare(binding, 1);
            REQUIRE(table.HasValue());
            return std::move(table).Value();
        }

        AudioAcousticBakeProfile Profile() {
            AudioAcousticBakeProfile profile{AudioAcousticProviderId::Create(9).Value(), 2, 77};
            profile.reflectionScale = 8000;
            return profile;
        }

        AudioAcousticRegion Region(const std::uint64_t id) {
            return {AudioAcousticRegionId::Create(id).Value(), AudioRoomId::Create(3).Value(), {-3500, -100, 0}, {3360, 3330, 3431}};
        }

        AudioAcousticBake Bake(const std::span<const AudioAcousticRegion> regions, const AudioAcousticMaterialTable &materials,
                               const AudioAcousticBake *cache = nullptr, const AudioAcousticBakeProfile &profile = Profile()) {
            auto result = BakeAudioAcoustics(profile, regions, materials, cache);
            REQUIRE(result.HasValue());
            return std::move(result).Value();
        }

        TEST_CASE("Acoustic v1 bake has canonical bytes and center-to-wall round trips across all six bands", "[audio][acoustic][bake]") {
            std::array regions{Region(8)};
            regions[0].faces[0] = wall;
            const auto bake = Bake(regions, Table());
            REQUIRE(bake.bytes.size() == 204);
            CHECK(FormatSha256(bake.identity.digest) == "sha256:3dbb9f3aa7cdb60be34cf32686aa8b6b15994b81d1926a3ebdbf903153d3ddc0");
            const auto before = Tests::AllocationProbe::Count();
            const auto probe = ReadAudioAcousticProbe(bake.bytes, bake.identity, regions[0].id);
            const auto after = Tests::AllocationProbe::Count();
            REQUIRE(probe.has_value());
            CHECK(after == before);
            CHECK(probe->room == regions[0].room);
            CHECK(probe->centerHalfMillimetres == std::array<std::int64_t, 3>{-140, 3230, 3431});
            CHECK(probe->reflections[0].delayMicroseconds == 20000);
            CHECK(probe->reflections[3].delayMicroseconds == 10000);
            CHECK(probe->reflections[5].delayMicroseconds == 10003);
            for (std::size_t band = 0; band < AudioAcousticBandHz.size(); ++band) {
                CHECK(probe->reflections[0].energy[band] == 5200);
                CHECK(probe->reflections[1].energy[band] == 0);
            }
            CHECK_FALSE(ReadAudioAcousticProbe(bake.bytes, bake.identity, Region(1).id));
        }

        TEST_CASE("Acoustic rebuild reuses only exact region inputs and matches a fresh canonical bake", "[audio][acoustic][bake]") {
            auto materials = Table();
            std::array regions{Region(9), Region(7), Region(2)};
            regions[0].faces[1] = wall;
            const auto first = Bake(regions, materials);
            std::ranges::reverse(regions);
            const auto reordered = Bake(regions, materials, &first);
            CHECK(reordered.reusedRegions == 3);
            CHECK(reordered.identity == first.identity);
            CHECK(reordered.bytes == first.bytes);
            SECTION("Adding a sibling preserves both preexisting records") {
                const auto pair = Bake(std::span(regions).first(2), materials);
                const auto expanded = Bake(regions, materials, &pair);
                CHECK(expanded.reusedRegions == 2);
                CHECK(expanded.bytes == first.bytes);
                return;
            }
            SECTION("Material change") {
                materials = Table(2000);
            }
            SECTION("Geometry change") {
                ++regions[1].minimumMillimetres[0];
            }
            SECTION("Room change") {
                regions[1].room = AudioRoomId::Create(4).Value();
            }
            const auto rebuilt = Bake(regions, materials, &first);
            CHECK(rebuilt.reusedRegions == 2);
            CHECK(rebuilt.identity != first.identity);
            CHECK(rebuilt.bytes == Bake(regions, materials).bytes);
        }

        TEST_CASE("Acoustic generation checks survive cache hits while process-local generations stay out of artifacts",
                  "[audio][acoustic][bake]") {
            std::array regions{Region(8)};
            regions.front().faces[0] = wall;
            auto bake = Bake(regions, Table());
            const auto replacement = Table(1000, 6);
            CHECK(BakeAudioAcoustics(Profile(), regions, replacement, &bake).HasError());
            ++regions.front().faces[0]->assetGeneration;
            const auto same = Bake(regions, replacement, &bake);
            CHECK(same.bytes == bake.bytes);
            CHECK(same.reusedRegions == 1);
            bake.bytes.back() ^= 1;
            const auto recovered = Bake(regions, replacement, &bake);
            CHECK(recovered.reusedRegions == 0);
            CHECK(recovered.bytes == same.bytes);
        }

        TEST_CASE("Acoustic settings, provider version and target profile invalidate reuse and incompatible runtime identities",
                  "[audio][acoustic][bake]") {
            const std::array regions{Region(2), Region(5)};
            auto profile = Profile();
            const auto first = Bake(regions, Table());
            SECTION("Provider identity") {
                profile.provider = AudioAcousticProviderId::Create(19).Value();
            }
            SECTION("Provider version") {
                ++profile.providerVersion;
            }
            SECTION("Platform profile") {
                ++profile.platformProfile;
            }
            SECTION("Propagation speed") {
                profile.speedMillimetresPerSecond = 330000;
            }
            SECTION("Reflection settings") {
                --profile.reflectionScale;
            }
            const auto replacement = Bake(regions, Table(), &first, profile);
            CHECK(replacement.reusedRegions == 0);
            CHECK(replacement.identity != first.identity);
            CHECK_FALSE(ValidateAudioAcousticBake(first.bytes, replacement.identity));
            auto wrong = replacement.identity;
            wrong.digest = first.identity.digest;
            if (replacement.identity.provider != first.identity.provider || replacement.identity.providerVersion != 2 ||
                replacement.identity.platformProfile != 77)
                CHECK_FALSE(ValidateAudioAcousticBake(first.bytes, wrong));
            ++wrong.formatVersion;
            CHECK_FALSE(ReadAudioAcousticProbe(first.bytes, wrong, regions[0].id));
        }

        TEST_CASE("Acoustic bake rejects delays below the rounded travel time for one millimetre", "[audio][acoustic][bake]") {
            const auto table = Table();
            std::array regions{Region(2), Region(5)};
            regions.back().maximumMillimetres[2] = regions.back().minimumMillimetres[2] + 1;
            auto profile = Profile();
            std::uint32_t expected = 3;
            std::uint8_t tooShort = 1;
            SECTION("Default propagation speed") {
                REQUIRE(profile.speedMillimetresPerSecond == 343'000);
            }
            SECTION("Faster propagation permits a shorter delay") {
                profile.speedMillimetresPerSecond = 600'000;
                expected = 2;
            }
            SECTION("Half-microsecond tie rounds up") {
                profile.speedMillimetresPerSecond = 400'000;
                tooShort = 2;
            }
            const auto fresh = Bake(regions, table, nullptr, profile);
            const auto probe = ReadAudioAcousticProbe(fresh.bytes, fresh.identity, regions.back().id);
            REQUIRE(probe);
            REQUIRE(probe->reflections.back().delayMicroseconds == expected);

            // The final two v1 arrivals are opposite Z faces. Preserve their equality and the input key.
            auto previous = fresh;
            constexpr std::size_t arrivalBytes = 4 + 2 * AudioAcousticBandHz.size();
            previous.bytes[previous.bytes.size() - 2 * arrivalBytes] = tooShort;
            previous.bytes[previous.bytes.size() - arrivalBytes] = tooShort;
            previous.identity.digest = ComputeSha256(std::as_bytes(std::span(previous.bytes)));
            CHECK_FALSE(ValidateAudioAcousticBake(previous.bytes, previous.identity));
            CHECK_FALSE(ReadAudioAcousticProbe(previous.bytes, previous.identity, regions.front().id));
            const auto rebuilt = Bake(regions, table, &previous, profile);
            CHECK(rebuilt.reusedRegions == 0);
            CHECK(rebuilt.bytes == fresh.bytes);
        }

        TEST_CASE("Acoustic admission enforces bounded geometry and validates the whole artifact before exposing a probe",
                  "[audio][acoustic][bake]") {
            auto profile = Profile();
            const auto table = Table();
            std::array regions{Region(2), Region(5)};
            auto bake = Bake(regions, table);
            CHECK(BakeAudioAcoustics(profile, {}, table).HasError());
            SECTION("Every truncated prefix") {
                for (std::size_t length = 0; length < bake.bytes.size(); ++length)
                    REQUIRE_FALSE(ValidateAudioAcousticBake(std::span(bake.bytes).first(length), bake.identity));
            }
            SECTION("Budget") {
                profile.maximumRegions = 1;
                CHECK(BakeAudioAcoustics(profile, regions, table, &bake).HasError());
                profile.maximumRegions = 2;
                profile.maximumBytes = static_cast<std::uint32_t>(bake.bytes.size() - 1);
                CHECK(BakeAudioAcoustics(profile, regions, table, &bake).HasError());
                ++profile.maximumBytes;
                CHECK(Bake(regions, table, &bake, profile).reusedRegions == 2);
            }
            SECTION("Degenerate and extreme geometry") {
                regions[1].minimumMillimetres[2] = regions[1].maximumMillimetres[2];
                CHECK(BakeAudioAcoustics(profile, regions, table).HasError());
                regions[1].minimumMillimetres[2] = std::numeric_limits<std::int32_t>::min();
                regions[1].maximumMillimetres[2] = std::numeric_limits<std::int32_t>::max();
                CHECK(BakeAudioAcoustics(profile, regions, table).HasError());
            }
            SECTION("Malformed inputs") {
                profile.speedMillimetresPerSecond = 0;
                CHECK(BakeAudioAcoustics(profile, regions, table).HasError());
                regions[1].id = regions[0].id;
                CHECK(BakeAudioAcoustics(Profile(), regions, table).HasError());
            }
            SECTION("A correct digest cannot bypass the energy bound on another region") {
                bake.bytes.back() = 0xff;
                bake.identity.digest = ComputeSha256(std::as_bytes(std::span(bake.bytes)));
                CHECK_FALSE(ReadAudioAcousticProbe(bake.bytes, bake.identity, regions.front().id));
            }
        }
    }  // namespace
}  // namespace Horo::Audio
