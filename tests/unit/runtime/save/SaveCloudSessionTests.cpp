#include "Horo/Application/CloudSaveMutationJournal.h"
#include "Horo/Application/CloudSaveTransport.h"
#include "Horo/Platform/NativeImmutableFileStorage.h"
#include "OwnedTestDirectory.h"
#include "PlatformCloudTestSupport.h"
#include "PlatformServicesFrontendTestSupport.h"
#include "SaveCatalogTestUtils.h"

#include <catch2/catch_test_macros.hpp>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace Horo::Runtime {
    namespace {
        using namespace Test;
        namespace Cloud = Horo::PlatformServices;

        /** @brief One authenticated frontend with a real request store and an in-memory routing backend. */
        struct SessionFixture final {
            std::shared_ptr<Cloud::RoutingBackend> backend = std::make_shared<Cloud::RoutingBackend>();
            Cloud::PlatformSessionSnapshot session = Cloud::Session();
            Cloud::PlatformServicesFrontend frontend = Open();
            SaveCloudMetadataScope scope{{Id<ProductStorageId>(1), Id<EnvironmentStorageId>(2),
                                          UserProfileOwner{Id<LocalUserStorageId>(3), Id<GameProfileId>(4)}},
                                         Id<SaveCloudProviderId>(5),
                                         Id<SaveCloudAccountId>(6)};

            [[nodiscard]] Cloud::PlatformServicesFrontend Open() const {
                backend->snapshot = Cloud::Capabilities(session.ProviderGeneration());
                auto &cloud = backend->snapshot.services[static_cast<std::size_t>(Cloud::PlatformServiceKind::Cloud)];
                cloud.limits.maxPayloadBytes = 4;
                cloud.cloudMutation = Cloud::MutationFacts();
                return Cloud::PlatformServicesFrontend::Create(backend, backend->snapshot, session).Value();
            }

            [[nodiscard]] Application::CloudSaveTransport Bind(std::uint64_t revision = 1) {
                return Application::CloudSaveTransport::Create(frontend, scope, *session.Subject(), {scope.localNamespace, revision})
                    .Value();
            }

            void Complete(const Cloud::PlatformRequestHandle<Cloud::CloudBlobReadResult> &read) const {
                const auto subject = *session.Subject();
                const auto payload = Cloud::TestSupport::CloudWrite(subject);
                auto head = *Cloud::TestSupport::CloudCommit(payload).committedObject;
                head.key = backend->lastCloudRead->key;
                REQUIRE(backend->requests.MarkRunning(read).HasValue());
                REQUIRE(
                    backend->requests
                        .CompleteSuccess(read.Id(), read.Generation(),
                                         Cloud::CloudBlobReadResult{subject, subject.SessionGeneration(), std::move(head), payload.bytes})
                        .HasValue());
            }
        };

        TEST_CASE("Queued cloud results cannot reach a replacement profile after transport destruction",
                  "[unit][save][cloud-transport][cloud-session]") {
            SessionFixture host;
            unsigned delivered{};
            Cloud::PlatformRequestSubscription subscription;
            {
                const auto owner = host.Bind();
                const auto read = owner.Read(17, Id<SaveGameSlotId>(1), 4).Value();
                subscription = owner
                                   .OnComplete(read, [&](OperationId, const auto &) {
                    ++delivered;
                }).Value();
                host.Complete(read.Handle());
            }
            std::get<UserProfileOwner>(host.scope.localNamespace.owner).profile = Id<GameProfileId>(8);
            const auto next = host.Bind(2);
            REQUIRE(next.Read(17, Id<SaveGameSlotId>(1), 4).HasValue());
            CHECK(host.backend->requests.DispatchCompletions() == 1);
            CHECK(delivered == 0);
        }

        TEST_CASE("Sign-out detaches old reads exactly once and cannot authorize a recycled binding",
                  "[unit][save][cloud-transport][cloud-session]") {
            SessionFixture host;
            auto owner = host.Bind();
            const auto slot = Id<SaveGameSlotId>(1);
            const auto read = owner.Read(17, slot, 4).Value();
            unsigned delivered{};
            unsigned detached{};
            const auto observer = [&](OperationId, const auto &) {
                ++delivered;
            };
            const auto subscription = owner.OnComplete(read, observer, [&](OperationId id) {
                CHECK(id == 17);
                ++detached;
            });
            REQUIRE(subscription.HasValue());
            const SaveNamespaceAccessRequest access{host.scope.localNamespace, 1};
            SECTION("terminal payload is queued before sign-out") {
                host.Complete(read.Handle());
                CHECK(owner.CloseSession(access).RequiresReview());
            }
            SECTION("provider finishes after sign-out") {
                CHECK(owner.CloseSession(access).RequiresReview());
                host.Complete(read.Handle());
            }
            SECTION("cancelled terminal result is also detached") {
                REQUIRE(host.backend->requests.MarkRunning(read.Handle()).HasValue());
                REQUIRE(host.frontend.RequestCancel(read.Handle()).HasValue());
                CHECK(owner.CloseSession(access).RequiresReview());
                REQUIRE(host.backend->requests.CompleteCancelled(read.Handle(), MakeError(Cloud::RequestErrors::Cancelled)).HasValue());
            }
            const auto calls = host.backend->calls;
            CHECK(owner.Read(18, slot, 4).HasError());
            CHECK(owner.List(19, 1).HasError());
            CHECK(owner.QueryQuota(20).HasError());
            CHECK(owner.RefreshForInspection(21, slot, 4).HasError());
            CHECK(owner.OnComplete(read, observer).HasError());
            CHECK(host.backend->calls == calls);
            const auto replacement = host.Bind();
            Cloud::RequireError(replacement.OnComplete(read, observer), Cloud::RequestErrors::Stale);
            CHECK(detached == 0);
            CHECK(host.backend->requests.DispatchCompletions() == 1);
            CHECK(detached == 1);
            CHECK(delivered == 0);
            const auto fresh = replacement.Read(17, slot, 4).Value();
            const auto current = replacement.OnComplete(fresh, observer);
            REQUIRE(current.HasValue());
            host.Complete(fresh.Handle());
            CHECK(host.backend->requests.DispatchCompletions() == 1);
            CHECK(host.backend->requests.DispatchCompletions() == 0);
            CHECK(delivered == 1);
            CHECK(detached == 1);
        }

        TEST_CASE("Sign-out closes durable mutation and download admission while retaining original journal evidence",
                  "[unit][save][cloud-transport][cloud-session]") {
            SessionFixture host;
            auto owner = host.Bind();
            const Tests::OwnedTestDirectory directory{"save-cloud-session"};
            const auto storage = Platform::CreateNativeImmutableFileStorage(directory.Path(), "journal").Value();
            const auto journal = Application::CloudSaveMutationJournal::Bind(storage, owner).Value();
            const auto payload = Cloud::TestSupport::CloudWrite(*host.session.Subject());
            const auto revision = Cloud::TestSupport::CloudCommit(payload).committedObject->revision;
            Application::CloudSaveMutationIntent intent{.mutation = Id<SaveCloudMutationId>(9),
                                                        .slot = Id<SaveGameSlotId>(1),
                                                        .generation = Id<SlotGenerationId>(10),
                                                        .archive = ArchiveContentHash{Digest(10)},
                                                        .upload = Application::CloudSaveUploadEvidence{payload.expectedDigest, 1}};
            const auto upload = journal.Store(intent).Value();
            intent.mutation = Id<SaveCloudMutationId>(11);
            intent.upload.reset();
            intent.revision = revision;
            const auto deletion = journal.Store(intent).Value();
            const auto calls = host.backend->calls;
            const SaveNamespaceAccessRequest access{host.scope.localNamespace, 1};
            CHECK(owner.CloseSession(access).RequiresReview());
            CHECK_FALSE(journal.MatchesAccess(access));
            CHECK(journal.Store(intent).HasError());
            CHECK(owner.ProbeUpload(1, upload).HasError());
            CHECK(owner.DownloadRevision(2, intent.slot, revision, 4).HasError());
            CHECK(owner.DispatchMutation(3, upload, payload.bytes).HasError());
            CHECK(owner.DispatchMutation(4, deletion).HasError());
            auto rebound = host.Bind(2);
            CHECK(rebound.DispatchMutation(5, deletion).HasError());
            CHECK(rebound.ProbeUpload(6, upload).HasError());
            const auto fresh = Application::CloudSaveMutationJournal::Bind(storage, rebound).Value();
            const auto pending = fresh.Load(intent.mutation).Value();
            REQUIRE(pending);
            CHECK(pending->Intent() == deletion.Intent());
            CHECK(host.backend->calls == calls);
        }

        TEST_CASE("Profile switch reports each outgoing conflict once without rewriting the catalog",
                  "[unit][save][cloud-transport][cloud-session]") {
            SessionFixture host;
            auto owner = host.Bind();
            SaveNamespaceAccessRequest access{host.scope.localNamespace, 1};
            SaveSlotIndex index{.revision = 2, .entries = {Entry(1, 10), Entry(2, 20), Entry(3, 30)}};
            std::optional<std::size_t> expected;
            SECTION("paired state and catalog overlap") {
                index.entries[0].publication.cloudState = SaveSlotCloudState::Conflict;
                index.entries[1].publication.cloudState = SaveSlotCloudState::Conflict;
                expected = 3;
            }
            SECTION("matching pair without known conflicts") {
                expected = 0;
            }
            SECTION("foreign account cannot attest a clean exit") {
                host.scope.account = Id<SaveCloudAccountId>(9);
            }
            SECTION("another local binding cannot attest a clean exit") {
                ++access.expectedRevision;
            }
            auto metadata = ReconcileSaveCloudRevisionMetadata(index, host.scope, std::nullopt, 1).Value();
            if (expected == 3) {
                for (auto i : {0, 2}) {
                    metadata.records[i].state = SaveCloudGenerationState::Conflicted;
                    metadata.records[i].object = SaveCloudObjectRef{{std::byte{1}}, std::vector<std::byte>{std::byte{2}}};
                }
            }
            const auto pair = SaveCloudRevisionSnapshot::Create(index, host.scope, metadata).Value();
            const auto report = owner.CloseSession(access, &pair);
            CHECK(report.unresolvedConflicts == expected);
            CHECK(report.RequiresReview() == (expected != 0));
            CHECK(pair.Metadata() == metadata);
            CHECK(pair.Index().entries == index.entries);
            CHECK(owner.List(1, 1).HasError());
            CHECK(host.backend->calls[static_cast<std::size_t>(Cloud::PlatformServiceKind::Cloud)] == 0);
        }

        TEST_CASE("Offline continuation requires a freshly bound host-approved local user after sign-out",
                  "[unit][save][cloud-transport][cloud-session]") {
            SessionFixture host;
            auto owner = host.Bind();
            const SaveNamespaceAccessRequest original{host.scope.localNamespace, 1};
            auto local = host.scope.localNamespace;
            std::get<UserProfileOwner>(local.owner).user = Id<LocalUserStorageId>(9);
            SaveNamespaceBindingSnapshot binding{local, SaveNamespaceBindingState::Available, 2};
            const SaveNamespaceAccessRequest approved{local, binding.revision};
            CHECK(owner.ValidateLocalContinuation(approved, binding).HasError());
            CHECK(owner.CloseSession(original).RequiresReview());
            CHECK(owner.ValidateLocalContinuation(approved, binding).HasValue());
            CHECK(owner.ValidateLocalContinuation(original, {original.expected, binding.state, 1}).HasError());
            CHECK(owner.ValidateLocalContinuation({original.expected, 2}, {original.expected, binding.state, 2}).HasError());
            CHECK(owner.ValidateLocalContinuation({local, 1}, {local, binding.state, 1}).HasError());
            auto foreign = local;
            foreign.environment = Id<EnvironmentStorageId>(8);
            CHECK(owner.ValidateLocalContinuation({foreign, 2}, {foreign, binding.state, 2}).HasError());
            CHECK(owner.ValidateLocalContinuation({CatalogNamespace(), 2}, {CatalogNamespace(), binding.state, 2}).HasError());
            ++binding.revision;
            CHECK(owner.ValidateLocalContinuation(approved, binding).HasError());
            binding.state = SaveNamespaceBindingState::NoActiveProfile;
            CHECK(owner.ValidateLocalContinuation({local, binding.revision}, binding).HasError());
            CHECK(owner.Read(17, Id<SaveGameSlotId>(1), 4).HasError());
        }
    }  // namespace
}  // namespace Horo::Runtime
