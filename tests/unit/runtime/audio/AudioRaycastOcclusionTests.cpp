#include "AllocationProbe.h"
#include "Horo/Audio/AudioRaycastOcclusion.h"

#include <algorithm>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <limits>

namespace Horo::Audio {
    namespace {
        using Status = AudioAcousticStatus;
        const auto owner = AudioRuntimeId::Create(8).Value();
        const auto provider = AudioAcousticProviderId::Create(41).Value();
        const AudioAcousticMaterialReference material{Assets::AssetId::FromBytes({1}), 4};

        /** @brief Headless first-hit test adapter. A plane at x=2 separates the listener from obstructed sources. */
        struct Wall final : IAudioOcclusionQueryPhase {
            bool open{true};
            bool missing{};
            bool stale{};
            std::uint64_t update{1};
            std::array<std::uint32_t, MaximumAudioAcousticSources> slots{};
            std::size_t count{};
            std::size_t calls{};

            bool IsCurrent(const AudioAcousticProviderId id, const std::uint64_t generation,
                           const std::uint64_t tick) const noexcept override {
                return open && id == provider && generation == 1 && update == tick;
            }

            void Trace(const std::span<const AudioAcousticQuery> queries, const std::span<AudioRaycastHit> hits) noexcept override {
                ++calls;
                count = queries.size();
                for (std::size_t i = 0; i < count; ++i) {
                    const auto &query = queries[i];
                    slots[i] = query.input.source.slot;
                    if (missing)
                        continue;
                    hits[i].query = query.id;
                    if (stale)
                        ++hits[i].query.sequence;
                    const float listener = query.input.listenerPosition.x;
                    const float source = query.input.sourcePosition.x;
                    if (std::min(listener, source) < 2 && std::max(listener, source) > 2) {
                        hits[i].state = AudioRaycastState::Blocked;
                        hits[i].material = material;
                    } else {
                        hits[i].state = AudioRaycastState::Clear;
                    }
                }
            }
        };

        struct Room {
            AudioRaycastOcclusion control{owner, 0.2F};
            AudioAcousticProviderCapabilities capabilities{1, provider, 1, {true}, 3, 1, 8};
            AudioAcousticListenerHandle listener{owner, 2, 1};
            AudioAcousticBudget budget{2, 1, 3, 2};
            AudioAcousticReport report;
            Wall wall;

            Room() {
                REQUIRE(control.ConfigureProvider(capabilities) == Status::Ok);
                for (std::uint32_t slot = 1; slot <= 3; ++slot)
                    REQUIRE(control.BindSource({owner, slot, 1}) == Status::Ok);
            }

            AudioAcousticCandidate Source(const std::uint32_t slot, const float x, const AudioPriority priority = 1) const {
                return {{{owner, slot, 1}, listener, {x, 0, 0}, {}, AudioAcousticFeature::Occlusion, 0, 2}, priority};
            }

            void Tick(const std::uint64_t update, const std::span<AudioAcousticCandidate> candidates = {}) {
                wall.update = update;
                for (auto &candidate : candidates)
                    candidate.input.controlUpdate = update;
                const auto before = Tests::AllocationProbe::Count();
                const auto status = control.Advance({update, 10 * update, listener, budget, {}, candidates}, report);
                const auto after = Tests::AllocationProbe::Count();
                REQUIRE(status == Status::Ok);
                REQUIRE(after == before);
            }

            AudioOcclusionValue Read(const std::uint32_t slot = 1) const {
                const auto value = control.Current({owner, slot, 1}, listener);
                REQUIRE(value.has_value());
                return *value;
            }
        };

        TEST_CASE("An occlusion provider cannot replace the active query batch from either adapter callback",
                  "[audio][acoustic][raycast]") {
            struct ReentrantPhase final : IAudioOcclusionQueryPhase {
                Room &room;
                mutable Status reconfigure{};
                Status nested{};
                Status retire{};

                explicit ReentrantPhase(Room &scene) : room(scene) {}

                bool IsCurrent(AudioAcousticProviderId, std::uint64_t, std::uint64_t) const noexcept override {
                    auto replacement = room.capabilities;
                    ++replacement.generation;
                    reconfigure = room.control.ConfigureProvider(replacement);
                    return true;
                }

                void Trace(std::span<const AudioAcousticQuery> queries, std::span<AudioRaycastHit> hits) noexcept override {
                    nested = room.control.QueryPhysics(room.wall);
                    retire = room.control.RetireSource({owner, 1, 1});
                    room.wall.Trace(queries, hits);
                }
            };

            Room room;
            ReentrantPhase phase(room);
            std::array candidates{room.Source(1, 3)};
            room.Tick(1, candidates);
            REQUIRE(room.control.QueryPhysics(phase) == Status::Ok);
            CHECK(phase.reconfigure == Status::ModeMismatch);
            CHECK(phase.nested == Status::ModeMismatch);
            CHECK(phase.retire == Status::ModeMismatch);
            CHECK(room.wall.calls == 1);
            room.Tick(2);
            CHECK(room.Read().hit.material == material);
            CHECK(room.control.RetireSource({owner, 1, 1}) == Status::Ok);
            CHECK_FALSE(room.control.Current({owner, 1, 1}, room.listener));
        }

        TEST_CASE("Occlusion traces only the admitted priority batch at the explicit control-thread physics phase",
                  "[audio][acoustic][raycast]") {
            Room room;
            std::array candidates{room.Source(1, 4), room.Source(2, 1, 2), room.Source(3, 3, 3)};
            room.Tick(1, candidates);
            CHECK(room.report.budgetDrops == 1);
            CHECK(room.report.queries[0].status == Status::BudgetExceeded);
            CHECK(room.wall.calls == 0);
            room.wall.open = false;
            CHECK(room.control.QueryPhysics(room.wall) == Status::ProviderUnavailable);
            room.wall.open = true;
            Status wrongThread{};
            std::thread render([&] {
                wrongThread = room.control.QueryPhysics(room.wall);
            });
            render.join();
            CHECK(wrongThread == Status::ModeMismatch);
            CHECK(room.wall.calls == 0);
            REQUIRE(room.control.QueryPhysics(room.wall) == Status::Ok);
            CHECK(room.control.QueryPhysics(room.wall) == Status::QueryStale);
            CHECK(room.wall.calls == 1);
            REQUIRE(room.wall.count == 2);
            CHECK(room.wall.slots[0] == 3);
            CHECK(room.wall.slots[1] == 2);
            CHECK_FALSE(room.control.Current({owner, 3, 1}, room.listener));
            room.Tick(2);
            CHECK(room.Read(3).gain == Catch::Approx(0.6F));
            CHECK(room.Read(3).hit.material == material);
            CHECK(room.Read(2).gain == 1);
            CHECK_FALSE(room.Read(2).hit.material);
            CHECK_FALSE(room.control.Current({owner, 1, 1}, room.listener));
            room.Tick(3);
            CHECK(room.Read(3).gain == 0.2F);
        }

        TEST_CASE("Missing or stale raycast results release capacity and ramp the last gain to neutral once",
                  "[audio][acoustic][raycast]") {
            Room room;
            std::array candidates{room.Source(1, 3)};
            for (std::uint64_t update = 1; update <= 2; ++update) {
                room.Tick(update, candidates);
                REQUIRE(room.control.QueryPhysics(room.wall) == Status::Ok);
            }
            room.Tick(3, candidates);
            CHECK(room.Read().gain == 0.2F);
            SECTION("Unanswered") {
                room.wall.missing = true;
                REQUIRE(room.control.QueryPhysics(room.wall) == Status::Ok);
            }
            SECTION("Incorrect echo") {
                room.wall.stale = true;
                REQUIRE(room.control.QueryPhysics(room.wall) == Status::Ok);
            }
            SECTION("Skipped query phase") {}
            room.Tick(4, candidates);
            CHECK(room.report.activeQueries == 1);
            REQUIRE(room.report.timedOutCount == 1);
            CHECK(room.report.deadlineAgeMilliseconds == 10);
            REQUIRE(room.report.fallbackCount == 1);
            CHECK(room.report.fallbacks[0].reason == Status::TimedOut);
            CHECK(room.Read().gain == Catch::Approx(0.6F));
            CHECK_FALSE(room.Read().hit.material);
            room.Tick(5);
            CHECK(room.report.fallbackCount == 0);
            CHECK(room.Read().gain == 1);
        }

        TEST_CASE("Occlusion holds through the configured value age and retargets from current gain", "[audio][acoustic][raycast]") {
            Room room;
            std::array candidates{room.Source(1, 3)};
            room.Tick(1, candidates);
            REQUIRE(room.control.QueryPhysics(room.wall) == Status::Ok);
            room.Tick(2);
            CHECK(room.Read().gain == Catch::Approx(0.6F));
            room.Tick(3);
            room.Tick(4);
            CHECK(room.Read().gain == 0.2F);
            room.Tick(5, candidates);
            REQUIRE(room.report.fallbackCount == 1);
            CHECK(room.report.fallbacks[0].reason == Status::ValueExpired);
            CHECK(room.Read().gain == Catch::Approx(0.6F));
            REQUIRE(room.control.QueryPhysics(room.wall) == Status::Ok);
            room.Tick(6);
            CHECK(room.Read().gain == Catch::Approx(0.4F));
            CHECK(room.Read().remainingUpdates == 1);
        }

        TEST_CASE("Skipped updates and repeated clear targets respect the shorter neutral recovery bound", "[audio][acoustic][raycast]") {
            Room room;
            std::array candidates{room.Source(1, 3)};
            room.Tick(1, candidates);
            REQUIRE(room.control.QueryPhysics(room.wall) == Status::Ok);
            candidates[0].input.smoothingUpdates = 8;
            candidates[0].input.sourcePosition.x = 1;
            room.Tick(2, candidates);
            REQUIRE(room.control.QueryPhysics(room.wall) == Status::Ok);
            CHECK(room.Read().gain == Catch::Approx(0.6F));
            SECTION("An expired blocked ramp does not deepen before release") {
                room.Tick(6);
                CHECK(room.report.deadlineMisses == 1);
                CHECK(room.Read().gain == 1);
            }
            SECTION("A miss shortens the existing clear ramp") {
                room.Tick(3, candidates);
                CHECK(room.Read().remainingUpdates == 7);
                CHECK(room.Read().gain == Catch::Approx(0.65F));
                room.Tick(4);
                CHECK(room.Read().remainingUpdates == 1);
                CHECK(room.Read().gain == Catch::Approx(0.825F));
                room.Tick(5);
                CHECK(room.Read().gain == 1);
            }
        }

        TEST_CASE("Local clear paths need no query phase after the final nonzero segment retires", "[audio][acoustic][raycast]") {
            Room room;
            std::array candidates{room.Source(1, 0), room.Source(2, 4)};
            room.Tick(1, candidates);
            REQUIRE(room.control.RetireSource({owner, 2, 1}) == Status::Ok);
            room.wall.open = false;
            CHECK(room.control.QueryPhysics(room.wall) == Status::Ok);
            CHECK(room.control.QueryPhysics(room.wall) == Status::QueryStale);
            CHECK(room.wall.calls == 0);
            room.Tick(2);
            CHECK(room.Read().gain == 1);
            CHECK(room.report.deadlineMisses == 0);
        }

        TEST_CASE("Coincident endpoints, retired sources and replaced listeners cannot leak occlusion across generations",
                  "[audio][acoustic][raycast]") {
            Room room;
            std::array candidates{room.Source(1, 0), room.Source(2, 4)};
            room.Tick(1, candidates);
            REQUIRE(room.control.RetireSource({owner, 2, 1}) == Status::Ok);
            REQUIRE(room.control.BindSource({owner, 2, 2}) == Status::Ok);
            REQUIRE(room.control.QueryPhysics(room.wall) == Status::Ok);
            CHECK(room.wall.calls == 0);
            candidates[1].input.source.generation = 2;
            candidates[1].input.smoothingUpdates = 0;
            room.Tick(2, candidates);
            CHECK(room.Read().gain == 1);
            REQUIRE(room.control.QueryPhysics(room.wall) == Status::Ok);
            REQUIRE(room.wall.count == 1);
            CHECK(room.wall.slots[0] == 2);
            room.Tick(3, candidates);
            REQUIRE(room.control.Current({owner, 2, 2}, room.listener).has_value());
            CHECK(room.control.Current({owner, 2, 2}, room.listener)->gain == 0.2F);
            REQUIRE(room.control.QueryPhysics(room.wall) == Status::Ok);
            ++room.listener.generation;
            room.Tick(4);
            CHECK_FALSE(room.control.Current({owner, 2, 2}, room.listener));
            CHECK(room.report.deadlineMisses == 0);
        }

        TEST_CASE("Occlusion overlay ages a copied segment until neutral recovery", "[audio][acoustic][raycast]") {
            Room room;
            std::array candidates{room.Source(1, 3)};
            room.Tick(1, candidates);
            REQUIRE(room.control.QueryPhysics(room.wall) == Status::Ok);
            candidates[0].input.sourcePosition.x = 0;
            room.Tick(2);
            const auto value = room.Read();
            CHECK(value.ray.id == value.hit.query);
            CHECK(value.ray.input.sourcePosition.x == 3);
            CHECK(value.ageUpdates == 1);
            CHECK(value.reason == Status::Ok);
            room.Tick(4);
            CHECK(room.Read().ageUpdates == 3);
            room.Tick(5);
            CHECK_FALSE(room.Read().ray.id.IsValid());
            CHECK(room.Read().ageUpdates == 0);
            CHECK(room.Read().reason == Status::ValueExpired);
        }

        TEST_CASE("Raycast rejections preserve prior evidence and provider replacement invalidates pending queries",
                  "[audio][acoustic][raycast]") {
            Room room;
            std::array candidates{room.Source(1, 3)};
            room.Tick(1, candidates);
            REQUIRE(room.control.QueryPhysics(room.wall) == Status::Ok);
            candidates[0].input.feature = AudioAcousticFeature::Obstruction;
            CHECK(room.control.Advance({2, 20, room.listener, room.budget, {}, candidates}, room.report) == Status::Unsupported);
            CHECK(room.report.activeQueries == 1);
            candidates[0].input.feature = AudioAcousticFeature::Occlusion;
            room.Tick(2, candidates);
            CHECK(room.Read().hit.material == material);
            ++room.capabilities.generation;
            REQUIRE(room.control.ConfigureProvider(room.capabilities) == Status::Ok);
            CHECK(room.control.QueryPhysics(room.wall) == Status::QueryStale);
            CHECK_FALSE(room.Read().hit.material);
            CHECK_FALSE(room.Read().ray.id.IsValid());
            CHECK(room.Read().reason == Status::ProviderStale);
            room.Tick(3);
            REQUIRE(room.report.fallbackCount == 1);
            CHECK(room.report.fallbacks[0].reason == Status::ProviderStale);
            AudioRaycastOcclusion invalid(owner, std::numeric_limits<float>::quiet_NaN());
            CHECK(invalid.ConfigureProvider(room.capabilities) == Status::InvalidCapabilities);
        }
    }  // namespace
}  // namespace Horo::Audio
