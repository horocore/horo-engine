#include "Horo/Physics/CharacterState.h"

#include <catch2/catch_test_macros.hpp>
#include <limits>

namespace Horo::Character {
    namespace {
        using Codec = CharacterStateCodecV1;
        constexpr std::array Bindings{CharacterStateBinding{4, 1, 7, 8}, CharacterStateBinding{4, 2, 7, 8}};

        CanonicalCharacterStateV1 Population() {
            CanonicalCharacterStateV1 state;
            state.header = {.committedTick = 42,
                            .sceneRevision = 3,
                            .structuralRevision = 7,
                            .worldIdentity = 38,
                            .originRevision = 10,
                            .origin = Math::WorldCoordinate64::FromMillimeters(-9000000000000, 0, 0),
                            .collisionSchema = 8,
                            .profileRevision = 15,
                            .physicsCheckpoint = {{1}},
                            .determinismFingerprint = {{2}}};
            for (auto binding : Bindings)
                state.controllers.push_back({.binding = binding,
                                             .sourceTick = 41,
                                             .revision = 22,
                                             .movementRevision = 20,
                                             .sequence = 50,
                                             .movementSequence = 51,
                                             .teleportTick = 9,
                                             .rootMotion = {39, 44},
                                             .position = Math::Vec3{-0.50003F, 0.091F, 0.005F}});
            state.controllers.front().gravityVelocity.y = -4.25F;
            auto &rider = state.controllers.back();
            rider.stance = CharacterStance::Crouched;
            rider.collisions = CharacterCollisionFlags::Ground;
            auto &ground = rider.ground.emplace();
            ground.binding = {9, 20, 7, Physics::SurfaceMaterialId::FromBytes({22})};
            ground.platform.emplace().sampledPose.translation.x = 2.5F;
            return state;
        }

        TEST_CASE("Character continuation normalizes equivalent rotations and preserves ordered support and command state",
                  "[character][state]") {
            const auto state = Population();
            const auto bytes = Codec::Encode(state);
            REQUIRE(bytes.HasValue());
            const auto restored = Codec::Decode(bytes.Value(), state.header, Bindings);
            REQUIRE(restored.HasValue());
            CHECK(restored.Value() == state);
            CHECK(Codec::Encode(restored.Value()).Value() == bytes.Value());
            auto equivalent = state;
            equivalent.controllers.front().heading.w = -1;
            equivalent.controllers.back().velocity.x = -0.F;
            CHECK(Codec::Encode(equivalent).Value() == bytes.Value());
            equivalent.controllers.back().ground->platform.reset();
            const auto stationary = Codec::Encode(equivalent);
            REQUIRE(stationary.HasValue());
            CHECK(Codec::Decode(stationary.Value(), state.header, Bindings).HasValue());
        }

        TEST_CASE("Scene motion and producer watermarks survive custom stance changes and teleport", "[character][state]") {
            auto state = Population();
            auto &row = state.controllers.front();
            row.stance = CharacterStance::Custom;
            row.customRadius = 0.25F;
            row.customHalfHeight = 0.45F;
            row.sequence = 0;
            const auto encoded = Codec::Encode(state);
            REQUIRE(encoded.HasValue());
            const auto restored = Codec::Decode(encoded.Value(), state.header, Bindings);
            REQUIRE(restored.HasValue());
            CHECK(restored.Value() == state);
            row.movementSequence = 0;
            row.teleportTick = row.sourceTick;
            CHECK(Codec::Encode(state).HasError());
            row.gravityVelocity = {};
            row.revalidateGround = true;
            const auto after = Codec::Encode(state);
            REQUIRE(after.HasValue());
            CHECK(Codec::Decode(after.Value(), state.header, Bindings).Value() == state);
        }

        TEST_CASE("Character checkpoint rejects truncated and altered header, table and controller bytes", "[character][state]") {
            const auto state = Population();
            auto encoded = Codec::Encode(state);
            REQUIRE(encoded.HasValue());
            auto bytes = std::move(encoded).Value();
            for (std::size_t n = 0; n < bytes.size(); ++n) {
                CAPTURE(n);
                REQUIRE(Codec::Decode(std::span{bytes}.first(n), state.header, Bindings).HasError());
                bytes[n] ^= std::byte{1};
                REQUIRE(Codec::Decode(bytes, state.header, Bindings).HasError());
                bytes[n] ^= std::byte{1};
            }
            bytes.push_back(std::byte{});
            CHECK(Codec::Decode(bytes, state.header, Bindings).HasError());
            bytes.pop_back();
            bytes[4] = std::byte{2};
            const auto bad = Codec::Decode(bytes, state.header, Bindings);
            REQUIRE(bad.HasError());
            CHECK(bad.ErrorValue().code.Value() == CharacterErrors::OperationUnsupported.code.Value());
        }

        TEST_CASE("Character continuation requires the complete paired world and exact destination roster", "[character][state]") {
            auto state = Population();
            const auto encoded = Codec::Encode(state);
            REQUIRE(encoded.HasValue());
            auto roster = Bindings;
            const auto &bytes = encoded.Value();
            CHECK(Codec::Decode(bytes, state.header, std::span{roster}.first(1)).HasError());
            CHECK(Codec::Decode(bytes, state.header, roster, {2, bytes.size()}).HasValue());
            CHECK(Codec::Decode(bytes, state.header, roster, {2, bytes.size() - 1}).HasError());
            CHECK(Codec::Encode(state, {1, bytes.size()}).HasError());
            CHECK(Codec::Encode(state, {2, bytes.size() - 1}).HasError());
            SECTION("replaced platform world") {
                state.header.physicsCheckpoint.bytes[1]++;
            }
            SECTION("different scheduler tick") {
                ++state.header.committedTick;
            }
            SECTION("reloaded component") {
                ++roster.back().descriptorRevision;
            }
            SECTION("different solver build") {
                state.header.determinismFingerprint.bytes[2]++;
            }
            CHECK(Codec::Decode(bytes, state.header, roster).HasError());
        }

        TEST_CASE("Character controller validation rejects a malformed final row before encoding", "[character][state]") {
            auto state = Population();
            auto &row = state.controllers.back();
            SECTION("duplicate identity") {
                row.binding = Bindings.front();
            }
            SECTION("reversed order") {
                row.binding.object = 1;
            }
            SECTION("future tick") {
                row.sourceTick = state.header.committedTick + 1;
            }
            SECTION("half root motion watermark") {
                row.rootMotion.attempt = 0;
            }
            SECTION("invalid up") {
                row.up = {};
            }
            SECTION("nonfinite velocity") {
                row.velocity.x = std::numeric_limits<float>::infinity();
            }
            SECTION("invalid stance") {
                row.stance = static_cast<CharacterStance>(99);
            }
            SECTION("missing moving body") {
                row.ground->binding.body = 0;
            }
            SECTION("zero rotation") {
                row.ground->platform->localRoot.rotation.w = 0;
            }
            SECTION("missing shape") {
                row.ground->binding.shape = 0;
            }
            CHECK(Codec::Encode(state).HasError());
        }
    }  // namespace
}  // namespace Horo::Character
