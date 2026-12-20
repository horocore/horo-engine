#include "../world_streaming/StreamingCellCandidateTestSupport.h"
#include "Horo/Assets/AssetCook.h"
#include "Horo/Assets/AssetProvider.h"
#include "Horo/Assets/AssetRegistry.h"
#include "Horo/Foundation/JobSystem.h"
#include "Horo/Runtime/Scene/RuntimeSceneCellPayload.h"
#include "Horo/Runtime/Scene/SceneCellAttachments.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace Horo::Runtime {
    namespace {
        namespace W = WorldStreaming;
        using W::CandidateTestSupport::Cell;
        using W::TestSupport::Asset;
        using W::TestSupport::IdentityFrom;
        using W::TestSupport::World;

        struct Counts final {
            int authoritiesReleased{};
        };

        class Authority final : public SceneCellPayloadAuthority {
        public:
            Authority(SceneCellPayloadIdentity identity, W::StreamingFence fence, Counts &counts)
                : identity_(identity), fence_(fence), counts_(counts) {}

            ~Authority() override {
                ++counts_.authoritiesReleased;
            }

            Result<void> ValidatePublication(const SceneCellPayloadIdentity &identity, const W::StreamingFence &fence) const override {
                if (identity != identity_ || fence != fence_)
                    return Result<void>::Failure(MakeError(SceneCellPayloadErrors::Stale));
                return Result<void>::Success();
            }

        private:
            SceneCellPayloadIdentity identity_;
            W::StreamingFence fence_;
            Counts &counts_;
        };

        RuntimeSceneCellPayload Payload(const int cell, const std::span<const SceneAssetDependency> dependencies) {
            const auto manifest = W::CandidateTestSupport::Manifest();
            const SceneCellPayloadIdentity identity{World(), Cell(cell), {77 + static_cast<std::uint64_t>(cell)}, {1}};
            const auto object = static_cast<std::uint64_t>(10 + cell * 10);
            const std::array entities{RuntimeEntityDefinition{.object = {object + 1}, .parent = SceneObjectId{object}},
                                      RuntimeEntityDefinition{.object = {object}}};
            auto cooked =
                CookRuntimeSceneCellPayload(manifest.Descriptor(), {identity, entities, dependencies}, identity, {32, 32, 1024 * 1024});
            REQUIRE(cooked.HasValue());
            return std::move(cooked).Value();
        }

        void Activate(RuntimeSceneService &service) {
            SceneDefinitionBuilder builder{{1}, {1}};
            builder.Add({.object = {100}});
            REQUIRE(service.QueuePreparation(std::move(builder).Build().Value()).HasValue());
            REQUIRE(service.OnPhase(RuntimePhase::CommitDeferredLifecycleChanges, FrameContext{1, {}, 0, 0, {}, false, {}}).HasValue());
        }

        SceneCellAttachmentRequest Request(const RuntimeSceneService &service, const RuntimeSceneCellPayload &payload) {
            return {service.ActiveScene()->RuntimeId(),
                    {World(), IdentityFrom<W::PartitionEpoch>(1), payload.Identity().cell, IdentityFrom<W::StreamingGeneration>(1)},
                    {},
                    {4, 32, 32},
                    {},
                    {},
                    {}};
        }

        std::shared_ptr<Authority> Owner(const RuntimeSceneCellPayload &payload, const SceneCellAttachmentRequest &request,
                                         Counts &counts) {
            return std::make_shared<Authority>(payload.Identity(), request.fence, counts);
        }

        void Commit(RuntimeSceneService &service) {
            REQUIRE(service.OnPhase(RuntimePhase::CommitDeferredLifecycleChanges, FrameContext{1, {}, 0, 0, {}, false, {}}).HasValue());
        }

        struct AttachmentLifetime final {
            bool ready{true};
            unsigned publications{};
            unsigned shutdowns{};
            std::function<void()> onValidation;
        };

        /** @brief Tracks a detached CPU feature whose readiness can change before the Scene commit. */
        class FeatureCandidate final : public SceneActivationCandidate {
        public:
            explicit FeatureCandidate(AttachmentLifetime &lifetime) : lifetime_(lifetime) {}

            Result<void> ValidatePublication() const override {
                if (lifetime_.onValidation)
                    lifetime_.onValidation();
                if (!lifetime_.ready)
                    return Result<void>::Failure(MakeError(W::CellAttachmentErrors::NotReady));
                return Result<void>::Success();
            }

            void Publish() noexcept override {
                ++lifetime_.publications;
            }

            void Shutdown() noexcept override {
                ++lifetime_.shutdowns;
            }

        private:
            AttachmentLifetime &lifetime_;
        };

        struct Fixture final {
            Counts counts;
            Assets::AssetRegistry registry;
            Assets::MemoryAssetProvider provider;
            JobSystem jobs{{1, 4}};
            Assets::AssetLoadService loads{jobs, provider};
            RuntimeSceneService service{registry, loads};
            SceneAssetDependency dependency{Asset(1), Assets::AssetTypeId::Parse("core.mesh").Value()};
            std::vector<Assets::AssetRecord> records{{dependency.id, dependency.expectedType, ProjectPath::Parse("assets/mesh.bin").Value(),
                                                      ProjectPath::Parse("assets/mesh.bin.horo").Value()}};
            std::shared_ptr<Assets::AssetPayloadCache> cache;
            Assets::AssetPayloadLease pin;
            Sha256Digest digest;
            RuntimeSceneCellPayload first{Payload(0, std::span{&dependency, 1})};
            RuntimeSceneCellPayload second{Payload(1, std::span{&dependency, 1})};
            SceneCellAttachmentRequest firstRequest;
            SceneCellAttachmentRequest secondRequest;

            Fixture() {
                REQUIRE(registry.Publish(records).status == Assets::AssetRegistryBuildStatus::Complete);
                Activate(service);
                Assets::AssetCookArtifact artifact;
                artifact.id = dependency.id;
                artifact.type = dependency.expectedType;
                artifact.target = AssetCookTargetId::Parse("test-host").Value();
                artifact.payload = {1, 2, 3};
                artifact.payloadDigest = ComputeSha256(std::as_bytes(std::span{artifact.payload}));
                auto encoded = Assets::EncodeCookedArtifact(artifact).Value();
                cache = Assets::AssetPayloadCache::Create(4, 1024 * 1024).Value();
                pin = cache->Admit(std::as_bytes(std::span{encoded})).Value();
                digest = pin.Digest();
                firstRequest = Request(service, first);
                secondRequest = Request(service, second);
                firstRequest.registry = registry.Snapshot().Revision();
                secondRequest.registry = firstRequest.registry;
            }
        };
    }  // namespace

    TEST_CASE("Deferred cell feature failure retires an optional candidate once and blocks a required attachment",
              "[scene][cell_attachment][assets][degradation]") {
        using enum W::StreamingCellPayloadRequirement;
        Fixture fixture;
        const auto world = W::CandidateTestSupport::Manifest();
        const auto cell = W::CandidateTestSupport::Candidate(world);
        const auto revision = IdentityFrom<W::CellAttachmentRevision>(1);
        const auto definition = SceneDefinitionBuilder{{1}, {1}}.Build().Value();
        const SceneCellAttachmentContext context{definition.Id(), definition.Revision(), cell.Operation(), revision, 1, 1};
        const auto &row = cell.Payloads()[1];
        for (const auto policy : {Optional, Required}) {
            AttachmentLifetime lifetime;
            AttachmentLifetime sibling;
            const W::CellAttachmentReference reference{row.provider,
                                                       fixture.dependency.id,
                                                       IdentityFrom<W::CellAttachmentSubresource>(1),
                                                       revision,
                                                       row.version,
                                                       policy,
                                                       fixture.pin.Digest(),
                                                       fixture.pin.Bytes().size()};
            auto other = reference;
            other.subresource = IdentityFrom<W::CellAttachmentSubresource>(2);
            const std::array references{reference, other};
            auto manifest = W::CellAttachmentManifest::Create(cell, revision, references, {2, 2 * reference.bytes}).Value();
            const auto prepare = [&](const W::CellAttachmentReference &item, Assets::AssetPayloadLease, const RuntimeSceneDefinition &,
                                     RuntimeSceneView) {
                auto &state = item.subresource == reference.subresource ? lifetime : sibling;
                return Result<std::unique_ptr<SceneActivationCandidate>>::Success(std::make_unique<FeatureCandidate>(state));
            };
            SceneCellAttachmentProvider provider{row.provider, IdentityFrom<W::StreamingRuntimeServiceId>(1),
                                                 IdentityFrom<W::StreamingRuntimeServiceRevision>(1), row.version, prepare};
            auto participant =
                SceneCellAttachmentParticipant::Create(context, std::move(manifest), {provider}, {{reference.asset, fixture.pin}}).Value();
            auto candidate = participant->Prepare(definition, *fixture.service.ActiveScene()).Value();
            lifetime.ready = false;
            const auto checked = candidate->ValidatePublication();
            if (policy == Optional) {
                REQUIRE(checked.HasValue());
                CHECK(lifetime.shutdowns == 1);
                REQUIRE(candidate->ValidatePublication().HasValue());
                candidate->Publish();
                const auto status = participant->ActiveStatus();
                REQUIRE(status.size() == 2);
                CHECK(status.front().reference == reference);
                CHECK_FALSE(status.front().available);
                REQUIRE(status.front().cause.has_value());
                CHECK(status.front().cause->code.Value() == W::CellAttachmentErrors::NotReady.code.Value());
                CHECK(status.back().reference == other);
                CHECK(status.back().available);
                CHECK_FALSE(status.back().cause.has_value());
            } else {
                W::TestSupport::RequireError(checked, W::CellAttachmentErrors::NotReady);
                CHECK(participant->ActiveStatus().empty());
            }
            candidate->Shutdown();
            CHECK(lifetime.publications == 0);
            CHECK(lifetime.shutdowns == 1);
            CHECK(sibling.publications == (policy == Optional ? 1U : 0U));
            CHECK(sibling.shutdowns == 1);
            CHECK(participant->ActiveStatus().empty());
        }
    }

    TEST_CASE("Revoked terrain preparation stops before the next attachment and preserves the active publication",
              "[scene][cell_attachment][assets][rollback]") {
        Fixture fixture;
        const auto world = W::CandidateTestSupport::Manifest();
        const auto cell = W::CandidateTestSupport::Candidate(world);
        const auto &row = cell.Payloads()[1];
        const auto definition = SceneDefinitionBuilder{{1}, {1}}.Build().Value();
        const auto revision = IdentityFrom<W::CellAttachmentRevision>(1);
        SceneCellAttachmentContext context{definition.Id(), definition.Revision(), cell.Operation(), revision, 1, 1};
        const auto manifest = [&](W::CellAttachmentRevision version) {
            W::CellAttachmentReference first{row.provider,
                                             fixture.dependency.id,
                                             IdentityFrom<W::CellAttachmentSubresource>(1),
                                             version,
                                             row.version,
                                             W::StreamingCellPayloadRequirement::Optional,
                                             fixture.digest,
                                             fixture.pin.Bytes().size()};
            auto second = first;
            second.subresource = IdentityFrom<W::CellAttachmentSubresource>(2);
            const std::array references{first, second};
            return W::CellAttachmentManifest::Create(cell, version, references, {2, 2 * first.bytes}).Value();
        };
        AttachmentLifetime lifetime;
        unsigned factories{};
        unsigned validations{};
        std::function<void()> revoke;
        const auto prepare = [&](const W::CellAttachmentReference &, Assets::AssetPayloadLease, const RuntimeSceneDefinition &,
                                 RuntimeSceneView) {
            ++factories;
            if (revoke)
                revoke();
            return Result<std::unique_ptr<SceneActivationCandidate>>::Success(std::make_unique<FeatureCandidate>(lifetime));
        };
        const SceneCellAttachmentProvider provider{row.provider, IdentityFrom<W::StreamingRuntimeServiceId>(1),
                                                   IdentityFrom<W::StreamingRuntimeServiceRevision>(1), row.version, prepare};
        auto owner =
            SceneCellAttachmentParticipant::Create(context, manifest(revision), {provider}, {{fixture.dependency.id, fixture.pin}}).Value();
        auto active = owner->Prepare(definition, *fixture.service.ActiveScene()).Value();
        active->Publish();
        REQUIRE(lifetime.publications == 2);
        factories = 0;
        const auto *expected = &W::CellAttachmentErrors::Closed;
        lifetime.onValidation = [&] {
            ++validations;
        };
        SECTION("cancellation during the factory skips validation") {
            revoke = [&] {
                owner->RequestCancellation();
            };
        }
        SECTION("cancellation during successful validation retires the unadopted candidate") {
            lifetime.onValidation = [&] {
                ++validations;
                owner->RequestCancellation();
            };
        }
        SECTION("manifest replacement during failed optional validation aborts the whole attempt") {
            expected = &W::CellAttachmentErrors::Stale;
            lifetime.ready = false;
            lifetime.onValidation = [&] {
                if (++validations == 1) {
                    context.manifestRevision = IdentityFrom<W::CellAttachmentRevision>(2);
                    REQUIRE(owner->Replace(context, manifest(context.manifestRevision), {provider}, {{fixture.dependency.id, fixture.pin}})
                                .HasValue());
                }
            };
        }
        W::TestSupport::RequireError(owner->Prepare(definition, *fixture.service.ActiveScene()), *expected);
        CHECK(factories == 1);
        CHECK(validations == (revoke ? 0U : 1U));
        CHECK(lifetime.shutdowns == 1);
        REQUIRE(owner->ActiveStatus().size() == 2);
        CHECK(owner->ActiveStatus().front().reference.revision == revision);
        active->Shutdown();
        CHECK(lifetime.shutdowns == 3);
        CHECK(owner->ActiveStatus().empty());
    }

    TEST_CASE("Retired terrain attachments release evicted bytes while replacement status remains current",
              "[scene][cell_attachment][assets][lifetime]") {
        Fixture fixture;
        const auto world = W::CandidateTestSupport::Manifest();
        const auto cell = W::CandidateTestSupport::Candidate(world);
        const auto &row = cell.Payloads()[1];
        REQUIRE(row.provider == W::StreamingCellProvider::Terrain);
        const auto definition = SceneDefinitionBuilder{{1}, {1}}.Build().Value();
        const auto revision = IdentityFrom<W::CellAttachmentRevision>(1);
        SceneCellAttachmentContext context{definition.Id(), definition.Revision(), cell.Operation(), revision, 1, 1};
        const auto manifest = [&](W::CellAttachmentRevision version) {
            const W::CellAttachmentReference reference{row.provider,
                                                       fixture.dependency.id,
                                                       IdentityFrom<W::CellAttachmentSubresource>(1),
                                                       version,
                                                       row.version,
                                                       W::StreamingCellPayloadRequirement::Required,
                                                       fixture.digest,
                                                       fixture.pin.Bytes().size()};
            return W::CellAttachmentManifest::Create(cell, version, std::span{&reference, 1}, {1, reference.bytes}).Value();
        };
        AttachmentLifetime lifetime;
        const auto prepare = [&](const W::CellAttachmentReference &, Assets::AssetPayloadLease, const RuntimeSceneDefinition &,
                                 RuntimeSceneView) {
            return Result<std::unique_ptr<SceneActivationCandidate>>::Success(std::make_unique<FeatureCandidate>(lifetime));
        };
        const SceneCellAttachmentProvider provider{row.provider, IdentityFrom<W::StreamingRuntimeServiceId>(1),
                                                   IdentityFrom<W::StreamingRuntimeServiceRevision>(1), row.version, prepare};
        auto owner =
            SceneCellAttachmentParticipant::Create(context, manifest(revision), {provider}, {{fixture.dependency.id, fixture.pin}}).Value();
        auto active = owner->Prepare(definition, *fixture.service.ActiveScene()).Value();
        active->Publish();
        auto pending = owner->Prepare(definition, *fixture.service.ActiveScene()).Value();

        SECTION("Owner cancellation during the final terrain validation rejects the pending publication") {
            lifetime.onValidation = [&] {
                owner->RequestCancellation();
            };
            W::TestSupport::RequireError(pending->ValidatePublication(), W::CellAttachmentErrors::Closed);
        }
        SECTION("Manifest replacement during the final terrain validation rejects the stale publication") {
            lifetime.onValidation = [&] {
                context.manifestRevision = IdentityFrom<W::CellAttachmentRevision>(2);
                REQUIRE(owner->Replace(context, manifest(context.manifestRevision), {provider}, {{fixture.dependency.id, fixture.pin}})
                            .HasValue());
            };
            W::TestSupport::RequireError(pending->ValidatePublication(), W::CellAttachmentErrors::Stale);
        }
        bool shutdown{};
        SECTION("Explicit participant shutdown releases the final pin without destroying the owner") {
            shutdown = true;
        }
        SECTION("Retired wrappers release evicted bytes after replacement") {
            // A separate cache keeps the successor's allocation independent even when content is unchanged.
            auto successorCache = Assets::AssetPayloadCache::Create(1, 1024 * 1024).Value();
            const auto successorPin = successorCache->Admit(fixture.pin.Bytes()).Value();
            context.manifestRevision = IdentityFrom<W::CellAttachmentRevision>(2);
            auto replacement = manifest(context.manifestRevision);
            REQUIRE(owner->Replace(context, std::move(replacement), {provider}, {{fixture.dependency.id, successorPin}}).HasValue());
            W::TestSupport::RequireError(pending->ValidatePublication(), W::CellAttachmentErrors::Stale);
            auto successor = owner->Prepare(definition, *fixture.service.ActiveScene()).Value();
            successor->Publish();
            pending->Publish();
            CHECK(lifetime.publications == 2);

            const auto retained = fixture.cache->ObserveRetainedPayloadBytes();
            fixture.cache->Evict(fixture.digest);
            fixture.pin = {};
            REQUIRE(retained.Bytes() > 0);
            active->Shutdown();
            CHECK(retained.Bytes() > 0);
            pending->Shutdown();
            CHECK(retained.Bytes() == 0);
            pending->Shutdown();
            pending->Publish();
            W::TestSupport::RequireError(pending->ValidatePublication(), W::CellAttachmentErrors::Closed);
            CHECK(lifetime.shutdowns == 2);
            CHECK(lifetime.publications == 2);
            REQUIRE(owner->ActiveStatus().size() == 1);
            CHECK(owner->ActiveStatus().front().reference.revision == context.manifestRevision);
            successor->Shutdown();
            CHECK(owner->ActiveStatus().empty());
            return;
        }

        if (shutdown) {
            const auto retained = fixture.cache->ObserveRetainedPayloadBytes();
            fixture.cache->Evict(fixture.digest);
            fixture.pin = {};
            owner->Shutdown();
            owner->Shutdown();
            owner->RequestCancellation();
            CHECK(owner->ActiveStatus().empty());
            W::TestSupport::RequireError(owner->Prepare(definition, *fixture.service.ActiveScene()), W::CellAttachmentErrors::Closed);
            W::TestSupport::RequireError(pending->ValidatePublication(), W::CellAttachmentErrors::Closed);
            pending->Publish();
            CHECK(lifetime.publications == 1);
            REQUIRE(retained.Bytes() > 0);
            active->Shutdown();
            CHECK(retained.Bytes() > 0);
            pending->Shutdown();
            CHECK(retained.Bytes() == 0);
            CHECK(lifetime.shutdowns == 2);
            return;
        }
        pending->Publish();
        pending->Shutdown();
        CHECK(lifetime.publications == 1);
        CHECK(lifetime.shutdowns == 1);
        REQUIRE(owner->ActiveStatus().size() == 1);
        CHECK(owner->ActiveStatus().front().reference.revision == revision);
        active->Shutdown();
        CHECK(lifetime.shutdowns == 2);
        CHECK(owner->ActiveStatus().empty());
    }

    TEST_CASE("Cell asset attachment rejects invalid prepared resources", "[scene][cell_attachment][assets]") {
        Fixture fixture;
        REQUIRE(QueueRuntimeSceneCellAttachment(fixture.service, fixture.first, fixture.firstRequest, {},
                                                Owner(fixture.first, fixture.firstRequest, fixture.counts))
                    .HasError());
        REQUIRE(QueueRuntimeSceneCellAttachment(fixture.service, fixture.first, fixture.firstRequest,
                                                {{{Asset(2), fixture.dependency.expectedType}, fixture.pin}},
                                                Owner(fixture.first, fixture.firstRequest, fixture.counts))
                    .HasError());
        const std::array corrupt{std::byte{1}};
        auto malformed = fixture.cache->Admit(corrupt).Value();
        REQUIRE(QueueRuntimeSceneCellAttachment(fixture.service, fixture.first, fixture.firstRequest, {{fixture.dependency, malformed}},
                                                Owner(fixture.first, fixture.firstRequest, fixture.counts))
                    .HasError());
        auto emptyView = *fixture.service.ActiveScene();
        REQUIRE(QueueRuntimeSceneCellAttachment(fixture.service, fixture.first, fixture.firstRequest, {{fixture.dependency, fixture.pin}},
                                                Owner(fixture.first, fixture.firstRequest, fixture.counts))
                    .HasValue());
        REQUIRE(emptyView.IsCurrent());
    }

    TEST_CASE("Cancelled child attachments release pins before inspecting cooked asset bytes",
              "[scene][cell_attachment][assets][instances]") {
        struct Source final : ScenePublicationCheck {
            Result<void> ValidatePublication() const override {
                return Result<void>::Success();
            }
        };

        Fixture fixture;
        const auto &payload = fixture.first;
        auto request = fixture.firstRequest;
        SceneInstanceAddress address{request.runtime, {2}, payload.Identity().scene, SceneInstanceMode::Embedded};
        CancellationSource stop;
        stop.RequestCancellation();
        CancellationToken scope;
        SECTION("embedded operation") {
            request.cancellation = stop.Token();
        }
        SECTION("embedded parent") {
            request.ownerCancellation = stop.Token();
        }
        SECTION("embedded module scope") {
            scope = stop.Token();
        }
        SECTION("streamed operation") {
            address.mode = SceneInstanceMode::Streamed;
            request.cancellation = stop.Token();
        }
        SECTION("streamed parent") {
            address.mode = SceneInstanceMode::Streamed;
            request.ownerCancellation = stop.Token();
        }
        const auto queue = [&](const Assets::AssetPayloadLease &pin) {
            if (address.mode == SceneInstanceMode::Streamed)
                return QueueStreamedSceneInstance(fixture.service, address, payload, request, {{fixture.dependency, pin}},
                                                  Owner(payload, request, fixture.counts));
            const SceneStructuralAdmission admission{request.runtime, request.registry, request.cancellation, request.ownerCancellation,
                                                     scope};
            return QueueEmbeddedSceneInstance(fixture.service, address, payload.Definition(), {{fixture.dependency, pin}}, admission,
                                              request.limits, nullptr, std::make_shared<Source>());
        };
        const auto initialBytes = fixture.cache->Snapshot().retainedPayloadBytes;
        // A malformed envelope exposes any decode attempted before cancellation.
        const std::array corrupt{std::byte{1}};
        auto malformed = fixture.cache->Admit(corrupt).Value();
        for (const auto &pin : {malformed, fixture.pin}) {
            const auto rejected = queue(pin);
            REQUIRE(rejected.HasError());
            if (address.mode == SceneInstanceMode::Streamed)
                CHECK(rejected.ErrorValue().code.Value() == SceneCellPayloadErrors::Cancelled.code.Value());
            else
                CHECK(IsJobCancelled(rejected.ErrorValue()));
        }
        fixture.cache->Evict(malformed.Digest());
        malformed = {};
        CHECK(fixture.cache->Snapshot().retainedPayloadBytes == initialBytes);
        CHECK(fixture.service.ActiveScene()->BaselineCount() == 0);
        request.cancellation = {};
        request.ownerCancellation = {};
        scope = {};
        const auto retry = queue(fixture.pin);
        REQUIRE(retry.HasValue());
        Commit(fixture.service);
        REQUIRE(retry.Value().Receipt()->ResultValue());
        CHECK(fixture.service.ActiveScene()->BaselineCount() == 1);
    }

    TEST_CASE("A malformed second embedded resource releases every lease before publication",
              "[scene][cell_attachment][assets][instances]") {
        struct Source final : ScenePublicationCheck {
            mutable unsigned checks{};

            Result<void> ValidatePublication() const override {
                ++checks;
                return Result<void>::Success();
            }
        };

        Fixture fixture;
        const std::array dependencies{fixture.dependency, SceneAssetDependency{Asset(2), fixture.dependency.expectedType}};
        const auto payload = Payload(0, dependencies);
        const auto &request = fixture.firstRequest;
        const SceneInstanceAddress address{request.runtime, {2}, payload.Identity().scene, SceneInstanceMode::Embedded};
        const SceneStructuralAdmission admission{request.runtime, request.registry, {}, {}, {}};
        const auto source = std::make_shared<Source>();
        const std::array corrupt{std::byte{1}};
        auto malformed = fixture.cache->Admit(corrupt).Value();
        const auto decoded = Assets::DecodeCookedArtifactBytes(malformed.Bytes());
        REQUIRE(decoded.HasError());
        const auto rejected = QueueEmbeddedSceneInstance(fixture.service, address, payload.Definition(),
                                                         {{dependencies[0], fixture.pin}, {dependencies[1], malformed}}, admission,
                                                         request.limits, nullptr, source);
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == decoded.ErrorValue().code.Value());
        CHECK(source->checks == 0);
        fixture.cache->Evict(fixture.digest);
        fixture.cache->Evict(malformed.Digest());
        fixture.pin = {};
        malformed = {};
        CHECK(fixture.cache->Snapshot().retainedPayloadBytes == 0);
        Commit(fixture.service);
        CHECK_FALSE(fixture.service.TakeOperationError().has_value());
        CHECK(fixture.service.ActiveScene()->BaselineCount() == 0);
    }

    TEST_CASE("Cells share asset allocations until the final resident is retired", "[scene][cell_attachment][assets]") {
        Fixture fixture;
        REQUIRE(QueueRuntimeSceneCellAttachment(fixture.service, fixture.first, fixture.firstRequest, {{fixture.dependency, fixture.pin}},
                                                Owner(fixture.first, fixture.firstRequest, fixture.counts))
                    .HasValue());
        Commit(fixture.service);
        REQUIRE_FALSE(fixture.service.TakeOperationError().has_value());
        REQUIRE(QueueRuntimeSceneCellAttachment(fixture.service, fixture.second, fixture.secondRequest, {{fixture.dependency, fixture.pin}},
                                                Owner(fixture.second, fixture.secondRequest, fixture.counts))
                    .HasValue());
        const auto residentView = *fixture.service.ActiveScene();
        REQUIRE(fixture.registry.Publish(fixture.records).status == Assets::AssetRegistryBuildStatus::Complete);
        Commit(fixture.service);
        REQUIRE(fixture.service.TakeOperationError()->code.Value() == "scene.asset.registry_stale");
        REQUIRE(residentView.IsCurrent());
        REQUIRE(fixture.service.ActiveScene()->BaselineCount() == 1);
        fixture.secondRequest.registry = fixture.registry.Snapshot().Revision();
        REQUIRE(QueueRuntimeSceneCellAttachment(fixture.service, fixture.second, fixture.secondRequest, {{fixture.dependency, fixture.pin}},
                                                Owner(fixture.second, fixture.secondRequest, fixture.counts))
                    .HasValue());
        Commit(fixture.service);
        REQUIRE_FALSE(fixture.service.TakeOperationError().has_value());
        REQUIRE(fixture.service.ActiveScene()
                    ->FindBaseline(fixture.first.Identity().scene)
                    ->resources[0]
                    .artifact.SharesAllocationWith(
                        fixture.service.ActiveScene()->FindBaseline(fixture.second.Identity().scene)->resources[0].artifact));
        fixture.pin = {};
        fixture.cache->Evict(fixture.digest);
        REQUIRE(fixture.cache->Snapshot().retainedPayloadBytes > 0);
        const auto stale = QueueRuntimeSceneCellDetachment(fixture.service, fixture.first.Identity(), fixture.firstRequest,
                                                           Owner(fixture.first, fixture.firstRequest, fixture.counts));
        REQUIRE(stale.HasError());
        CHECK(stale.ErrorValue().code.Value() == "scene.asset.registry_stale");
        fixture.firstRequest.registry = fixture.registry.Snapshot().Revision();
        REQUIRE(QueueRuntimeSceneCellDetachment(fixture.service, fixture.first.Identity(), fixture.firstRequest,
                                                Owner(fixture.first, fixture.firstRequest, fixture.counts))
                    .HasValue());
        Commit(fixture.service);
        REQUIRE(fixture.cache->Snapshot().retainedPayloadBytes > 0);
        fixture.service.Shutdown();
        REQUIRE(fixture.cache->Snapshot().retainedPayloadBytes == 0);
    }
}  // namespace Horo::Runtime
