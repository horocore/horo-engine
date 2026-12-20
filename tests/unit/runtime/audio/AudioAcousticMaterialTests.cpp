#include "AllocationProbe.h"
#include "Horo/Audio/AudioAcousticMaterial.h"
#include "Horo/Audio/AudioErrors.h"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <limits>

namespace Horo::Audio {
    namespace {
        constexpr auto Wall = Assets::AssetId::FromBytes({2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17});
        constexpr auto Door = Assets::AssetId::FromBytes({1});
        constexpr AudioAcousticProperties WallProperties{{{0, 0}, {1250, 5000}, {5000, 5000}, {1, 9999}, {10000, 0}, {0, 10000}}};

        CookedAudioAcousticMaterial CookWall() {
            const auto payload = CookAudioAcousticMaterial(Wall, WallProperties);
            REQUIRE(payload.HasValue());
            return payload.Value();
        }
    }  // namespace

    TEST_CASE("Acoustic material v1 cook preserves the world UUID and octave energies exactly", "[audio][acoustics][material]") {
        const auto cooked = CookWall();
        constexpr CookedAudioAcousticMaterial expected{'A',  'C',  'M', 1,  2,    3,    4,    5,    6, 7,    8, 9,    10,   11,   12,
                                                       13,   14,   15,  16, 17,   0,    0,    0,    0, 0xe2, 4, 0x88, 0x13, 0x88, 0x13,
                                                       0x88, 0x13, 1,   0,  0x0f, 0x27, 0x10, 0x27, 0, 0,    0, 0,    0x10, 0x27};
        REQUIRE(cooked == expected);
        REQUIRE(CookAudioAcousticMaterial({}, WallProperties).HasError());
        for (auto band = std::size_t{}; band < AudioAcousticBandHz.size(); ++band) {
            auto invalid = WallProperties;
            invalid[band] = {5000, 5001};
            REQUIRE(CookAudioAcousticMaterial(Wall, invalid).HasError());
            invalid[band] = {std::numeric_limits<std::uint16_t>::max(), 1};
            REQUIRE(CookAudioAcousticMaterial(Wall, invalid).HasError());
            invalid[band] = {0, 10001};
            REQUIRE(CookAudioAcousticMaterial(Wall, invalid).HasError());
        }
    }

    TEST_CASE("Off-thread providers resolve copied bands and distinguish missing from stale material", "[audio][acoustics][material]") {
        using enum AudioAcousticMaterialStatus;
        auto wall = CookWall();
        const auto door = CookAudioAcousticMaterial(Door, {});
        REQUIRE(door.HasValue());
        const AudioAcousticMaterialReference wallId{Wall, 7}, doorId{Door, 12};
        const std::array bindings{AudioAcousticMaterialBinding{wallId, wall}, AudioAcousticMaterialBinding{doorId, door.Value()}};
        const auto prepared = AudioAcousticMaterialTable::Prepare(bindings, bindings.size());
        REQUIRE(prepared.HasValue());
        wall.fill(0);
        const auto &table = prepared.Value();
        const auto allocations = Tests::AllocationProbe::Count();
        const auto frees = Tests::AllocationProbe::FreeCount();
        const auto hit = table.Lookup(wallId);
        const auto other = table.Lookup(doorId);
        const auto missing = table.Lookup(AudioAcousticMaterialReference{Assets::AssetId::FromBytes({3}), 1});
        const auto unassigned = table.Lookup(std::nullopt);
        const auto invalid = table.Lookup(AudioAcousticMaterialReference{Wall, 0});
        const auto stale = table.Lookup(AudioAcousticMaterialReference{Wall, 6});
        const auto allocated = Tests::AllocationProbe::Count() - allocations;
        const auto freed = Tests::AllocationProbe::FreeCount() - frees;
        REQUIRE(allocated == 0);
        REQUIRE(freed == 0);
        REQUIRE(hit.status == Contributed);
        REQUIRE(hit.properties == WallProperties);
        REQUIRE(other.status == Contributed);
        REQUIRE(other.properties == AudioAcousticProperties{});
        REQUIRE(missing.status == Defaulted);
        REQUIRE(unassigned.status == Defaulted);
        REQUIRE(unassigned.properties == missing.properties);
        REQUIRE(missing.properties);
        for (const auto band : *missing.properties) {
            REQUIRE(band.absorption == 0);
            REQUIRE(band.transmission == AudioAcousticUnity);
        }
        REQUIRE(invalid.status == InvalidReference);
        REQUIRE_FALSE(invalid.properties);
        REQUIRE(stale.status == StaleGeneration);
        REQUIRE_FALSE(stale.properties);
        REQUIRE(table.Lookup(AudioAcousticMaterialReference{Wall, 8}).status == StaleGeneration);
        REQUIRE(table.Lookup(AudioAcousticMaterialReference{{}, 1}).status == InvalidReference);
        const auto empty = AudioAcousticMaterialTable::Prepare({}, 0);
        REQUIRE(empty.HasValue());
        REQUIRE(empty.Value().Lookup(wallId).status == Defaulted);
    }

    TEST_CASE("A material replacement keeps the old provider snapshot independent", "[audio][acoustics][material]") {
        using enum AudioAcousticMaterialStatus;
        const auto wall = CookWall();
        const auto replacement = CookAudioAcousticMaterial(Wall, {}).Value();
        const AudioAcousticMaterialReference oldId{Wall, 7}, newId{Wall, 8};
        const std::array original{AudioAcousticMaterialBinding{oldId, wall}};
        const std::array revised{AudioAcousticMaterialBinding{newId, replacement}};
        const auto oldTable = AudioAcousticMaterialTable::Prepare(original, 1).Value();
        const auto newTable = AudioAcousticMaterialTable::Prepare(revised, 1).Value();

        CHECK(oldTable.Lookup(oldId).properties == WallProperties);
        CHECK(oldTable.Lookup(newId).status == StaleGeneration);
        CHECK(newTable.Lookup(oldId).status == StaleGeneration);
        const auto current = newTable.Lookup(newId);
        CHECK(current.status == Contributed);
        CHECK(current.properties == AudioAcousticProperties{});
    }

    TEST_CASE("Acoustic snapshot admission rejects malformed or conflicting bindings as a unit", "[audio][acoustics][material]") {
        auto wall = CookWall();
        const auto door = CookAudioAcousticMaterial(Door, {});
        REQUIRE(door.HasValue());
        std::array bindings{AudioAcousticMaterialBinding{{Door, 1}, door.Value()}, AudioAcousticMaterialBinding{{Wall, 1}, wall}};
        const auto limited = AudioAcousticMaterialTable::Prepare(bindings, 1);
        REQUIRE(limited.HasError());
        REQUIRE(limited.ErrorValue().code.Value() == AudioErrors::MemoryBudgetExceeded.code.Value());
        REQUIRE(limited.ErrorValue().diagnostics.size() == 1);
        CHECK(limited.ErrorValue().diagnostics.front().code.Value() == "audio.budget.acoustic_material_entries");
        CHECK(limited.ErrorValue().diagnostics.front().message == "Required 2, available 1.");
        auto &binding = bindings.back();
        std::array<std::uint8_t, 45> trailing{};
        SECTION("bad magic") {
            wall[0] = 0;
        }
        SECTION("unknown version") {
            ++wall[3];
        }
        SECTION("wrong persistent identity") {
            wall[19] ^= 1;
        }
        SECTION("energy above unity") {
            wall[40] = 1;
        }
        SECTION("truncated") {
            binding.payload = binding.payload.first(wall.size() - 1);
        }
        SECTION("missing required payload for a supplied binding") {
            binding.payload = {};
        }
        SECTION("trailing bytes") {
            std::ranges::copy(wall, trailing.begin());
            binding.payload = trailing;
        }
        SECTION("invalid asset") {
            binding.material.asset = {};
        }
        SECTION("invalid generation") {
            binding.material.assetGeneration = 0;
        }
        SECTION("duplicate material") {
            binding = bindings.front();
        }
        SECTION("multiple live generations") {
            binding = bindings.front();
            ++binding.material.assetGeneration;
        }
        REQUIRE(AudioAcousticMaterialTable::Prepare(bindings, bindings.size()).HasError());
    }
}  // namespace Horo::Audio
