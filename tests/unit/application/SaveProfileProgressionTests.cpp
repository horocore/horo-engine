#include "../runtime/save/SaveCatalogTestUtils.h"
#include "Horo/Application/SaveProfileProgression.h"

#include <catch2/catch_test_macros.hpp>

namespace Horo::Application {
    namespace {
        using namespace Runtime;
        using namespace Runtime::Test;
        using Kind = ProfileFactKind;
        using Source = ProfileCaptureSource;
        using Policy = ProfileCommitPolicy;
        using Outcome = SaveOperationCommitOutcome;

        struct Owner final : ISaveProfileOwner {
            SaveNamespaceId scope{Id<ProductStorageId>(1), Id<EnvironmentStorageId>(2),
                                  UserProfileOwner{Id<LocalUserStorageId>(3), Id<GameProfileId>(4)}};
            mutable SaveNamespaceBindingSnapshot live{scope, SaveNamespaceBindingState::Available, 1};
            SaveProfileDocument saved{scope};
            SaveProfileRequest request{{scope, 1}, 0, Policy::Independent};
            SaveProfileStage pending{{scope, 1}, 7, SaveOperationKind::Save, Id<SaveGameSlotId>(5), Id<SlotGenerationId>(6)};
            Source source = Source::GameSession;
            std::vector<SaveProfileFact> patch{{Id<SaveRecordId>(1), Kind::Unlock, 1}, {Id<SaveRecordId>(3), Kind::PersonalBest, 40}};
            std::optional<SaveRecordId> settings;
            bool replaceRequest{}, throwAfterPublication{}, atomic{}, switchOnRead{}, switchOnCapture{}, switchOnPublish{};
            Outcome result = Outcome::Committed;
            int publishes{};
            std::optional<SlotGenerationId> selected;

            SaveNamespaceBindingSnapshot Binding() const noexcept override {
                return live;
            }

            Result<SaveProfileDocument> Read(const SaveNamespaceAccessRequest &) override {
                if (replaceRequest) {
                    request.stage = pending;
                    request.policy = Policy::WithStagedSave;
                }
                if (switchOnRead)
                    ++live.revision;
                return Result<SaveProfileDocument>::Success(saved);
            }

            SaveProfileCapture Capture() const noexcept override {
                if (switchOnCapture)
                    ++live.revision;
                return {{scope, 1}, source, settings, patch};
            }

            bool SupportsAtomicProfileAndSlot() const noexcept override {
                return atomic;
            }

            Result<Outcome> Publish(const SaveNamespaceAccessRequest &binding, std::uint64_t revision, const SaveProfileDocument &candidate,
                                    const std::optional<SaveProfileStage> &stage) override {
                ++publishes;
                if (switchOnPublish)
                    ++live.revision;
                if (ValidateSaveNamespaceAccess(binding, live).HasError() || revision != saved.revision ||
                    (stage && (!atomic || stage->operation != pending.operation || stage->slot != pending.slot ||
                               stage->generation != pending.generation)))
                    return Result<Outcome>::Failure(MakeError(SaveErrors::GenerationStale));
                if (result == Outcome::Committed) {
                    saved = candidate;
                    if (stage)
                        selected = stage->generation;
                }
                if (throwAfterPublication)
                    throw std::bad_alloc{};
                return Result<Outcome>::Success(result);
            }

            auto Commit() {
                return CommitSaveProfile(*this, request);
            }
        };

        TEST_CASE("Profile progression cannot be rewound by an older world or a stale live result", "[save][profile]") {
            Owner owner;
            owner.settings = Id<SaveRecordId>(7);
            REQUIRE(owner.Commit().Value() == Outcome::Committed);
            auto prior = owner.saved;
            CHECK(owner.Commit().HasError());
            owner.request.expectedRevision = 1;
            owner.settings.reset();
            owner.patch[0].value = 0;
            owner.patch[1].value = 3;
            owner.source = Source::WorldRestore;
            CHECK(owner.Commit().HasError());
            CHECK(owner.saved == prior);
            owner.source = Source::GameSession;
            owner.patch.insert(owner.patch.begin() + 1, {Id<SaveRecordId>(2), Kind::PersonalBest, 20});
            REQUIRE(owner.Commit().Value() == Outcome::Committed);
            auto loaded = ReadSaveProfile(owner, owner.request.binding).Value();
            REQUIRE(loaded.facts.size() == 3);
            CHECK(loaded.facts[0] == prior.facts[0]);
            CHECK(loaded.facts[1] == owner.patch[1]);
            CHECK(loaded.facts[2] == prior.facts[1]);
            CHECK(loaded.settings == prior.settings);
            CHECK_FALSE(owner.selected);
        }

        TEST_CASE("A stale profile binding is rejected at every handoff", "[save][profile]") {
            Owner owner;
            SECTION("user") {
                std::get<UserProfileOwner>(owner.live.active->owner).user = Id<LocalUserStorageId>(8);
            }
            SECTION("profile") {
                std::get<UserProfileOwner>(owner.saved.scope.owner).profile = Id<GameProfileId>(8);
            }
            SECTION("server") {
                owner.request.binding.expected = CatalogNamespace();
                owner.live.active = CatalogNamespace();
                owner.saved.scope = CatalogNamespace();
            }
            SECTION("read") {
                owner.switchOnRead = true;
                CHECK(ReadSaveProfile(owner, owner.request.binding).HasError());
            }
            SECTION("capture") {
                owner.switchOnCapture = true;
            }
            SECTION("publication") {
                owner.switchOnPublish = true;
            }
            CHECK(owner.Commit().HasError());
            CHECK(owner.saved.revision == 0);
            CHECK_FALSE(owner.selected);
        }

        TEST_CASE("Platform mirrors and local gameplay facts cannot change authority", "[save][profile]") {
            Owner owner;
            owner.patch = {{Id<SaveRecordId>(2), Kind::CachedAchievement, 1}, {Id<SaveRecordId>(4), Kind::CachedStatistic, 42}};
            CHECK(owner.Commit().HasError());
            owner.source = Source::PlatformRefresh;
            REQUIRE(owner.Commit().Value() == Outcome::Committed);
            owner.request.expectedRevision = 1;
            owner.patch[1].value = 5;
            REQUIRE(owner.Commit().Value() == Outcome::Committed);
            CHECK(owner.saved.facts[1].value == 5);
            owner.request.expectedRevision = 2;
            owner.patch[0].kind = Kind::Unlock;
            CHECK(owner.Commit().HasError());
            owner.source = Source::GameSession;
            owner.patch.pop_back();
            CHECK(owner.Commit().HasError());
            CHECK(owner.saved.facts[0].kind == Kind::CachedAchievement);
            CHECK(owner.publishes == 2);
        }

        TEST_CASE("A coupled profile requires atomic publication of the exact staged save", "[save][profile]") {
            Owner owner;
            owner.request.policy = Policy::WithStagedSave;
            owner.request.stage = owner.pending;
            CHECK(owner.Commit().HasError());
            CHECK(owner.publishes == 0);
            owner.atomic = true;
            SECTION("load") {
                owner.request.stage->kind = SaveOperationKind::Load;
            }
            SECTION("other binding") {
                ++owner.request.stage->binding.expectedRevision;
            }
            SECTION("replaced generation") {
                owner.pending.generation = Id<SlotGenerationId>(8);
            }
            SECTION("no stage") {
                owner.request.stage.reset();
            }
            SECTION("independent") {
                owner.request.policy = Policy::Independent;
            }
            SECTION("missing policy") {
                owner.request.policy = Policy::Unspecified;
            }
            SECTION("unknown result") {
                owner.result = Outcome::Unknown;
                CHECK(owner.Commit().Value() == Outcome::Unknown);
                CHECK(owner.publishes == 1);
                return;
            }
            SECTION("atomic success") {
                REQUIRE(owner.Commit().Value() == Outcome::Committed);
                CHECK(owner.selected == owner.pending.generation);
                CHECK(owner.saved.revision == 1);
                return;
            }
            CHECK(owner.Commit().HasError());
            CHECK_FALSE(owner.selected);
            CHECK(owner.saved.revision == 0);
        }

        TEST_CASE("An independent profile admission cannot be redirected by a host callback", "[save][profile]") {
            Owner owner;
            owner.atomic = true;
            owner.replaceRequest = true;
            REQUIRE(owner.Commit().Value() == Outcome::Committed);
            CHECK_FALSE(owner.selected);
        }

        TEST_CASE("An ambiguous profile publication requires a reread instead of an automatic retry", "[save][profile]") {
            Owner owner;
            owner.throwAfterPublication = true;
            CHECK(owner.Commit().Value() == Outcome::Unknown);
            CHECK(owner.publishes == 1);
            CHECK(ReadSaveProfile(owner, owner.request.binding).Value().revision == 1);
            CHECK(owner.Commit().HasError());
            CHECK(owner.publishes == 1);
        }

        TEST_CASE("Malformed and oversized profile patches leave the old document intact", "[save][profile]") {
            Owner owner;
            SECTION("duplicate") {
                owner.patch[1].key = owner.patch[0].key;
            }
            SECTION("unknown") {
                owner.patch[1].kind = static_cast<Kind>(255);
            }
            SECTION("malformed flag") {
                owner.patch[0].value = 2;
            }
            SECTION("oversized") {
                owner.patch.resize(4097);
            }
            SECTION("invalid settings") {
                owner.settings = SaveRecordId{};
            }
            SECTION("invalid prior") {
                owner.saved.facts = owner.patch;
            }
            SECTION("overflow") {
                owner.request.expectedRevision = owner.saved.revision = UINT64_MAX;
            }
            const auto prior = owner.saved;
            CHECK(owner.Commit().HasError());
            CHECK(owner.saved == prior);
            CHECK(owner.publishes == 0);
        }
    }  // namespace
}  // namespace Horo::Application
