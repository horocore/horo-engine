#include "Horo/Application/CloudSaveConflictPresentation.h"
#include "Horo/Application/CloudSaveMutationJournal.h"
#include "Horo/Application/CloudSaveReplayQueue.h"
#include "Horo/Application/CloudSaveTransport.h"
#include "Horo/Application/CloudSaveUpload.h"
#include "Horo/Platform/NativeImmutableFileStorage.h"
#include "Horo/PlatformServices/PlatformOfflineQueue.h"
#include "Horo/Runtime/Save/SaveCloudRevisionMetadata.h"
#include "Horo/Runtime/Save/SaveErrors.h"
#include "NativePublicationFiles.h"
#include "OwnedTestDirectory.h"
#include "PlatformCloudTestSupport.h"
#include "PlatformServicesFrontendTestSupport.h"
#include "SaveSlotLifecycleTestSupport.h"
#include "SaveTestUtils.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <type_traits>
#include <vector>

namespace Horo::Runtime {
    namespace {
        using namespace Test;
        namespace Cloud = Horo::PlatformServices;

        static_assert(!std::is_same_v<SaveCloudMutationId, Cloud::CloudMutationId>);
        static_assert(!std::is_constructible_v<Cloud::PlatformOfflineOperation, Cloud::CloudBlobWriteRequest>);
        static_assert(!std::is_constructible_v<Cloud::PlatformOfflineOperation, Cloud::CloudBlobDeleteRequest>);

        [[nodiscard]] SaveCloudMetadataScope Scope(const std::uint8_t profile = 4, const std::uint8_t provider = 5,
                                                   const std::uint8_t account = 6) {
            return {.localNamespace = {.product = Id<ProductStorageId>(1),
                                       .environment = Id<EnvironmentStorageId>(2),
                                       .owner = UserProfileOwner{Id<LocalUserStorageId>(3), Id<GameProfileId>(profile)}},
                    .provider = Id<SaveCloudProviderId>(provider),
                    .account = Id<SaveCloudAccountId>(account)};
        }

        [[nodiscard]] SaveSlotIndex Index(const std::uint64_t revision = 1) {
            return {.revision = revision, .entries = {Entry(1, 10), Entry(2, 20)}};
        }

        [[nodiscard]] SaveCloudRevisionMetadata Metadata(const SaveSlotIndex &index, const SaveCloudMetadataScope &scope = Scope(),
                                                         const std::uint64_t revision = 1) {
            return ReconcileSaveCloudRevisionMetadata(index, scope, std::nullopt, revision).Value();
        }

        [[nodiscard]] SaveCloudObjectRef Object() {
            return {.key = {std::byte{0x00}, std::byte{0xff}}, .revision = std::vector<std::byte>{std::byte{0x7f}}};
        }

        /** @brief Composes the real frontend with finite in-memory cloud mutation capabilities. */
        [[nodiscard]] Cloud::PlatformServicesFrontend CloudFrontend(const std::shared_ptr<Cloud::RoutingBackend> &backend,
                                                                    const Cloud::PlatformSessionSnapshot &session,
                                                                    const std::uint64_t maximumPayload = 4,
                                                                    Cloud::CloudMutationCapability mutation = Cloud::MutationFacts()) {
            backend->snapshot = Cloud::Capabilities(session.ProviderGeneration());
            auto &cloud = backend->snapshot.services[static_cast<std::size_t>(Cloud::PlatformServiceKind::Cloud)];
            cloud.limits.maxPayloadBytes = maximumPayload;
            cloud.cloudMutation = mutation;
            cloud.cloudMutation->maxNamespaceBytes = std::max(cloud.cloudMutation->maxNamespaceBytes, maximumPayload);
            auto frontend = Cloud::PlatformServicesFrontend::Create(backend, backend->snapshot, session);
            REQUIRE(frontend.HasValue());
            return std::move(frontend).Value();
        }

        [[nodiscard]] Application::CloudSaveTransport BoundTransport(Cloud::PlatformServicesFrontend &frontend,
                                                                     const Cloud::PlatformSessionSnapshot &session,
                                                                     const SaveCloudMetadataScope &scope = Scope(),
                                                                     const std::uint64_t bindingRevision = 1) {
            auto transport =
                Application::CloudSaveTransport::Create(frontend, scope, *session.Subject(), {scope.localNamespace, bindingRevision});
            REQUIRE(transport.HasValue());
            return std::move(transport).Value();
        }

        [[nodiscard]] Application::CloudSaveMutationJournal NativeJournal(const Tests::OwnedTestDirectory &directory,
                                                                          Application::CloudSaveTransport &transport) {
            auto storage = Platform::CreateNativeImmutableFileStorage(directory.Path(), "save-cloud");
            REQUIRE(storage.HasValue());
            auto journal = Application::CloudSaveMutationJournal::Bind(std::move(storage).Value(), transport);
            REQUIRE(journal.HasValue());
            return std::move(journal).Value();
        }

        [[nodiscard]] Application::CloudSaveMutationIntent UploadIntent(const Cloud::CloudBlobWriteRequest &request) {
            return {.mutation = Id<SaveCloudMutationId>(9),
                    .slot = Id<SaveGameSlotId>(1),
                    .generation = Id<SlotGenerationId>(2),
                    .parent = Id<SlotGenerationId>(1),
                    .archive = ArchiveContentHash{Digest(19)},
                    .upload = Application::CloudSaveUploadEvidence{request.expectedDigest, request.bytes.Bytes().size()}};
        }

        /** @brief Delivers a scripted receipt through the admitted mutation's owning request store. */
        [[nodiscard]] Cloud::PlatformRequestSnapshot<Cloud::CloudMutationResult> ObserveWrite(
            Cloud::RoutingBackend &backend, const Cloud::PlatformRequestHandle<Cloud::CloudMutationResult> &handle,
            const Cloud::CloudMutationResult &completion) {
            REQUIRE(backend.requests.MarkRunning(handle).HasValue());
            REQUIRE(backend.requests.CompleteSuccess(handle.Id(), handle.Generation(), completion).HasValue());
            auto snapshot = backend.requests.Query(handle);
            REQUIRE(snapshot.HasValue());
            return std::move(snapshot).Value();
        }

        TEST_CASE("Cloud panel retry is an intent, never implicit resolution", "[unit][save][cloud-transport][panel]") {
            using namespace Application;
            using Status = CloudSavePanelStatus;
            using Action = CloudSavePanelAction;
            CloudSaveConflictPresenter presenter;
            const CloudSavePanelPolicy rules{true, true, true, true};
            for (const auto status :
                 {Status::Unavailable, Status::SignedOut, Status::Offline, Status::Quota, Status::Synced, Status::Syncing}) {
                const auto shown = presenter.Publish(status, rules);
                REQUIRE(shown.HasValue());
                const auto &view = shown.Value();
                CHECK(view->status == status);
                CHECK_FALSE(view->comparison);
                CHECK_FALSE(view->Allows(Action::KeepBoth));
                CHECK_FALSE(view->Allows(Action::KeepLocal));
                CHECK_FALSE(view->Allows(Action::KeepRemote));
                CHECK(view->initialFocus == Action::Defer);
                const auto retry = presenter.Submit(view, Action::Retry);
                if (status == Status::Offline || status == Status::Quota) {
                    REQUIRE(retry.HasValue());
                    CHECK(std::holds_alternative<CloudSaveRetry>(retry.Value()));
                } else {
                    CHECK(retry.HasError());
                    const auto closed = presenter.Submit(view, Action::Defer);
                    REQUIRE(closed.HasValue());
                    CHECK(std::holds_alternative<CloudSaveDeferred>(closed.Value()));
                }
                CHECK(presenter.Submit(view, Action::Defer).HasError());
            }
            const auto view = presenter.Publish(Status::Offline, {}).Value();
            CHECK_FALSE(view->Allows(Action::Retry));
            CHECK(presenter.Publish(Status::Review, rules).HasError());
            CHECK(presenter.Submit(view, Action::Defer).HasError());
            CHECK(presenter.Publish(static_cast<Status>(255), rules).HasError());
        }

        TEST_CASE("Cloud head comparison separates publication history from gameplay equivalence", "[unit][save][cloud-conflict]") {
            using enum SaveCloudHeadRelation;
            const auto slot = Id<SaveGameSlotId>(1);
            const auto common = Id<SlotGenerationId>(8);
            const SaveCloudPublicationHead local{slot, Id<SlotGenerationId>(9), common, ArchiveContentHash{Digest(1)},
                                                 CanonicalStateHash{Digest(2)}};
            CHECK(CompareSaveCloudHeads(local, local) == SamePublication);
            CHECK(CompareSaveCloudHeads(local, {}) == Unproven);

            auto remote = local;
            remote.parent.reset();
            CHECK(CompareSaveCloudHeads(local, remote) == IntegrityMismatch);
            remote.parent = local.parent;
            remote.archive = ArchiveContentHash{Digest(3)};
            CHECK(CompareSaveCloudHeads(local, remote) == IntegrityMismatch);
            remote.generation = Id<SlotGenerationId>(10);
            CHECK(CompareSaveCloudHeads(local, remote) == EquivalentState);
            remote.state = CanonicalStateHash{Digest(4)};
            CHECK(CompareSaveCloudHeads(local, remote) == Diverged);
            remote.parent.reset();
            CHECK(CompareSaveCloudHeads(local, remote) == Unproven);
            remote.parent = local.generation;
            CHECK(CompareSaveCloudHeads(local, remote) == RemoteAhead);
            CHECK(CompareSaveCloudHeads(remote, local) == LocalAhead);

            const SaveCloudDeletionHead deleted{slot, local.generation, local.archive};
            CHECK(CompareSaveCloudHeads(local, deleted) == RemoteDeleted);
            CHECK(CompareSaveCloudHeads(deleted, local) == LocalDeleted);
            CHECK(CompareSaveCloudHeads(deleted, remote) == DeleteEdit);
            CHECK(CompareSaveCloudHeads(deleted, deleted) == BothDeleted);
            CHECK(CompareSaveCloudHeads(deleted, {}) == Unproven);
            remote.slot = Id<SaveGameSlotId>(2);
            CHECK(CompareSaveCloudHeads(local, remote) == IntegrityMismatch);
        }

        TEST_CASE("Verified cloud history keeps logical equality separate from edit and deletion ancestry",
                  "[unit][save][cloud-conflict]") {
            using enum SaveCloudHeadRelation;
            const auto slot = Id<SaveGameSlotId>(1);
            const auto head = [&](const std::uint8_t id, const std::uint8_t parent) {
                return SaveCloudPublicationHead{slot, Id<SlotGenerationId>(id), Id<SlotGenerationId>(parent),
                                                ArchiveContentHash{Digest(id)}, CanonicalStateHash{Digest(id)}};
            };
            const auto local = head(10, 9);
            const auto remote = head(20, 19);
            const auto first = head(19, 18);
            const auto second = head(18, 10);
            const std::array advance{second, first};
            const SaveCloudDeletionHead tombstone{slot, local.generation, local.archive};
            CHECK(CompareSaveCloudHeads(local, remote) == Unproven);
            CHECK(CompareSaveCloudHeads(local, remote, advance) == RemoteAhead);
            CHECK(CompareSaveCloudHeads(remote, local, advance) == LocalAhead);
            CHECK(CompareSaveCloudHeads(tombstone, remote, advance) == DeleteEdit);
            CHECK(CompareSaveCloudHeads(remote, tombstone, advance) == DeleteEdit);
            CHECK(CompareSaveCloudHeads(tombstone, remote, std::array{first}) == Unproven);
            CHECK(CompareSaveCloudHeads({}, remote, advance) == Unproven);
            SECTION("Two independent edits require a connected common parent") {
                const std::array branches{head(9, 8), head(19, 8)};
                CHECK(CompareSaveCloudHeads(local, remote, branches) == Diverged);
                CHECK(CompareSaveCloudHeads(tombstone, remote, branches) == Unproven);
                const std::array removedBranch{local, branches.front(), branches.back()};
                CHECK(CompareSaveCloudHeads(tombstone, remote, removedBranch) == DeleteEdit);
                auto repackaged = remote;
                repackaged.state = local.state;
                CHECK(CompareSaveCloudHeads(local, repackaged, branches) == EquivalentState);
                CHECK(CompareSaveCloudHeads(local, repackaged, advance) == RemoteAhead);
            }
            SECTION("Broken and ambiguous evidence cannot authorize a one-sided advance") {
                CHECK(CompareSaveCloudHeads(local, remote, std::array{first}) == Unproven);
                CHECK(CompareSaveCloudHeads(local, remote, std::array{first, second, head(24, 23)}) == Unproven);
                CHECK(CompareSaveCloudHeads(local, remote, std::array{first, head(18, 19)}) == IntegrityMismatch);
                CHECK(CompareSaveCloudHeads(local, remote, std::array{first, second, head(18, 9)}) == IntegrityMismatch);
                CHECK(CompareSaveCloudHeads(local, remote, std::array{first, second, head(9, 20)}) == IntegrityMismatch);
                auto foreign = first;
                foreign.slot = Id<SaveGameSlotId>(2);
                CHECK(CompareSaveCloudHeads(local, remote, std::array{foreign, second}) == IntegrityMismatch);
                auto reused = local;
                reused.archive = ArchiveContentHash{Digest(21)};
                CHECK(CompareSaveCloudHeads(tombstone, remote, std::array{first, second, reused}) == IntegrityMismatch);
                const std::vector excessive(MaximumCloudAncestorArchives + 1, first);
                CHECK(CompareSaveCloudHeads(local, remote, excessive) == Unproven);
            }
        }

        TEST_CASE("Save transport dispatches only typed opaque intents from the bound profile", "[unit][save][cloud-transport][frontend]") {
            auto backend = std::make_shared<Cloud::RoutingBackend>();
            const auto session = Cloud::Session();
            auto frontend = CloudFrontend(backend, session);
            auto transport = BoundTransport(frontend, session);
            const Tests::OwnedTestDirectory directory{"save-cloud-transport"};
            const auto journal = NativeJournal(directory, transport);

            const auto slot = Id<SaveGameSlotId>(1);
            const auto mutation = Id<SaveCloudMutationId>(9);
            const auto intent = Cloud::TestSupport::CloudWrite();
            const auto commit = Cloud::TestSupport::CloudCommit(intent);
            REQUIRE(commit.committedObject);
            const auto revision = commit.committedObject->revision;
            const auto listed = transport.List(20, 2);
            const auto read = transport.Read(21, slot, 3);
            auto upload = UploadIntent(intent);
            upload.revision = revision;
            const auto durableUpload = journal.Store(upload);
            REQUIRE(durableUpload.HasValue());
            auto deletion = upload;
            deletion.mutation = Id<SaveCloudMutationId>(10);
            deletion.upload.reset();
            const auto durableDelete = journal.Store(deletion);
            REQUIRE(durableDelete.HasValue());
            const auto write = transport.DispatchMutation(22, durableUpload.Value(), intent.bytes);
            const auto deleted = transport.DispatchMutation(23, durableDelete.Value());
            REQUIRE(listed.HasValue());
            REQUIRE(read.HasValue());
            REQUIRE(write.HasValue());
            REQUIRE(deleted.HasValue());
            CHECK(listed.Value().Operation() == 20);
            CHECK(read.Value().Operation() == 21);
            CHECK(write.Value().Operation() == 22);
            CHECK(deleted.Value().Operation() == 23);
            REQUIRE(backend->lastCloudList);
            REQUIRE(backend->lastCloudList->prefix);
            REQUIRE(backend->lastCloudRead);
            REQUIRE(backend->lastCloudWrite);
            REQUIRE(backend->lastCloudDelete);

            const auto prefix = backend->lastCloudList->prefix->Bytes();
            const auto key = backend->lastCloudRead->key.Bytes();
            REQUIRE(prefix.size() == 32);
            REQUIRE(key.size() == 64);
            CHECK(std::ranges::equal(key.first(prefix.size()), prefix));
            const auto prefixDigest = ParseSha256("sha256:77eb9bb00a07521bae4c1d7c3efadc80e6682870b6e6ea13e337f780726e8d01");
            const auto slotDigest = ParseSha256("sha256:c4c6e4fcf45224cd48dd885c71bc6a79d852adf2fd367cc585437ddf1e25ee08");
            REQUIRE(prefixDigest.HasValue());
            REQUIRE(slotDigest.HasValue());
            CHECK(std::ranges::equal(prefix, std::as_bytes(std::span{prefixDigest.Value().bytes})));
            CHECK(std::ranges::equal(key.last(prefix.size()), std::as_bytes(std::span{slotDigest.Value().bytes})));
            CHECK(backend->lastCloudRead->maximumBytes == 3);
            CHECK(backend->lastCloudWrite->key == backend->lastCloudRead->key);
            CHECK(backend->lastCloudDelete->key == backend->lastCloudRead->key);
            CHECK(backend->lastCloudWrite->expectedDigest == intent.expectedDigest);
            CHECK(std::ranges::equal(backend->lastCloudWrite->bytes.Bytes(), intent.bytes.Bytes()));
            CHECK(std::get<Cloud::CloudMatchProviderRevision>(backend->lastCloudWrite->precondition).revision == revision);
            CHECK(backend->lastCloudDelete->expectedRevision == revision);
            CHECK(std::ranges::equal(backend->lastCloudWrite->mutation.bytes, std::as_bytes(std::span{mutation.Bytes()})));
            CHECK(backend->lastCloudDelete->mutation.bytes.back() == std::byte{10});
            CHECK(frontend.RequestCancel(write.Value().Handle()).HasValue());
            CHECK(backend->requests.Query(write.Value().Handle()).Value().cancellationRequested);

            OperationId reported{};
            auto subscription =
                transport.OnComplete(read.Value(), [&](const OperationId operation,
                                                       const Cloud::PlatformRequestSnapshot<Cloud::CloudBlobReadResult> &snapshot) {
                if (snapshot.terminal && snapshot.terminal->HasValue())
                    reported = operation;
            });
            REQUIRE(subscription.HasValue());
            auto head = *commit.committedObject;
            head.key = backend->lastCloudRead->key;
            const auto subject = *session.Subject();
            REQUIRE(backend->requests.MarkRunning(read.Value().Handle()).HasValue());
            REQUIRE(backend->requests
                        .CompleteSuccess(read.Value().Handle().Id(), read.Value().Handle().Generation(),
                                         Cloud::CloudBlobReadResult{subject, subject.SessionGeneration(), std::move(head), intent.bytes})
                        .HasValue());
            CHECK(reported == 0);
            CHECK(backend->requests.DispatchCompletions() == 1);
            CHECK(reported == 21);

            std::vector<OperationId> failed;
            const auto onFailure = [&failed](const OperationId operation, const auto &snapshot) {
                REQUIRE(snapshot.terminal);
                REQUIRE(snapshot.terminal->HasError());
                failed.push_back(operation);
            };
            const auto listObserver = transport.OnComplete(listed.Value(), onFailure);
            const auto deleteObserver = transport.OnComplete(deleted.Value(), onFailure);
            REQUIRE(listObserver.HasValue());
            REQUIRE(deleteObserver.HasValue());
            REQUIRE(backend->requests.MarkRunning(listed.Value().Handle()).HasValue());
            REQUIRE(backend->requests.MarkRunning(deleted.Value().Handle()).HasValue());
            REQUIRE(backend->requests.CompleteFailure(listed.Value().Handle(), MakeError(Cloud::CloudObjectErrors::PartialTransfer))
                        .HasValue());
            REQUIRE(backend->requests.CompleteFailure(deleted.Value().Handle(), MakeError(Cloud::CloudObjectErrors::PreconditionFailed))
                        .HasValue());
            CHECK(failed.empty());
            CHECK(backend->requests.DispatchCompletions() == 2);
            CHECK(failed == std::vector<OperationId>{20, 23});

            upload.mutation = Id<SaveCloudMutationId>(11);
            upload.revision.reset();
            const auto durableCreate = journal.Store(upload);
            REQUIRE(durableCreate.HasValue());
            const auto create = transport.DispatchMutation(24, durableCreate.Value(), intent.bytes);
            REQUIRE(create.HasValue());
            CHECK(std::holds_alternative<Cloud::CloudCreateIfAbsent>(backend->lastCloudWrite->precondition));
        }

        TEST_CASE("Save transport restricts completion to the admitting profile and session on a shared frontend",
                  "[unit][save][cloud-transport][frontend]") {
            auto backend = std::make_shared<Cloud::RoutingBackend>();
            const auto session = Cloud::Session();
            auto frontend = CloudFrontend(backend, session);
            const auto owner = BoundTransport(frontend, session);
            const auto request = owner.Read(21, Id<SaveGameSlotId>(1), 3);
            REQUIRE(request.HasValue());

            auto otherUser = Scope();
            std::get<UserProfileOwner>(otherUser.localNamespace.owner).user = Id<LocalUserStorageId>(9);
            const auto unexpected = [](OperationId, const auto &) {
                FAIL("Foreign observer received the result");
            };
            for (const auto &scope : {otherUser, Scope(8), Scope(4, 5, 8)}) {
                const auto foreign = BoundTransport(frontend, session, scope);
                Cloud::RequireError(foreign.OnComplete(request.Value(), unexpected), SaveErrors::NamespaceStale);
            }
            const auto rebound = BoundTransport(frontend, session, Scope(), 2);
            Cloud::RequireError(rebound.OnComplete(request.Value(), unexpected), SaveErrors::NamespaceStale);
            const auto stale = BoundTransport(frontend, Cloud::Session({7}, {4}));
            Cloud::RequireError(stale.OnComplete(request.Value(), unexpected), Cloud::RequestErrors::Stale);

            OperationId reported{};
            const auto observer = owner.OnComplete(request.Value(), [&](const OperationId operation, const auto &snapshot) {
                REQUIRE(snapshot.state == Cloud::PlatformRequestState::Cancelled);
                reported = operation;
            });
            REQUIRE(observer.HasValue());
            const auto &handle = request.Value().Handle();
            REQUIRE(backend->requests.MarkRunning(handle).HasValue());
            REQUIRE(frontend.RequestCancel(handle).HasValue());
            REQUIRE(backend->requests.CompleteCancelled(handle, MakeError(Cloud::RequestErrors::Cancelled)).HasValue());
            CHECK(reported == 0);
            CHECK(backend->requests.DispatchCompletions() == 1);
            CHECK(reported == 21);
            CHECK(backend->requests.DispatchCompletions() == 0);
        }

        TEST_CASE("Save transport key is portable across devices and fenced by typed partition authority",
                  "[unit][save][cloud-transport][frontend]") {
            auto backend = std::make_shared<Cloud::RoutingBackend>();
            const auto session = Cloud::Session();
            auto frontend = Cloud::Frontend(backend, session);
            const auto slot = Id<SaveGameSlotId>(1);
            const auto readKey = [&](const SaveCloudMetadataScope &scope, const SaveGameSlotId requestedSlot) {
                const auto transport =
                    Application::CloudSaveTransport::Create(frontend, scope, *session.Subject(), {scope.localNamespace, 1});
                REQUIRE(transport.HasValue());
                REQUIRE(transport.Value().Read(1, requestedSlot, 1).HasValue());
                REQUIRE(backend->lastCloudRead);
                return backend->lastCloudRead->key;
            };
            const auto original = readKey(Scope(), slot);
            auto otherDevice = Scope();
            std::get<UserProfileOwner>(otherDevice.localNamespace.owner).user = Id<LocalUserStorageId>(9);
            CHECK(readKey(otherDevice, slot) == original);
            auto otherEnvironment = Scope();
            otherEnvironment.localNamespace.environment = Id<EnvironmentStorageId>(8);
            auto otherProduct = Scope();
            otherProduct.localNamespace.product = Id<ProductStorageId>(8);
            for (const auto &other : {Scope(8), Scope(4, 8), Scope(4, 5, 8), otherEnvironment, otherProduct})
                CHECK(readKey(other, slot) != original);
            CHECK(readKey(Scope(), Id<SaveGameSlotId>(2)) != original);
        }

        TEST_CASE("Save transport rejects unowned, stale, or oversized requests before handing them to the backend",
                  "[unit][save][cloud-transport][frontend]") {
            auto backend = std::make_shared<Cloud::RoutingBackend>();
            const auto session = Cloud::Session();
            auto frontend = CloudFrontend(backend, session);
            const SaveNamespaceAccessRequest access{Scope().localNamespace, 1};
            const auto transport = Application::CloudSaveTransport::Create(frontend, Scope(), *session.Subject(), access);
            REQUIRE(transport.HasValue());
            const auto slot = Id<SaveGameSlotId>(1);
            const auto oldSession = Cloud::Session({7}, {4});
            const auto stale = Application::CloudSaveTransport::Create(frontend, Scope(), *oldSession.Subject(), access);
            REQUIRE(stale.HasValue());
            CHECK(stale.Value().Read(1, slot, 1).HasError());
            CHECK(transport.Value().List(0, 1).HasError());
            CHECK(transport.Value().List(1, 5).HasError());
            CHECK(transport.Value().Read(1, {}, 1).HasError());
            CHECK(transport.Value().Read(1, slot, 5).HasError());
            CHECK(Application::CloudSaveTransport::Create(frontend, {}, *session.Subject(), access).HasError());
            CHECK(Application::CloudSaveTransport::Create(frontend, Scope(), {}, access).HasError());
            Cloud::RequireError(Application::CloudSaveTransport::Create(frontend, Scope(), *session.Subject(), {access.expected, 0}),
                                SaveErrors::NamespaceStale);
            Cloud::RequireError(Application::CloudSaveTransport::Create(frontend, Scope(), *session.Subject(),
                                                                        {Scope(8).localNamespace, 1}),
                                SaveErrors::NamespaceStale);
            CHECK(backend->TotalCalls() == 0);
        }

        TEST_CASE("Save transport reports a null cloud capability without touching local state",
                  "[unit][save][cloud-transport][frontend]") {
            auto backend = std::make_shared<Cloud::NullPlatformServicesBackend>(Cloud::PlatformProviderGeneration{7});
            auto capabilities = Cloud::ActivatePlatformServicesBackend(*backend, {});
            REQUIRE(capabilities.HasValue());
            const auto session = Cloud::Session();
            auto created = Cloud::PlatformServicesFrontend::Create(backend, std::move(capabilities).Value(), session);
            REQUIRE(created.HasValue());
            auto frontend = std::move(created).Value();
            const auto transport = BoundTransport(frontend, session);
            Cloud::RequireError(transport.QueryQuota(1), Cloud::FrontendErrors::NullProvider);
            Cloud::RequireError(transport.List(1, 1), Cloud::FrontendErrors::NullProvider);
            Cloud::RequireError(transport.Read(1, Id<SaveGameSlotId>(1), 1), Cloud::FrontendErrors::NullProvider);
        }

        TEST_CASE("Read-only cloud providers cannot prepare automatic Save mutations", "[unit][save][cloud-transport][frontend]") {
            SaveSlotLifecycleTest::Fixture fixture;
            fixture.Import(10);
            const auto target = fixture.Target(10);
            const auto before = fixture.Index();
            auto scope = Scope();
            scope.localNamespace = fixture.Access().expected;
            auto backend = std::make_shared<Cloud::RoutingBackend>();
            const auto session = Cloud::Session();
            const Cloud::CloudMutationCapability readOnly{.maxNamespaceBytes = 1024, .maxObjectCount = 16, .maxConcurrentMutations = 1};
            auto frontend = CloudFrontend(backend, session, 1024, readOnly);
            auto transport = BoundTransport(frontend, session, scope, fixture.Access().expectedRevision);
            const Tests::OwnedTestDirectory directory{"save-cloud-read-only"};
            const auto journal = NativeJournal(directory, transport);
            const auto mutation = Id<SaveCloudMutationId>(44);
            std::size_t archiveAccesses{};
            fixture.host.onBinding = [&] {
                ++archiveAccesses;
                return Result<void>::Success();
            };
            Cloud::RequireError(Application::StageCloudSaveUpload(*fixture.owner, journal, target, mutation, {}, 1024),
                                Cloud::CloudObjectErrors::UnsupportedCapability);
            CHECK(archiveAccesses == 0);
            auto deletion = UploadIntent(Cloud::TestSupport::CloudWrite());
            deletion.upload.reset();
            deletion.revision = Cloud::TestSupport::CloudCommit(Cloud::TestSupport::CloudWrite()).committedObject->revision;
            Cloud::RequireError(journal.Store(deletion), Cloud::CloudObjectErrors::UnsupportedCapability);
            Cloud::RequireError(transport.QueryQuota(1), Cloud::CloudObjectErrors::UnsupportedCapability);
            const auto absent = journal.Load(mutation);
            REQUIRE(absent.HasValue());
            CHECK_FALSE(absent.Value());
            CHECK_FALSE(backend->lastCloudWrite);
            CHECK_FALSE(backend->lastCloudDelete);
            CHECK(transport.Read(1, target.address.slot, 1024).HasValue());
            CHECK(fixture.Index().entries == before.entries);
        }

        TEST_CASE("Quota observations estimate complete creates and replacements without changing local commitments",
                  "[unit][save][cloud-transport][quota]") {
            using Estimate = Application::CloudSaveQuotaEstimate;
            SaveSlotLifecycleTest::Fixture fixture;
            fixture.Import(10);
            const auto payload = fixture.ExportBytes(10);
            const auto initial = fixture.Index();
            auto scope = Scope();
            scope.localNamespace = fixture.Access().expected;
            auto backend = std::make_shared<Cloud::RoutingBackend>();
            const auto session = Cloud::Session();
            auto facts = Cloud::MutationFacts();
            facts.maxNamespaceBytes = payload.size() * 2;
            auto frontend = CloudFrontend(backend, session, payload.size(), facts);
            auto transport = BoundTransport(frontend, session, scope, fixture.Access().expectedRevision);
            const Tests::OwnedTestDirectory directory{"save-cloud-quota"};
            const auto journal = NativeJournal(directory, transport);
            const auto stage = [&](const std::uint8_t id, const std::optional<Cloud::ProviderObjectRevision> &revision) {
                return Application::StageCloudSaveUpload(*fixture.owner, journal, fixture.Target(10), Id<SaveCloudMutationId>(id), revision,
                                                         payload.size());
            };
            const auto create = stage(40, {});
            REQUIRE(create.HasValue());
            const auto revision = Cloud::ProviderObjectRevision::Copy(std::array{std::byte{99}});
            REQUIRE(revision.HasValue());
            const auto replace = stage(41, revision.Value());
            REQUIRE(replace.HasValue());
            const auto request = transport.QueryQuota(12);
            REQUIRE(request.HasValue());
            const auto &handle = request.Value().Handle();
            REQUIRE(backend->requests.MarkRunning(handle).HasValue());
            const auto observe = [&](const std::optional<std::uint64_t> bytes, const std::optional<std::uint32_t> count) {
                const Cloud::CloudQuotaObservation usage{*session.Subject(), session.Subject()->SessionGeneration(), bytes, count};
                REQUIRE(backend->requests.CompleteSuccess(handle.Id(), handle.Generation(), usage).HasValue());
                auto queried = backend->requests.Query(handle);
                REQUIRE(queried.HasValue());
                return std::move(queried).Value();
            };
            const auto check = [&](const auto &snapshot, const Estimate creation, const Estimate replacement) {
                const auto first = transport.PreflightUpload(request.Value(), snapshot, facts, create.Value().mutation);
                const auto second = transport.PreflightUpload(request.Value(), snapshot, facts, replace.Value().mutation);
                REQUIRE(first.HasValue());
                REQUIRE(second.HasValue());
                CHECK(first.Value() == creation);
                CHECK(second.Value() == replacement);
            };
            SECTION("An object count ceiling blocks an additional object only") {
                check(observe(payload.size(), facts.maxObjectCount), Estimate::Insufficient, Estimate::Fits);
            }
            SECTION("Byte shortage cannot predict replacement delta without the old size") {
                check(observe(payload.size() + 1, 1), Estimate::Insufficient, Estimate::Unknown);
            }
            SECTION("Missing usage does not imply free capacity") {
                check(observe({}, {}), Estimate::Unknown, Estimate::Unknown);
            }
            SECTION("Invalid or substituted observations are rejected") {
                const auto snapshot = observe(facts.maxNamespaceBytes + 1, 1);
                Cloud::RequireError(transport.PreflightUpload(request.Value(), snapshot, facts, create.Value().mutation),
                                    Cloud::CloudObjectErrors::InvalidLimits);
                const auto other = transport.QueryQuota(13);
                REQUIRE(other.HasValue());
                Cloud::RequireError(transport.PreflightUpload(other.Value(), snapshot, facts, create.Value().mutation),
                                    Cloud::RequestErrors::Stale);
            }
            SECTION("An exact-fit estimate never overrides a later provider rejection") {
                check(observe(payload.size(), facts.maxObjectCount - 1), Estimate::Fits, Estimate::Fits);
                backend->cloudWriteFailure = MakeError(Cloud::CloudObjectErrors::QuotaExceeded);
                Cloud::RequireError(transport.DispatchMutation(14, create.Value().mutation, create.Value().bytes),
                                    Cloud::CloudObjectErrors::QuotaExceeded);
            }
            CHECK_FALSE(backend->lastCloudDelete);
            fixture.Reopen();
            CHECK(fixture.Index().entries == initial.entries);
            CHECK(fixture.ExportBytes(10) == payload);
        }

        /** @brief Injects faults only into isolated Save queue publication, keeping the real native lease and files. */
        struct ReplayFiles final : Horo::TestSupport::NativePublicationFiles {
            enum class Fault {
                None,
                Cancel,
                Write,
                Replace,
                Sync,
                Allocation
            };
            Fault fault{};
            CancellationSource stop;

            Result<void> WritePrivateDurable(const std::filesystem::path &path, const std::span<const std::byte> bytes, bool &created,
                                             const std::filesystem::perms permissions) override {
                auto result = native.WritePrivateDurable(path, bytes, created, permissions);
                if (fault == Fault::Cancel)
                    stop.RequestCancellation();
                if (fault == Fault::Allocation)
                    throw std::bad_alloc{};
                if (fault == Fault::Write)
                    return Result<void>::Failure(MakeError(FileStorageErrors::IoFailed));
                return result;
            }

            Result<void> AtomicReplaceTracked(const std::filesystem::path &prepared, const std::filesystem::path &destination,
                                              AtomicFileReplacementReceipt &receipt) override {
                if (fault == Fault::Replace)
                    return Result<void>::Failure(MakeError(FileStorageErrors::IoFailed));
                auto result = native.AtomicReplaceTracked(prepared, destination, receipt);
                if (fault == Fault::Sync)
                    return Result<void>::Failure(MakeError(FileStorageErrors::IoFailed));
                return result;
            }
        };

        TEST_CASE("Save offline replay binds durable intent to the profile, generation and retry window",
                  "[unit][save][cloud-transport][journal][offline]") {
            using Queue = Application::CloudSaveReplayQueue;
            using State = Application::CloudSaveReplayState;
            using Outcome = Application::CloudSaveReplayOutcome;
            SaveSlotLifecycleTest::Fixture fixture;
            fixture.Import(10);
            const auto payload = fixture.ExportBytes(10);
            const auto access = fixture.Access();
            const auto before = fixture.Index();
            auto scope = Scope();
            scope.localNamespace = access.expected;
            const auto intentFor = [&](const std::uint8_t id) {
                const auto exported = fixture.owner->ExportVerified(fixture.Target(10), payload.size() + 128);
                REQUIRE(exported.HasValue());
                const auto &entry = exported.Value().entry.publication;
                const auto &bytes = *exported.Value().archive.bytes;
                return Application::CloudSaveMutationIntent{.mutation = Id<SaveCloudMutationId>(id),
                                                            .slot = entry.slot,
                                                            .generation = entry.generation,
                                                            .parent = exported.Value().parent,
                                                            .archive = entry.archiveContent,
                                                            .upload =
                                                                Application::CloudSaveUploadEvidence{ComputeSha256(bytes), bytes.size()}};
            };
            const auto intent = intentFor(40);
            const Tests::OwnedTestDirectory directory{"save-cloud-offline"};
            ReplayFiles files;
            const auto root = directory.Path() / "queue ü";
            const auto open = [&](const Application::CloudSaveMutationJournal &journal) {
                auto loaded = Queue::Open(files, root, journal, 2);
                REQUIRE(loaded.HasValue());
                return std::move(loaded).Value();
            };
            {
                auto backend = std::make_shared<Cloud::RoutingBackend>();
                const auto session = Cloud::Session();
                auto frontend = CloudFrontend(backend, session, payload.size() + 128);
                auto transport = BoundTransport(frontend, session, scope, access.expectedRevision);
                const auto journal = NativeJournal(directory, transport);
                REQUIRE(frontend.Close().HasValue());
                auto queue = open(journal);
                CHECK(Queue::Open(files, root, journal, 2).HasError());
                REQUIRE(queue.Enqueue(*fixture.owner, access, intent, 100, 5000, 2).HasValue());
                CHECK(queue.Begin(*fixture.owner, access, intent.mutation, 110).HasError());
                REQUIRE(queue.Records().size() == 1);
                CHECK(queue.Records().front().attempts == 0);
                CHECK(backend->TotalCalls() == 0);
            }
            auto backend = std::make_shared<Cloud::RoutingBackend>();
            const auto session = Cloud::Session({7}, {6});
            auto frontend = CloudFrontend(backend, session, payload.size() + 128);
            auto transport = BoundTransport(frontend, session, scope, access.expectedRevision);
            const auto journal = NativeJournal(directory, transport);
            SECTION("An identical retry neither extends expiry nor spends another attempt before it is due") {
                auto queue = open(journal);
                auto duplicate = queue.Enqueue(*fixture.owner, access, intent, 200, 9000, 8);
                REQUIRE(duplicate.HasValue());
                CHECK(duplicate.Value().expires == 5000);
                CHECK(duplicate.Value().maximumAttempts == 2);
                auto changed = intent;
                ++changed.upload->size;
                Cloud::RequireError(queue.Enqueue(*fixture.owner, access, changed, 200, 5000, 2), FileStorageErrors::Conflict);
                const auto first = queue.Begin(*fixture.owner, access, intent.mutation, 200);
                REQUIRE(first.HasValue());
                CHECK(first.Value().mutation.Intent() == intent);
                CHECK(queue.Retire(queue.Records().front()).HasError());
                const auto delayed = queue.Resolve(access, first.Value(), 210, Outcome::ProvenNotCommitted);
                REQUIRE(delayed.HasValue());
                const auto due = delayed.Value().due;
                CHECK(due > 210);
                CHECK(due < 5000);
                Cloud::RequireError(queue.Begin(*fixture.owner, access, intent.mutation, due - 1), SaveErrors::OperationInProgress);
                const auto second = queue.Begin(*fixture.owner, access, intent.mutation, due);
                REQUIRE(second.HasValue());
                CHECK(second.Value().number == 2);
                CHECK(second.Value().mutation.Intent() == intent);
                CHECK(queue.Resolve(access, first.Value(), due, Outcome::Confirmed).HasError());
                const auto terminal = queue.Resolve(access, second.Value(), due + 1, Outcome::ProvenNotCommitted);
                REQUIRE(terminal.HasValue());
                CHECK(terminal.Value().state == State::Failed);
                CHECK(queue.Begin(*fixture.owner, access, intent.mutation, due + 2).HasError());
                REQUIRE(queue.Retire(terminal.Value()).HasValue());
                CHECK(queue.Records().empty());
            }
            SECTION("An unrelated replacement revision cannot be replayed as a new slot precondition") {
                auto queue = open(journal);
                fixture.Import(10);
                auto successor = intentFor(41);
                const auto revision = Cloud::ProviderObjectRevision::Copy(std::array{std::byte{99}});
                REQUIRE(revision.HasValue());
                successor.revision = revision.Value();
                Cloud::RequireError(queue.Enqueue(*fixture.owner, access, successor, 200, 5000, 2), SaveErrors::CloudMetadataStale);
                CHECK(queue.Records().size() == 1);
                CHECK(backend->TotalCalls() == 0);
            }
            SECTION("Only durable provider evidence for the selected generation can retire an upload") {
                auto queue = open(journal);
                const auto attempt = queue.Begin(*fixture.owner, access, intent.mutation, 200);
                REQUIRE(attempt.HasValue());
                const auto &proof = attempt.Value().mutation;
                const auto confirm = [&] {
                    return queue.ConfirmUpload(*fixture.owner, access, attempt.Value(), 220);
                };
                const auto body = Cloud::CloudBlobOwnedBytes::Copy(payload);
                REQUIRE(body.HasValue());
                const auto sent = transport.DispatchMutation(100, proof, body.Value());
                REQUIRE(sent.HasValue());
                REQUIRE(backend->lastCloudWrite);
                const auto receipt =
                    ObserveWrite(*backend, sent.Value().Handle(), Cloud::TestSupport::CloudCommit(*backend->lastCloudWrite));
                Cloud::RequireError(confirm(), SaveErrors::CloudMetadataStale);
                REQUIRE(queue.Records().front().state == State::Reconciling);
                REQUIRE(transport.PublishUploadConfirmation(*fixture.owner, access, proof, sent.Value(), receipt).HasValue());
                SECTION("A local save between sidecar commit and queue finalization is never labeled clean") {
                    fixture.Import(10);
                    const auto latest = fixture.ExportBytes(10);
                    Cloud::RequireError(confirm(), SaveErrors::CloudMetadataStale);
                    CHECK(queue.Records().front().state == State::Reconciling);
                    const auto current = fixture.owner->ReadCloudRevision(access, scope);
                    REQUIRE(current.HasValue());
                    CHECK(current.Value().Metadata().records.front().state == SaveCloudGenerationState::Unknown);
                    CHECK_FALSE(current.Value().Metadata().records.front().lastConfirmed);
                    CHECK(fixture.ExportBytes(10) == latest);
                }
                SECTION("Queue replacement failure retries the durable checkpoint without redispatch") {
                    files.fault = ReplayFiles::Fault::Replace;
                    Cloud::RequireError(confirm(), FileStorageErrors::IoFailed);
                    CHECK(queue.Records().front().state == State::Reconciling);
                    files.fault = ReplayFiles::Fault::None;
                    fixture.Reopen();
                    const auto confirmed = confirm();
                    REQUIRE(confirmed.HasValue());
                    CHECK(confirmed.Value().state == State::Confirmed);
                    const auto duplicate = confirm();
                    REQUIRE(duplicate.HasValue());
                    CHECK(duplicate.Value() == confirmed.Value());
                    CHECK(fixture.ExportBytes(10) == payload);
                }
                CHECK(backend->TotalCalls() == 1);
            }
            SECTION("A new remote precondition blocks a previously queued conditional create") {
                auto queue = open(journal);
                const auto pair = fixture.owner->ReadCloudRevision(access, scope);
                REQUIRE(pair.HasValue());
                auto updated = pair.Value().Metadata();
                ++updated.revision;
                updated.records.front().object = Object();
                const auto changed = SaveCloudRevisionSnapshot::Create(pair.Value().Index(), scope, updated);
                REQUIRE(changed.HasValue());
                REQUIRE(fixture.owner->PublishCloudRevision(access, pair.Value(), changed.Value()).HasValue());
                Cloud::RequireError(queue.Begin(*fixture.owner, access, intent.mutation, 200), SaveErrors::CloudMetadataStale);
                CHECK(queue.Records().front().attempts == 0);
                CHECK(backend->TotalCalls() == 0);
            }
            SECTION("An explicit retained deletion is conditional and invalidated by restore") {
                auto queue = open(journal);
                fixture.Import(11);
                const auto removed = fixture.Target(11);
                const auto archive = fixture.owner->ExportVerified(removed, payload.size() + 128);
                REQUIRE(archive.HasValue());
                const auto revision = Cloud::ProviderObjectRevision::Copy(std::array{std::byte{99}});
                REQUIRE(revision.HasValue());
                const Application::CloudSaveMutationIntent deletion{.mutation = Id<SaveCloudMutationId>(45),
                                                                    .slot = removed.address.slot,
                                                                    .generation = *removed.generation,
                                                                    .archive = archive.Value().entry.publication.archiveContent,
                                                                    .revision = revision.Value()};
                Cloud::RequireError(queue.Enqueue(*fixture.owner, access, deletion, 150, 5000, 2), SaveErrors::SlotCommitGenerationStale);
                REQUIRE(fixture.owner->Execute({.kind = SaveSlotLifecycleKind::Delete, .source = removed}).HasValue());
                REQUIRE(queue.Enqueue(*fixture.owner, access, deletion, 200, 5000, 2).HasValue());
                REQUIRE(queue.Enqueue(*fixture.owner, access, deletion, 201, 6000, 3).HasValue());
                REQUIRE(queue.Records().size() == 2);
                if (GENERATE(false, true)) {
                    const auto restore = fixture.Target(11, true);
                    REQUIRE(fixture.owner->Execute({.kind = SaveSlotLifecycleKind::RestoreDeleted, .source = restore}).HasValue());
                    Cloud::RequireError(queue.Begin(*fixture.owner, access, deletion.mutation, 210), SaveErrors::SlotCommitGenerationStale);
                    CHECK(backend->TotalCalls() == 0);
                } else {
                    const auto attempt = queue.Begin(*fixture.owner, access, deletion.mutation, 210);
                    REQUIRE(attempt.HasValue());
                    Cloud::RequireError(queue.Resolve(access, attempt.Value(), 210, Outcome::Confirmed),
                                        SaveErrors::OperationTransitionInvalid);
                    const auto dispatch = [&](const std::uint64_t now) {
                        return queue.DispatchDeletion(*fixture.owner, access, attempt.Value(), now, 102);
                    };
                    SECTION("Restoring after Begin revokes consent before the remote CAS") {
                        const auto restore = fixture.Target(11, true);
                        REQUIRE(fixture.owner->Execute({.kind = SaveSlotLifecycleKind::RestoreDeleted, .source = restore}).HasValue());
                        Cloud::RequireError(dispatch(211), SaveErrors::SlotCommitGenerationStale);
                        CHECK(backend->TotalCalls() == 0);
                    }
                    SECTION("Expired intent cannot submit a late provider request") {
                        Cloud::RequireError(dispatch(5000), SaveErrors::OperationDeadlineExceeded);
                        CHECK(backend->TotalCalls() == 0);
                    }
                    SECTION("Terminal evidence is mandatory and tied to the exact mutation") {
                        const auto issued = dispatch(211);
                        REQUIRE(issued.HasValue());
                        REQUIRE(backend->lastCloudDelete);
                        const auto &sent = *backend->lastCloudDelete;
                        CHECK(sent.expectedRevision == revision.Value());
                        CHECK(queue.Begin(*fixture.owner, access, deletion.mutation, 211).HasError());
                        CHECK(backend->TotalCalls() == 1);
                        const auto &handle = issued.Value().Request().Handle();
                        Cloud::CloudMutationResult receipt{sent.subject, sent.subject.SessionGeneration(), sent.key, sent.mutation, {}};
                        SECTION("Provider absence and delete-edit contention cannot confirm a tombstone") {
                            const auto &reason =
                                GENERATE(false, true) ? Cloud::CloudObjectErrors::NotFound : Cloud::CloudObjectErrors::PreconditionFailed;
                            REQUIRE(backend->requests.MarkRunning(handle).HasValue());
                            REQUIRE(backend->requests.CompleteFailure(handle, MakeError(reason)).HasValue());
                            const auto observation = backend->requests.Query(handle);
                            REQUIRE(observation.HasValue());
                            Cloud::RequireError(queue.ConfirmDeletion(access, issued.Value(), observation.Value(), 212), reason);
                            CHECK(queue.Records().back().state == State::Reconciling);
                        }
                        SECTION("A different mutation ID cannot acknowledge this delete") {
                            receipt.mutation.bytes.back() ^= std::byte{1};
                            const auto observation = ObserveWrite(*backend, handle, receipt);
                            Cloud::RequireError(queue.ConfirmDeletion(access, issued.Value(), observation, 212),
                                                Cloud::CloudObjectErrors::StaleSession);
                            CHECK(queue.Records().back().state == State::Reconciling);
                        }
                        SECTION("Idempotent confirmation survives reopen without erasing a restored save") {
                            const auto restore = fixture.Target(11, true);
                            REQUIRE(fixture.owner->Execute({.kind = SaveSlotLifecycleKind::RestoreDeleted, .source = restore}).HasValue());
                            const auto restored = fixture.ExportBytes(11);
                            const auto observation = ObserveWrite(*backend, handle, receipt);
                            const auto confirmed = queue.ConfirmDeletion(access, issued.Value(), observation, 212);
                            REQUIRE(confirmed.HasValue());
                            CHECK(confirmed.Value().state == State::Confirmed);
                            const auto duplicate = queue.ConfirmDeletion(access, issued.Value(), observation, 213);
                            REQUIRE(duplicate.HasValue());
                            CHECK(duplicate.Value() == confirmed.Value());
                            CHECK(dispatch(214).HasError());
                            CHECK(backend->TotalCalls() == 1);
                            {
                                auto closed = std::move(queue);
                            }
                            auto reopened = open(journal);
                            REQUIRE(reopened.Records().back() == confirmed.Value());
                            Cloud::RequireError(reopened.Retire(confirmed.Value(), 4999), SaveErrors::OperationTransitionInvalid);
                            REQUIRE(reopened.Retire(confirmed.Value(), 5000).HasValue());
                            CHECK(fixture.ExportBytes(11) == restored);
                        }
                    }
                }
            }
            SECTION("A partial write, cancellation or failed replace retires only this attempt's staging") {
                using Fault = ReplayFiles::Fault;
                files.fault = GENERATE(Fault::Write, Fault::Cancel, Fault::Replace, Fault::Sync, Fault::Allocation);
                const bool committed = files.fault == Fault::Sync;
                {
                    auto queue = open(journal);
                    const auto result = queue.Begin(*fixture.owner, access, intent.mutation, 200, files.stop.Token());
                    REQUIRE(result.HasError());
                    if (committed)
                        Cloud::RequireError(result, SaveErrors::SlotCommitOutcomeUnknown);
                    if (files.fault == Fault::Allocation)
                        Cloud::RequireError(result, SaveErrors::CloudMetadataAllocationFailed);
                    if (files.fault == Fault::Cancel)
                        Cloud::RequireError(result, SaveErrors::OperationCancelled);
                }
                for (const auto &entry : std::filesystem::directory_iterator(root))
                    CHECK(entry.path().extension() != ".pending");
                const auto resumed = open(journal);
                REQUIRE(resumed.Records().size() == 1);
                CHECK(resumed.Records().front().state == (committed ? State::Reconciling : State::Pending));
                CHECK(backend->TotalCalls() == 0);
                CHECK(fixture.Index().entries == before.entries);
            }
            SECTION("Expiry is durable and never reported as a successful upload") {
                {
                    auto queue = open(journal);
                    Cloud::RequireError(queue.Begin(*fixture.owner, access, intent.mutation, 5000), SaveErrors::OperationDeadlineExceeded);
                }
                auto resumed = open(journal);
                REQUIRE(resumed.Records().size() == 1);
                CHECK(resumed.Records().front().state == State::Expired);
                CHECK(resumed.Begin(*fixture.owner, access, intent.mutation, 110).HasError());
            }
            SECTION("An interrupted attempt remains unresolved across restart, including after expiry") {
                {
                    auto queue = open(journal);
                    const auto first = queue.Begin(*fixture.owner, access, intent.mutation, 500);
                    REQUIRE(first.HasValue());
                    const auto body = Cloud::CloudBlobOwnedBytes::Copy(payload);
                    REQUIRE(body.HasValue());
                    const auto sent = transport.DispatchMutation(100, first.Value().mutation, body.Value());
                    REQUIRE(sent.HasValue());
                    REQUIRE(backend->lastCloudWrite);
                    CHECK(backend->lastCloudWrite->subject == *session.Subject());
                }
                auto resumed = open(journal);
                REQUIRE(resumed.Records().size() == 1);
                CHECK(resumed.Records().front().state == State::Reconciling);
                CHECK(resumed.Begin(*fixture.owner, access, intent.mutation, 9000).HasError());
                const auto recovered = journal.Load(intent.mutation);
                REQUIRE(recovered.HasValue());
                REQUIRE(recovered.Value());
                const Application::CloudSaveReplayAttempt attempt{*recovered.Value(), resumed.Records().front().attempts};
                CHECK(resumed.Resolve(access, attempt, 9000, Outcome::Unknown).Value().state == State::Reconciling);
                Cloud::RequireError(resumed.Resolve(access, attempt, 9001, Outcome::Confirmed), SaveErrors::OperationTransitionInvalid);
                CHECK(resumed.Records().front().state == State::Reconciling);
                Cloud::RequireError(resumed.ConfirmUpload(*fixture.owner, access, attempt, 9001), SaveErrors::CloudMetadataStale);
                const auto probe = transport.ProbeUpload(101, attempt.mutation);
                REQUIRE(probe.HasValue());
                const auto &handle = probe.Value().Request().Handle();
                REQUIRE(backend->requests.MarkRunning(handle).HasValue());
                const auto &write = *backend->lastCloudWrite;
                const auto head = *Cloud::TestSupport::CloudCommit(write).committedObject;
                REQUIRE(
                    backend->requests
                        .CompleteSuccess(handle.Id(), handle.Generation(),
                                         Cloud::CloudBlobReadResult{write.subject, write.subject.SessionGeneration(), head, write.bytes})
                        .HasValue());
                const auto snapshot = backend->requests.Query(handle);
                REQUIRE(snapshot.HasValue());
                const auto recovery = transport.ReconcileUpload(*fixture.owner, access, probe.Value(), snapshot.Value());
                REQUIRE(recovery.HasValue());
                REQUIRE_FALSE(recovery.Value().retry);
                const auto confirmed = resumed.ConfirmUpload(*fixture.owner, access, attempt, 9002);
                REQUIRE(confirmed.HasValue());
                CHECK(confirmed.Value().state == State::Confirmed);
                CHECK(resumed.Begin(*fixture.owner, access, intent.mutation, 9002).HasError());
                CHECK(backend->TotalCalls() == 2);
            }
            SECTION("Another account and a stale namespace cannot take pending work") {
                auto foreign = scope;
                foreign.account = Id<SaveCloudAccountId>(22);
                auto alternate = BoundTransport(frontend, session, foreign, access.expectedRevision);
                const auto other = NativeJournal(directory, alternate);
                auto empty = open(other);
                CHECK(empty.Records().empty());
                CHECK(empty.Begin(*fixture.owner, access, intent.mutation, 200).HasError());
                auto queue = open(journal);
                auto stale = access;
                ++stale.expectedRevision;
                Cloud::RequireError(queue.Begin(*fixture.owner, stale, intent.mutation, 200), SaveErrors::NamespaceStale);
                CHECK(backend->TotalCalls() == 0);
            }
            SECTION("Only an exact successor supersedes an obsolete pending generation") {
                auto queue = open(journal);
                fixture.Import(10);
                const auto successor = intentFor(41);
                Cloud::RequireError(queue.Begin(*fixture.owner, access, intent.mutation, 200), SaveErrors::SlotCommitGenerationStale);
                REQUIRE(queue.Enqueue(*fixture.owner, access, successor, 200, 6000, 3).HasValue());
                REQUIRE(queue.Records().size() == 2);
                CHECK(queue.Records().front().state == State::Superseded);
                CHECK(queue.Begin(*fixture.owner, access, intent.mutation, 201).HasError());
                fixture.Import(10);
                Cloud::RequireError(queue.Enqueue(*fixture.owner, access, intentFor(42), 202, 7000, 2),
                                    SaveErrors::CloudMetadataLimitExceeded);
                CHECK(backend->TotalCalls() == 0);
            }
            SECTION("Permanent errors cannot resume after restart") {
                {
                    auto queue = open(journal);
                    const auto attempt = queue.Begin(*fixture.owner, access, intent.mutation, 200);
                    REQUIRE(attempt.HasValue());
                    REQUIRE(queue.Resolve(access, attempt.Value(), 201, Outcome::PermanentFailure).HasValue());
                }
                auto resumed = open(journal);
                CHECK(resumed.Records().front().state == State::Failed);
                CHECK(resumed.Begin(*fixture.owner, access, intent.mutation, 300).HasError());
            }
            SECTION("Damaged index and journal bytes cannot affect local Save") {
                const bool index = GENERATE(false, true);
                std::filesystem::path file;
                for (const auto &entry : std::filesystem::recursive_directory_iterator(directory.Path()))
                    if (entry.path().extension() == (index ? ".queue" : ".intent"))
                        file = entry.path();
                REQUIRE_FALSE(file.empty());
                auto bytes = SaveSlotLifecycleTest::DiskBytes(file);
                REQUIRE_FALSE(bytes.empty());
                bytes.back() ^= std::byte{1};
                SaveSlotLifecycleTest::WriteBytes(file, bytes);
                if (index)
                    Cloud::RequireError(Queue::Open(files, root, journal, 2), SaveErrors::CloudMetadataInvalid);
                else {
                    auto queue = open(journal);
                    Cloud::RequireError(queue.Begin(*fixture.owner, access, intent.mutation, 200), SaveErrors::CloudMetadataInvalid);
                }
                CHECK(backend->TotalCalls() == 0);
                CHECK(fixture.Index().entries == before.entries);
                CHECK(fixture.ExportBytes(10) == payload);
            }
        }

        TEST_CASE("The durable Save journal replays the same mutation after rebinding", "[unit][save][cloud-transport][journal]") {
            const Tests::OwnedTestDirectory directory{"save-cloud-replay"};
            auto backend = std::make_shared<Cloud::RoutingBackend>();
            const auto session = Cloud::Session();
            auto frontend = CloudFrontend(backend, session);
            auto transport = BoundTransport(frontend, session);
            const auto request = Cloud::TestSupport::CloudWrite();
            auto intent = UploadIntent(request);
            intent.revision = Cloud::TestSupport::CloudCommit(request).committedObject->revision;
            const auto previous = [&] {
                const auto journal = NativeJournal(directory, transport);
                auto stored = journal.Store(intent);
                REQUIRE(stored.HasValue());
                REQUIRE(journal.Store(intent).HasValue());
                auto changed = intent;
                changed.generation = Id<SlotGenerationId>(9);
                Cloud::RequireError(journal.Store(changed), FileStorageErrors::Conflict);
                const auto sent = transport.DispatchMutation(20, stored.Value(), request.bytes);
                REQUIRE(sent.HasValue());
                return std::move(stored).Value();
            }();
            REQUIRE(backend->lastCloudWrite);
            auto original = *backend->lastCloudWrite;

            const auto resumedSession = Cloud::Session({7}, {6});
            auto resumedBackend = std::make_shared<Cloud::RoutingBackend>();
            auto resumedFrontend = CloudFrontend(resumedBackend, resumedSession);
            auto newSession = BoundTransport(resumedFrontend, resumedSession);
            Cloud::RequireError(newSession.DispatchMutation(21, previous, request.bytes), SaveErrors::CloudMetadataStale);
            CHECK(resumedBackend->TotalCalls() == 0);
            auto resumed = BoundTransport(resumedFrontend, resumedSession, Scope(), 2);
            Cloud::RequireError(resumed.DispatchMutation(21, previous, request.bytes), SaveErrors::CloudMetadataStale);
            CHECK(resumedBackend->TotalCalls() == 0);
            const auto reopened = NativeJournal(directory, resumed);
            const auto recovered = reopened.Load(intent.mutation);
            REQUIRE(recovered.HasValue());
            REQUIRE(recovered.Value());
            const auto &restored = recovered.Value()->Intent();
            CHECK(restored.generation == intent.generation);
            CHECK(restored.parent == intent.parent);
            CHECK(restored.archive == intent.archive);
            const auto retried = resumed.DispatchMutation(21, *recovered.Value(), request.bytes);
            REQUIRE(retried.HasValue());
            REQUIRE(resumedBackend->lastCloudWrite);
            const auto &retry = *resumedBackend->lastCloudWrite;
            CHECK(retried.Value().Operation() == 21);
            CHECK(retry.subject == *resumedSession.Subject());
            original.subject = *resumedSession.Subject();
            CHECK(Cloud::SameCloudWriteIntent(retry, original));
        }

        TEST_CASE("Save mutation dispatch rejects mismatched scope, body and damaged journal evidence",
                  "[unit][save][cloud-transport][journal]") {
            const Tests::OwnedTestDirectory directory{"save-cloud-evidence"};
            auto backend = std::make_shared<Cloud::RoutingBackend>();
            const auto session = Cloud::Session();
            auto frontend = CloudFrontend(backend, session);
            auto transport = BoundTransport(frontend, session);
            const auto journal = NativeJournal(directory, transport);
            const auto request = Cloud::TestSupport::CloudWrite();
            auto intent = UploadIntent(request);
            const auto stored = journal.Store(intent);
            REQUIRE(stored.HasValue());

            SECTION("A different account cannot resume or dispatch this mutation") {
                auto other = BoundTransport(frontend, session, Scope(4, 5, 8));
                const auto otherJournal = NativeJournal(directory, other);
                const auto foreign = otherJournal.Load(intent.mutation);
                REQUIRE(foreign.HasValue());
                CHECK_FALSE(foreign.Value());
                Cloud::RequireError(other.DispatchMutation(1, stored.Value(), request.bytes), SaveErrors::CloudMetadataStale);
            }
            SECTION("An archive with changed contents or size never reaches the provider") {
                const auto changed = Cloud::CloudBlobOwnedBytes::Copy(std::array{std::byte{43}});
                REQUIRE(changed.HasValue());
                Cloud::RequireError(transport.DispatchMutation(1, stored.Value(), changed.Value()),
                                    Cloud::CloudObjectErrors::IntegrityMismatch);
                Cloud::RequireError(transport.DispatchMutation(1, stored.Value(), Cloud::CloudBlobOwnedBytes{}),
                                    Cloud::CloudObjectErrors::IntegrityMismatch);
                Cloud::RequireError(transport.DispatchMutation(1, stored.Value()), Cloud::CloudObjectErrors::InvalidRequest);
            }
            SECTION("Truncated records do not issue a dispatch proof") {
                std::filesystem::path record;
                for (const auto &entry : std::filesystem::recursive_directory_iterator(directory.Path() / "save-cloud")) {
                    if (entry.path().extension() == ".intent")
                        record = entry.path();
                }
                REQUIRE_FALSE(record.empty());
                std::filesystem::resize_file(record, 1);
                Cloud::RequireError(journal.Load(intent.mutation), SaveErrors::CloudMetadataInvalid);
            }
            SECTION("Malformed or cancelled writes leave their mutation unrecorded") {
                intent.mutation = Id<SaveCloudMutationId>(20);
                intent.upload.reset();
                Cloud::RequireError(journal.Store(intent), SaveErrors::CloudMetadataInvalid);
                intent.upload = Application::CloudSaveUploadEvidence{request.expectedDigest, request.bytes.Bytes().size()};
                CancellationSource cancelled;
                cancelled.RequestCancellation();
                CHECK(journal.Store(intent, cancelled.Token()).HasError());
                const auto absent = journal.Load(intent.mutation);
                REQUIRE(absent.HasValue());
                CHECK_FALSE(absent.Value());
            }
            CHECK(backend->TotalCalls() == 0);
        }

        TEST_CASE("Verified cloud upload can only confirm its exact selected local generation", "[unit][save][cloud-transport][staging]") {
            SaveSlotLifecycleTest::Fixture fixture;
            const auto replaced = fixture.Import(10);
            fixture.Import(11);
            REQUIRE(fixture.owner->Execute(fixture.Copy(11, 10)).HasValue());
            const auto target = fixture.Target(10);
            const auto payload = fixture.ExportBytes(10);
            auto scope = Scope();
            scope.localNamespace = target.address.namespaceAccess.expected;
            auto backend = std::make_shared<Cloud::RoutingBackend>();
            const auto session = Cloud::Session();
            auto frontend = CloudFrontend(backend, session, payload.size());
            auto transport = BoundTransport(frontend, session, scope, fixture.Access().expectedRevision);
            const Tests::OwnedTestDirectory directory{"save-cloud-stage"};
            const auto journal = NativeJournal(directory, transport);
            const auto mutation = Id<SaveCloudMutationId>(44);
            CHECK(Application::StageCloudSaveUpload(*fixture.owner, journal, target, mutation, {}, payload.size() - 1).HasError());
            const auto absent = journal.Load(mutation);
            REQUIRE(absent.HasValue());
            CHECK_FALSE(absent.Value());
            auto staged = Application::StageCloudSaveUpload(*fixture.owner, journal, target, mutation, {}, payload.size());
            REQUIRE(staged.HasValue());
            CHECK(std::ranges::equal(staged.Value().bytes.Bytes(), payload));
            CHECK(staged.Value().mutation.Intent().generation == target.generation);
            CHECK(staged.Value().mutation.Intent().parent == replaced.entry->publication.generation);
            CHECK(backend->TotalCalls() == 0);
            const auto originalIndex = fixture.Index();
            backend->cloudWriteFailure = MakeError(Cloud::CloudObjectErrors::QuotaExceeded);
            Cloud::RequireError(transport.DispatchMutation(2, staged.Value().mutation, staged.Value().bytes),
                                Cloud::CloudObjectErrors::QuotaExceeded);
            CHECK(fixture.Index().entries == originalIndex.entries);
            backend->cloudWriteFailure.reset();
            const auto request = transport.DispatchMutation(3, staged.Value().mutation, staged.Value().bytes);
            REQUIRE(request.HasValue());
            REQUIRE(backend->lastCloudWrite);
            const auto completion = Cloud::TestSupport::CloudCommit(*backend->lastCloudWrite);
            const auto observed = ObserveWrite(*backend, request.Value().Handle(), completion);

            auto foreignBackend = std::make_shared<Cloud::RoutingBackend>();
            auto foreignFrontend = CloudFrontend(foreignBackend, session, payload.size());
            const auto foreignTransport = BoundTransport(foreignFrontend, session, scope, fixture.Access().expectedRevision);
            const auto other = foreignTransport.DispatchMutation(3, staged.Value().mutation, staged.Value().bytes);
            REQUIRE(other.HasValue());
            CHECK(other.Value().Handle().Id() == observed.id);
            CHECK(other.Value().Handle().Generation() == observed.generation);
            Cloud::RequireError(foreignTransport.PublishUploadConfirmation(*fixture.owner, fixture.Access(), staged.Value().mutation,
                                                                           other.Value(), observed),
                                Cloud::RequestErrors::Stale);

            // The portable remote key deliberately excludes the installation-local user identity.
            auto otherUser = scope;
            std::get<UserProfileOwner>(otherUser.localNamespace.owner).user = Id<LocalUserStorageId>(9);
            auto sibling = BoundTransport(frontend, session, otherUser, fixture.Access().expectedRevision);
            const auto siblingJournal = NativeJournal(directory, sibling);
            const auto siblingMutation = siblingJournal.Store(staged.Value().mutation.Intent());
            REQUIRE(siblingMutation.HasValue());
            const auto siblingRequest = sibling.DispatchMutation(3, siblingMutation.Value(), staged.Value().bytes);
            REQUIRE(siblingRequest.HasValue());
            REQUIRE(backend->lastCloudWrite->key == completion.key);
            const auto siblingResult = ObserveWrite(*backend, siblingRequest.Value().Handle(), completion);
            Cloud::RequireError(transport.PublishUploadConfirmation(*fixture.owner, fixture.Access(), staged.Value().mutation,
                                                                    siblingRequest.Value(), siblingResult),
                                SaveErrors::NamespaceStale);
            CHECK(fixture.Index().revision == originalIndex.revision);

            const auto index = fixture.Index();
            const auto current = SaveCloudRevisionSnapshot::Create(index, scope, Metadata(index, scope));
            REQUIRE(current.HasValue());
            const auto confirmed = transport.ConfirmUpload(staged.Value().mutation, completion, current.Value());
            REQUIRE(confirmed.HasValue());
            CHECK(confirmed.Value().Metadata().records.front().state == SaveCloudGenerationState::Clean);
            CHECK(confirmed.Value().Metadata().records.front().lastConfirmed == mutation);
            CHECK(confirmed.Value().Metadata().records.back() == current.Value().Metadata().records.back());
            const auto duplicate = transport.ConfirmUpload(staged.Value().mutation, completion, confirmed.Value());
            REQUIRE(duplicate.HasValue());
            CHECK(duplicate.Value().Metadata().revision == confirmed.Value().Metadata().revision);
            REQUIRE(
                transport.PublishUploadConfirmation(*fixture.owner, fixture.Access(), staged.Value().mutation, request.Value(), observed)
                    .HasValue());
            fixture.Reopen();
            const auto durable = fixture.owner->ReadCloudRevision(fixture.Access(), scope);
            REQUIRE(durable.HasValue());
            CHECK(durable.Value().Metadata() == confirmed.Value().Metadata());
            REQUIRE(
                transport.PublishUploadConfirmation(*fixture.owner, fixture.Access(), staged.Value().mutation, request.Value(), observed)
                    .HasValue());

            auto superseding = confirmed.Value().Metadata();
            superseding.records.front().lastConfirmed = Id<SaveCloudMutationId>(45);
            superseding.records.front().object->revision = std::vector{std::byte{8}};
            const auto superseded = SaveCloudRevisionSnapshot::Create(index, scope, std::move(superseding));
            REQUIRE(superseded.HasValue());
            Cloud::RequireError(transport.ConfirmUpload(staged.Value().mutation, completion, superseded.Value()),
                                SaveErrors::CloudMetadataStale);

            auto altered = completion;
            altered.committedObject->sizeBytes += 1;
            Cloud::RequireError(transport.ConfirmUpload(staged.Value().mutation, altered, current.Value()),
                                Cloud::CloudObjectErrors::InvalidProviderResponse);
            REQUIRE(fixture.owner->Execute(fixture.Copy(11, 10)).HasValue());
            const auto advanced = fixture.Index();
            const auto fresh = SaveCloudRevisionSnapshot::Create(advanced, scope, Metadata(advanced, scope));
            REQUIRE(fresh.HasValue());
            Cloud::RequireError(transport.ConfirmUpload(staged.Value().mutation, completion, fresh.Value()),
                                SaveErrors::CloudMetadataStale);
            Cloud::RequireError(transport.PublishUploadConfirmation(*fixture.owner, fixture.Access(), staged.Value().mutation,
                                                                    request.Value(), observed),
                                SaveErrors::CloudMetadataStale);
            CHECK(fixture.Index().entries == advanced.entries);
            REQUIRE(frontend.Close().HasValue());
            Cloud::RequireError(transport.ConfirmUpload(staged.Value().mutation, completion, current.Value()),
                                SaveErrors::CloudMetadataStale);
        }

        TEST_CASE("Uncertain uploads recover from the exact bounded provider read", "[unit][save][cloud-transport][recovery]") {
            SaveSlotLifecycleTest::Fixture fixture;
            fixture.Import(10);
            fixture.Import(11);
            const auto target = fixture.Target(10);
            const auto payload = fixture.ExportBytes(10);
            auto scope = Scope();
            scope.localNamespace = fixture.Access().expected;
            auto backend = std::make_shared<Cloud::RoutingBackend>();
            const auto session = Cloud::Session();
            auto frontend = CloudFrontend(backend, session, payload.size());
            auto transport = BoundTransport(frontend, session, scope, fixture.Access().expectedRevision);
            const Tests::OwnedTestDirectory directory{"save-cloud-recovery"};
            const auto journal = NativeJournal(directory, transport);
            const auto staged =
                Application::StageCloudSaveUpload(*fixture.owner, journal, target, Id<SaveCloudMutationId>(44), {}, payload.size());
            REQUIRE(staged.HasValue());
            REQUIRE(transport.DispatchMutation(2, staged.Value().mutation, staged.Value().bytes).HasValue());
            REQUIRE(backend->lastCloudWrite);
            const auto write = *backend->lastCloudWrite;
            const auto probe = transport.ProbeUpload(2, staged.Value().mutation);
            REQUIRE(probe.HasValue());
            const auto &handle = probe.Value().Request().Handle();
            REQUIRE(backend->lastCloudRead);
            CHECK(backend->lastCloudRead->key == write.key);
            CHECK(backend->lastCloudRead->maximumBytes == payload.size());
            const auto before = fixture.owner->ReadCloudRevision(fixture.Access(), scope);
            REQUIRE(before.HasValue());
            REQUIRE(backend->requests.MarkRunning(handle).HasValue());

            const auto recover = [&](const CancellationToken &cancellation = CancellationToken{}) {
                const auto snapshot = backend->requests.Query(handle);
                REQUIRE(snapshot.HasValue());
                return transport.ReconcileUpload(*fixture.owner, fixture.Access(), probe.Value(), snapshot.Value(), cancellation);
            };

            SECTION("A commit survives loss of the write response and restart of local storage") {
                auto head = *Cloud::TestSupport::CloudCommit(write).committedObject;
                head.transportDigest.reset();
                REQUIRE(
                    backend->requests
                        .CompleteSuccess(handle.Id(), handle.Generation(),
                                         Cloud::CloudBlobReadResult{write.subject, write.subject.SessionGeneration(), head, write.bytes})
                        .HasValue());
                bool confirmed{};
                auto subscription = transport.OnComplete(probe.Value().Request(), [&](const OperationId operation, const auto &snapshot) {
                    CHECK(operation == 2);
                    const auto result = transport.ReconcileUpload(*fixture.owner, fixture.Access(), probe.Value(), snapshot);
                    REQUIRE(result.HasValue());
                    confirmed = !result.Value().retry;
                });
                REQUIRE(subscription.HasValue());
                CHECK_FALSE(confirmed);
                CHECK(backend->requests.DispatchCompletions() == 1);
                CHECK(confirmed);
                fixture.Reopen();
                const auto stored = fixture.owner->ReadCloudRevision(fixture.Access(), scope);
                REQUIRE(stored.HasValue());
                CHECK(stored.Value().Metadata().records.front().lastConfirmed == staged.Value().mutation.Intent().mutation);
                CHECK(stored.Value().Metadata().records.front().state == SaveCloudGenerationState::Clean);
                CHECK(stored.Value().Index().entries == before.Value().Index().entries);
                const auto repeated = recover();
                REQUIRE(repeated.HasValue());
                CHECK_FALSE(repeated.Value().retry);
                CHECK(fixture.owner->ReadCloudRevision(fixture.Access(), scope).Value().Metadata() == stored.Value().Metadata());
            }
            SECTION("Reconnect probes can recognize a commit but cannot retry without current write capability") {
                const auto nextSession = Cloud::Session({7}, {6});
                enum class Reconnect {
                    ReadOnlyMissing,
                    ReadOnlyConfirmed,
                    ReducedCapacity
                };
                const auto condition = GENERATE(Reconnect::ReadOnlyMissing, Reconnect::ReadOnlyConfirmed, Reconnect::ReducedCapacity);
                const bool reduced = condition == Reconnect::ReducedCapacity;
                const auto limit = payload.size() - static_cast<std::size_t>(reduced);
                const Cloud::CloudMutationCapability readOnly{.maxNamespaceBytes = limit,
                                                              .maxObjectCount = 16,
                                                              .maxConcurrentMutations = 1};
                auto nextBackend = std::make_shared<Cloud::RoutingBackend>();
                auto nextFrontend = CloudFrontend(nextBackend, nextSession, limit, reduced ? Cloud::MutationFacts() : readOnly);
                auto next = BoundTransport(nextFrontend, nextSession, scope, fixture.Access().expectedRevision);
                const auto reopened = NativeJournal(directory, next);
                const auto proof = reopened.Load(staged.Value().mutation.Intent().mutation);
                REQUIRE(proof.HasValue());
                REQUIRE(proof.Value());
                const auto check = next.ProbeUpload(3, *proof.Value());
                REQUIRE(check.HasValue());
                const auto &fresh = check.Value().Request().Handle();
                REQUIRE(nextBackend->requests.MarkRunning(fresh).HasValue());
                const bool found = condition == Reconnect::ReadOnlyConfirmed;
                if (found) {
                    const auto head = *Cloud::TestSupport::CloudCommit(write).committedObject;
                    const auto subject = *nextSession.Subject();
                    REQUIRE(nextBackend->requests
                                .CompleteSuccess(fresh.Id(), fresh.Generation(),
                                                 Cloud::CloudBlobReadResult{subject, subject.SessionGeneration(), head, write.bytes})
                                .HasValue());
                } else {
                    REQUIRE(nextBackend->requests.CompleteFailure(fresh, MakeError(Cloud::CloudObjectErrors::NotFound)).HasValue());
                }
                const auto observed = nextBackend->requests.Query(fresh);
                REQUIRE(observed.HasValue());
                std::size_t accesses{};
                fixture.host.onBinding = [&] {
                    ++accesses;
                    return Result<void>::Success();
                };
                const auto recovered = next.ReconcileUpload(*fixture.owner, fixture.Access(), check.Value(), observed.Value());
                if (found) {
                    REQUIRE(recovered.HasValue());
                    CHECK_FALSE(recovered.Value().retry);
                    const auto state = fixture.owner->ReadCloudRevision(fixture.Access(), scope);
                    REQUIRE(state.HasValue());
                    CHECK(state.Value().Metadata().records.front().lastConfirmed == proof.Value()->Intent().mutation);
                } else {
                    Cloud::RequireError(recovered, reduced ? Cloud::CloudObjectErrors::PayloadTooLarge
                                                           : Cloud::CloudObjectErrors::UnsupportedCapability);
                    CHECK(accesses == 0);
                    CHECK(fixture.owner->ReadCloudRevision(fixture.Access(), scope).Value().Metadata() == before.Value().Metadata());
                }
                CHECK_FALSE(nextBackend->lastCloudWrite);
                CHECK_FALSE(nextBackend->lastCloudDelete);
                CHECK(fixture.ExportBytes(10) == payload);
            }
            SECTION("Only exact absence permits retry of the original conditional create") {
                REQUIRE(backend->requests.CompleteFailure(handle, MakeError(Cloud::CloudObjectErrors::NotFound)).HasValue());
                fixture.Reopen();
                CancellationSource stop;
                stop.RequestCancellation();
                Cloud::RequireError(recover(stop.Token()), SaveErrors::OperationCancelled);
                const auto recovered = recover();
                REQUIRE(recovered.HasValue());
                REQUIRE(recovered.Value().retry);
                const auto &retry = *recovered.Value().retry;
                CHECK(retry.mutation.Intent().mutation == staged.Value().mutation.Intent().mutation);
                CHECK(std::ranges::equal(retry.bytes.Bytes(), payload));
                CHECK(fixture.owner->ReadCloudRevision(fixture.Access(), scope).Value().Metadata() == before.Value().Metadata());
                REQUIRE(transport.DispatchMutation(probe.Value().Request().Operation(), retry.mutation, retry.bytes).HasValue());
                CHECK(backend->lastCloudWrite->mutation == write.mutation);
                CHECK(std::holds_alternative<Cloud::CloudCreateIfAbsent>(backend->lastCloudWrite->precondition));
                REQUIRE(fixture.owner->Execute(fixture.Copy(11, 10)).HasValue());
                Cloud::RequireError(recover(), SaveErrors::CloudMetadataStale);
            }
            SECTION("An unrelated request's missing result cannot permit a retry") {
                const auto unrelated = transport.Read(4, staged.Value().mutation.Intent().slot, payload.size());
                REQUIRE(unrelated.HasValue());
                const auto &other = unrelated.Value().Handle();
                REQUIRE(backend->requests.MarkRunning(other).HasValue());
                REQUIRE(backend->requests.CompleteFailure(other, MakeError(Cloud::CloudObjectErrors::NotFound)).HasValue());
                const auto snapshot = backend->requests.Query(other);
                REQUIRE(snapshot.HasValue());
                Cloud::RequireError(transport.ReconcileUpload(*fixture.owner, fixture.Access(), probe.Value(), snapshot.Value()),
                                    Cloud::RequestErrors::Stale);
            }
            SECTION("A different complete object is a normal remote conflict") {
                auto otherBytes = payload;
                otherBytes.front() ^= std::byte{1};
                auto bytes = Cloud::CloudBlobOwnedBytes::Copy(otherBytes);
                REQUIRE(bytes.HasValue());
                auto head = *Cloud::TestSupport::CloudCommit(write).committedObject;
                head.transportDigest = ComputeSha256(otherBytes);
                REQUIRE(
                    backend->requests
                        .CompleteSuccess(handle.Id(), handle.Generation(),
                                         Cloud::CloudBlobReadResult{write.subject, write.subject.SessionGeneration(), head, bytes.Value()})
                        .HasValue());
                Cloud::RequireError(recover(), Cloud::CloudObjectErrors::PreconditionFailed);
                CHECK(fixture.owner->ReadCloudRevision(fixture.Access(), scope).Value().Metadata() == before.Value().Metadata());
            }
            SECTION("An incomplete or failed read leaves the outcome unknown") {
                Cloud::RequireError(recover(), Cloud::CloudObjectErrors::InvalidRequest);
                REQUIRE(backend->requests.CompleteFailure(handle, MakeError(Cloud::CloudObjectErrors::PartialTransfer)).HasValue());
                Cloud::RequireError(recover(), Cloud::CloudObjectErrors::PartialTransfer);
                CHECK(fixture.owner->ReadCloudRevision(fixture.Access(), scope).Value().Metadata() == before.Value().Metadata());
            }
        }

        TEST_CASE("An uncertain replacement does not confirm the original remote revision", "[unit][save][cloud-transport][recovery]") {
            SaveSlotLifecycleTest::Fixture fixture;
            fixture.Import(10);
            const auto target = fixture.Target(10);
            const auto payload = fixture.ExportBytes(10);
            auto scope = Scope();
            scope.localNamespace = fixture.Access().expected;
            auto backend = std::make_shared<Cloud::RoutingBackend>();
            const auto session = Cloud::Session();
            auto frontend = CloudFrontend(backend, session, payload.size());
            auto transport = BoundTransport(frontend, session, scope, fixture.Access().expectedRevision);
            const Tests::OwnedTestDirectory directory{"save-cloud-replace-recovery"};
            const auto journal = NativeJournal(directory, transport);
            const auto initial =
                Application::StageCloudSaveUpload(*fixture.owner, journal, target, Id<SaveCloudMutationId>(44), {}, payload.size());
            REQUIRE(initial.HasValue());
            const auto request = transport.DispatchMutation(2, initial.Value().mutation, initial.Value().bytes);
            REQUIRE(request.HasValue());
            REQUIRE(backend->lastCloudWrite);
            const auto committed = Cloud::TestSupport::CloudCommit(*backend->lastCloudWrite);
            const auto observed = ObserveWrite(*backend, request.Value().Handle(), committed);
            REQUIRE(
                transport.PublishUploadConfirmation(*fixture.owner, fixture.Access(), initial.Value().mutation, request.Value(), observed)
                    .HasValue());
            auto replacementIntent = initial.Value().mutation.Intent();
            replacementIntent.mutation = Id<SaveCloudMutationId>(45);
            replacementIntent.revision = committed.committedObject->revision;
            const auto replacement = journal.Store(replacementIntent);
            REQUIRE(replacement.HasValue());
            const auto probe = transport.ProbeUpload(3, replacement.Value());
            REQUIRE(probe.HasValue());
            const auto &handle = probe.Value().Request().Handle();
            REQUIRE(backend->requests.MarkRunning(handle).HasValue());

            SECTION("The old revision with identical bytes permits only the original replace") {
                REQUIRE(backend->requests
                            .CompleteSuccess(handle.Id(), handle.Generation(),
                                             Cloud::CloudBlobReadResult{committed.subject, committed.sessionGeneration,
                                                                        *committed.committedObject, initial.Value().bytes})
                            .HasValue());
                const auto snapshot = backend->requests.Query(handle);
                REQUIRE(snapshot.HasValue());
                const auto recovery = transport.ReconcileUpload(*fixture.owner, fixture.Access(), probe.Value(), snapshot.Value());
                REQUIRE(recovery.HasValue());
                REQUIRE(recovery.Value().retry);
                CHECK(recovery.Value().retry->mutation.Intent().revision == committed.committedObject->revision);
                CHECK(std::ranges::equal(recovery.Value().retry->bytes.Bytes(), payload));
            }
            SECTION("An unchanged clean revision cannot hide different bytes from another device") {
                auto newer = SaveSlotLifecycleTest::ReadOwned(payload).Header();
                ++newer.capturedAtUnixMilliseconds;
                const auto changed = SaveSlotLifecycleTest::RewriteHeader(SaveSlotLifecycleTest::ReadOwned(payload), newer);
                REQUIRE(changed != payload);
                const auto bytes = Cloud::CloudBlobOwnedBytes::Copy(changed);
                REQUIRE(bytes.HasValue());
                auto reused = *committed.committedObject;
                reused.sizeBytes = changed.size();
                if (GENERATE(false, true))
                    reused.transportDigest = ComputeSha256(changed);
                else
                    reused.transportDigest.reset();
                REQUIRE(
                    backend->requests
                        .CompleteSuccess(handle.Id(), handle.Generation(),
                                         Cloud::CloudBlobReadResult{committed.subject, committed.sessionGeneration, reused, bytes.Value()})
                        .HasValue());
                const auto snapshot = backend->requests.Query(handle);
                REQUIRE(snapshot.HasValue());
                Cloud::RequireError(transport.ReconcileUpload(*fixture.owner, fixture.Access(), probe.Value(), snapshot.Value()),
                                    Cloud::CloudObjectErrors::IntegrityMismatch);
                CHECK(fixture.ExportBytes(10) == payload);
                CHECK(backend->TotalCalls() == 2);
            }
            SECTION("Missing is a conflict for a replacement") {
                REQUIRE(backend->requests.CompleteFailure(handle, MakeError(Cloud::CloudObjectErrors::NotFound)).HasValue());
                const auto snapshot = backend->requests.Query(handle);
                REQUIRE(snapshot.HasValue());
                Cloud::RequireError(transport.ReconcileUpload(*fixture.owner, fixture.Access(), probe.Value(), snapshot.Value()),
                                    Cloud::CloudObjectErrors::PreconditionFailed);
            }
            const auto stored = fixture.owner->ReadCloudRevision(fixture.Access(), scope);
            REQUIRE(stored.HasValue());
            CHECK(stored.Value().Metadata().records.front().lastConfirmed == initial.Value().mutation.Intent().mutation);
        }

        TEST_CASE("A selected cloud archive imports through the local catalog transaction", "[unit][save][cloud-transport][download]") {
            SaveSlotLifecycleTest::Fixture fixture;
            const auto existing = fixture.Import(10);
            const auto payload = fixture.ExportBytes(10);
            const auto before = fixture.Index();
            const Application::CloudSaveImportTarget target{fixture.Target(12), 0, {"Downloaded"}};
            auto scope = Scope();
            scope.localNamespace = fixture.Access().expected;
            auto backend = std::make_shared<Cloud::RoutingBackend>();
            const auto session = Cloud::Session();
            auto frontend = CloudFrontend(backend, session, payload.size() + 128);
            const auto transport = BoundTransport(frontend, session, scope, fixture.Access().expectedRevision);
            const auto revision = Cloud::ProviderObjectRevision::Copy(std::array{std::byte{3}});
            REQUIRE(revision.HasValue());
            const auto remoteSlot = existing.entry->publication.slot;
            const auto download = transport.DownloadRevision(31, remoteSlot, revision.Value(), payload.size() + 128);
            REQUIRE(download.HasValue());
            REQUIRE(backend->lastCloudRead);
            const auto &handle = download.Value().Request().Handle();
            REQUIRE(backend->requests.MarkRunning(handle).HasValue());
            const auto subject = *session.Subject();
            const auto completeRead = [&](const auto &readHandle, const std::vector<std::byte> &archive,
                                          const Cloud::ProviderObjectRevision &observed) {
                const auto bytes = Cloud::CloudBlobOwnedBytes::Copy(archive);
                REQUIRE(bytes.HasValue());
                const Cloud::CloudObjectHead head{backend->lastCloudRead->key, observed, archive.size(), ComputeSha256(archive)};
                REQUIRE(backend->requests
                            .CompleteSuccess(readHandle.Id(), readHandle.Generation(),
                                             Cloud::CloudBlobReadResult{subject, subject.SessionGeneration(), head, bytes.Value()})
                            .HasValue());
                auto snapshot = backend->requests.Query(readHandle);
                REQUIRE(snapshot.HasValue());
                return std::move(snapshot).Value();
            };
            const auto complete = [&](const std::vector<std::byte> &archive, const Cloud::ProviderObjectRevision &observed) {
                return completeRead(handle, archive, observed);
            };

            SECTION("The approved revision creates a new generation in an absent slot") {
                std::optional<SaveSlotLifecycleResult> published;
                auto watched = transport.OnComplete(download.Value().Request(), [&](const OperationId operation, const auto &snapshot) {
                    CHECK(operation == 31);
                    auto result = transport.ImportDownload(*fixture.owner, download.Value(), snapshot, target);
                    REQUIRE(result.HasValue());
                    published = std::move(result).Value();
                });
                REQUIRE(watched.HasValue());
                const auto snapshot = complete(payload, revision.Value());
                CHECK_FALSE(published);
                CHECK(backend->requests.DispatchCompletions() == 1);
                REQUIRE(published);
                REQUIRE(published->entry);
                CHECK(published->entry->publication.slot == target.destination.address.slot);
                CHECK(published->entry->publication.generation != existing.entry->publication.generation);
                fixture.Reopen();
                const auto after = fixture.Index();
                REQUIRE(after.entries.size() == 2);
                CHECK(after.entries.front() == before.entries.front());
                CHECK(after.entries.back() == *published->entry);
                Cloud::RequireError(transport.ImportDownload(*fixture.owner, download.Value(), snapshot, target),
                                    SaveErrors::CloudMetadataStale);
            }
            SECTION("An updated remote revision cannot replace the selected one") {
                const auto other = Cloud::ProviderObjectRevision::Copy(std::array{std::byte{4}});
                REQUIRE(other.HasValue());
                const auto snapshot = complete(payload, other.Value());
                Cloud::RequireError(transport.ImportDownload(*fixture.owner, download.Value(), snapshot, target),
                                    Cloud::CloudObjectErrors::RevisionChanged);
                CHECK(fixture.Index().entries == before.entries);
            }
            SECTION("A replacement frontend cannot consume a queued result from the former issuing store") {
                const auto old = complete(payload, revision.Value());
                REQUIRE(frontend.Close().HasValue());
                auto replacementBackend = std::make_shared<Cloud::RoutingBackend>();
                auto replacementFrontend = CloudFrontend(replacementBackend, session, payload.size() + 128);
                const auto replacement = BoundTransport(replacementFrontend, session, scope, fixture.Access().expectedRevision);
                const auto fresh = replacement.DownloadRevision(31, remoteSlot, revision.Value(), payload.size() + 128);
                REQUIRE(fresh.HasValue());
                CHECK(fresh.Value().Request().Handle().Id() == old.id);
                CHECK(fresh.Value().Request().Handle().Generation() == old.generation);
                Cloud::RequireError(replacement.ImportDownload(*fixture.owner, download.Value(), old, target), Cloud::RequestErrors::Stale);
                Cloud::RequireError(replacement.ImportDownload(*fixture.owner, fresh.Value(), old, target), Cloud::RequestErrors::Stale);
                CHECK(fixture.Index().entries == before.entries);
            }
            SECTION("Rebinding the same local profile invalidates old results even on the same frontend") {
                const auto old = complete(payload, revision.Value());
                CHECK(frontend.OwnsObservation(handle, old));
                ++fixture.host.binding.revision;
                const Application::CloudSaveImportTarget reboundTarget{fixture.Target(12), 0, {"Downloaded"}};
                const auto replacement = BoundTransport(frontend, session, scope, fixture.Access().expectedRevision);
                Cloud::RequireError(transport.ImportDownload(*fixture.owner, download.Value(), old, reboundTarget),
                                    SaveErrors::CloudMetadataStale);
                Cloud::RequireError(replacement.ImportDownload(*fixture.owner, download.Value(), old, reboundTarget),
                                    SaveErrors::CloudMetadataStale);
                Cloud::RequireError(transport.ImportDownload(*fixture.owner, download.Value(), old, target), SaveErrors::NamespaceStale);
                CHECK(fixture.Index().entries == before.entries);

                const auto fresh = replacement.DownloadRevision(31, remoteSlot, revision.Value(), payload.size());
                REQUIRE(fresh.HasValue());
                const auto &freshHandle = fresh.Value().Request().Handle();
                REQUIRE(backend->requests.MarkRunning(freshHandle).HasValue());
                const auto current = completeRead(freshHandle, payload, revision.Value());
                REQUIRE(replacement.ImportDownload(*fixture.owner, fresh.Value(), current, reboundTarget).HasValue());
            }
            SECTION("A valid archive belonging to a different slot remains isolated") {
                const auto archive = SaveSlotLifecycleTest::ReadOwned(payload);
                auto header = archive.Header();
                header.slot = Id<SaveGameSlotId>(11);
                const auto wrongSlot = SaveSlotLifecycleTest::RewriteHeader(archive, header);
                const auto snapshot = complete(wrongSlot, revision.Value());
                Cloud::RequireError(transport.ImportDownload(*fixture.owner, download.Value(), snapshot, target),
                                    SaveErrors::StoragePermissionDenied);
                CHECK(std::ranges::equal(snapshot.terminal->Value()->bytes.Bytes(), wrongSlot));
                CHECK(fixture.Index().entries == before.entries);
            }
            SECTION("An explicitly configured import source cannot change the cloud profile") {
                fixture.owner.reset();
                auto foreign = fixture.policy.destination;
                foreign.profile = Id<GameProfileId>(90);
                foreign.name.owner = UserProfileOwner{foreign.user, foreign.profile};
                fixture.policy.importSources.push_back(foreign);
                fixture.Open();
                const auto archive = SaveSlotLifecycleTest::ReadOwned(payload);
                auto header = archive.Header();
                header.profile = foreign.profile;
                const auto snapshot = complete(SaveSlotLifecycleTest::RewriteHeader(archive, header), revision.Value());
                auto foreignTarget = target;
                foreignTarget.sourceScope = 1;
                Cloud::RequireError(transport.ImportDownload(*fixture.owner, download.Value(), snapshot, foreignTarget),
                                    SaveErrors::StoragePermissionDenied);
                CHECK(fixture.Index().entries == before.entries);
            }
            SECTION("Cancellation and occupied destinations leave the catalog intact") {
                const auto snapshot = complete(payload, revision.Value());
                CancellationSource stop;
                stop.RequestCancellation();
                Cloud::RequireError(transport.ImportDownload(*fixture.owner, download.Value(), snapshot, target, stop.Token()),
                                    SaveErrors::OperationCancelled);
                const Application::CloudSaveImportTarget occupied{fixture.Target(10), 0, {"Downloaded"}};
                Cloud::RequireError(transport.ImportDownload(*fixture.owner, download.Value(), snapshot, occupied),
                                    SaveErrors::StoragePermissionDenied);
                CHECK(fixture.Index().entries == before.entries);
            }
            SECTION("Invalid archive bytes remain available to the operation and never enter the catalog") {
                auto damaged = payload;
                damaged.front() ^= std::byte{1};
                const auto snapshot = complete(damaged, revision.Value());
                CHECK(transport.ImportDownload(*fixture.owner, download.Value(), snapshot, target).HasError());
                CHECK(std::ranges::equal(snapshot.terminal->Value()->bytes.Bytes(), damaged));
                CHECK(fixture.Index().entries == before.entries);
            }
            SECTION("Quarantine retains one private complete observation and never replaces it at capacity") {
                const Tests::OwnedTestDirectory directory{"save-cloud-quarantine"};
                auto storage = Platform::CreateNativeImmutableFileStorage(directory.Path(), "rejected");
                REQUIRE(storage.HasValue());
                const Application::CloudSaveQuarantinePolicy policy{*storage.Value(), payload.size(), 1};
                auto damaged = payload;
                damaged.front() ^= std::byte{1};
                const auto snapshot = complete(damaged, revision.Value());
                const auto failure = transport.ImportDownload(*fixture.owner, download.Value(), snapshot, target, {}, &policy);
                REQUIRE(failure.HasError());
                CHECK_FALSE(failure.ErrorValue().cause);
                const auto replay = transport.ImportDownload(*fixture.owner, download.Value(), snapshot, target, {}, &policy);
                REQUIRE(replay.HasError());
                CHECK_FALSE(replay.ErrorValue().cause);
                std::vector<std::filesystem::path> retained;
                for (const auto &entry : std::filesystem::recursive_directory_iterator(directory.Path() / "rejected")) {
                    if (entry.is_regular_file())
                        retained.push_back(entry.path());
                }
                REQUIRE(retained.size() == 1);
                const auto evidence = SaveSlotLifecycleTest::DiskBytes(retained.front());
                REQUIRE(evidence.size() > damaged.size());
                CHECK(std::ranges::equal(std::span{evidence}.last(damaged.size()), damaged));

                const auto nextRevision = Cloud::ProviderObjectRevision::Copy(std::array{std::byte{4}});
                REQUIRE(nextRevision.HasValue());
                const auto second = transport.DownloadRevision(32, remoteSlot, nextRevision.Value(), payload.size());
                REQUIRE(second.HasValue());
                const auto &secondHandle = second.Value().Request().Handle();
                REQUIRE(backend->requests.MarkRunning(secondHandle).HasValue());
                const auto different = completeRead(secondHandle, damaged, nextRevision.Value());
                const auto full = transport.ImportDownload(*fixture.owner, second.Value(), different, target, {}, &policy);
                REQUIRE(full.HasError());
                CHECK(full.ErrorValue().code.Value() == failure.ErrorValue().code.Value());
                CHECK(ErrorChainContains(full.ErrorValue(), FileStorageErrors::Capacity.domain, FileStorageErrors::Capacity.code));
                CHECK(SaveSlotLifecycleTest::DiskBytes(retained.front()) == evidence);
                fixture.Reopen();
                CHECK(fixture.Index().entries == before.entries);
            }
        }

        TEST_CASE("Competing Save devices refresh a stale write without authority to overwrite", "[unit][save][cloud-conflict]") {
            SaveSlotLifecycleTest::Fixture fixture;
            fixture.Import(10);
            const auto firstTarget = fixture.Target(10);
            const auto firstBytes = fixture.ExportBytes(10);
            const auto baseline = Cloud::ProviderObjectRevision::Copy(std::array{std::byte{2}});
            const auto winnerRevision = Cloud::ProviderObjectRevision::Copy(std::array{std::byte{3}});
            REQUIRE(baseline.HasValue());
            REQUIRE(winnerRevision.HasValue());
            const bool create = GENERATE(false, true);
            const auto prior = create ? std::nullopt : std::optional{baseline.Value()};
            auto scope = Scope();
            scope.localNamespace = fixture.Access().expected;
            const auto session = Cloud::Session();
            auto firstBackend = std::make_shared<Cloud::RoutingBackend>();
            auto secondBackend = std::make_shared<Cloud::RoutingBackend>();
            const auto maximumBytes = firstBytes.size() + 256;
            auto firstFrontend = CloudFrontend(firstBackend, session, maximumBytes);
            auto secondFrontend = CloudFrontend(secondBackend, session, maximumBytes);
            auto first = BoundTransport(firstFrontend, session, scope, fixture.Access().expectedRevision);
            auto second = BoundTransport(secondFrontend, session, scope, fixture.Access().expectedRevision);
            const Tests::OwnedTestDirectory firstDirectory{"save-cloud-concurrent-first"};
            const Tests::OwnedTestDirectory secondDirectory{"save-cloud-concurrent-second"};
            const auto firstJournal = NativeJournal(firstDirectory, first);
            const auto secondJournal = NativeJournal(secondDirectory, second);
            const auto stagedFirst = Application::StageCloudSaveUpload(*fixture.owner, firstJournal, firstTarget,
                                                                       Id<SaveCloudMutationId>(51), prior, maximumBytes);
            REQUIRE(stagedFirst.HasValue());
            fixture.Import(10);
            const auto secondTarget = fixture.Target(10);
            const auto secondBytes = fixture.ExportBytes(10);
            REQUIRE(secondBytes != firstBytes);
            const auto stagedSecond = Application::StageCloudSaveUpload(*fixture.owner, secondJournal, secondTarget,
                                                                        Id<SaveCloudMutationId>(52), prior, maximumBytes);
            REQUIRE(stagedSecond.HasValue());
            const auto left = first.DispatchMutation(1, stagedFirst.Value().mutation, stagedFirst.Value().bytes);
            const auto right = second.DispatchMutation(2, stagedSecond.Value().mutation, stagedSecond.Value().bytes);
            REQUIRE(left.HasValue());
            REQUIRE(right.HasValue());
            REQUIRE(firstBackend->lastCloudWrite);
            REQUIRE(secondBackend->lastCloudWrite);
            const auto &leftWrite = *firstBackend->lastCloudWrite;
            const auto &rightWrite = *secondBackend->lastCloudWrite;
            REQUIRE(leftWrite.key == rightWrite.key);

            // Both admissions happen before the scripted atomic provider selects a winner.
            auto remoteRevision = prior;
            std::optional<Cloud::CloudBlobReadResult> selected;
            const auto commit = [&](Cloud::RoutingBackend &device, const auto &request, const Cloud::CloudBlobWriteRequest &write) {
                const auto &handle = request.Handle();
                REQUIRE(device.requests.MarkRunning(handle).HasValue());
                const auto *condition = std::get_if<Cloud::CloudMatchProviderRevision>(&write.precondition);
                REQUIRE(std::holds_alternative<Cloud::CloudCreateIfAbsent>(write.precondition) == create);
                REQUIRE((condition != nullptr) == !create);
                if (condition ? condition->revision != remoteRevision : remoteRevision.has_value()) {
                    REQUIRE(device.requests.CompleteFailure(handle, MakeError(Cloud::CloudObjectErrors::PreconditionFailed)).HasValue());
                    return;
                }
                remoteRevision = winnerRevision.Value();
                auto result = Cloud::TestSupport::CloudCommit(write);
                result.committedObject->revision = *remoteRevision;
                selected =
                    Cloud::CloudBlobReadResult{write.subject, write.subject.SessionGeneration(), *result.committedObject, write.bytes};
                REQUIRE(device.requests.CompleteSuccess(handle.Id(), handle.Generation(), std::move(result)).HasValue());
            };
            commit(*firstBackend, left.Value(), leftWrite);
            commit(*secondBackend, right.Value(), rightWrite);
            REQUIRE(selected);
            CHECK(std::ranges::equal(selected->bytes.Bytes(), firstBytes));
            const auto rejected = secondBackend->requests.Query(right.Value().Handle());
            REQUIRE(rejected.HasValue());
            Cloud::RequireError(second.PublishUploadConfirmation(*fixture.owner, fixture.Access(), stagedSecond.Value().mutation,
                                                                 right.Value(), rejected.Value()),
                                Cloud::CloudObjectErrors::PreconditionFailed);

            const auto expected = fixture.owner->ReadCloudRevision(fixture.Access(), scope);
            REQUIRE(expected.HasValue());
            const auto refresh = second.RefreshForInspection(2, secondTarget.address.slot, maximumBytes);
            REQUIRE(refresh.HasValue());
            const auto &handle = refresh.Value().Request().Handle();
            REQUIRE(secondBackend->requests.MarkRunning(handle).HasValue());
            REQUIRE(secondBackend->requests.CompleteSuccess(handle.Id(), handle.Generation(), *selected).HasValue());
            const auto observed = secondBackend->requests.Query(handle);
            REQUIRE(observed.HasValue());
            const auto compared = second.InspectDownload(*fixture.owner, refresh.Value(), observed.Value(), secondTarget, expected.Value());
            REQUIRE(compared.HasValue());
            CHECK(compared.Value().relation == SaveCloudHeadRelation::LocalAhead);
            Cloud::RequireError(second.ApplyDownload(*fixture.owner, refresh.Value(), observed.Value(), secondTarget, expected.Value()),
                                SaveErrors::StoragePermissionDenied);
            CHECK(fixture.ExportBytes(10) == secondBytes);
            CHECK(fixture.owner->ReadCloudRevision(fixture.Access(), scope).Value().Metadata() == expected.Value().Metadata());
        }

        TEST_CASE("A cloud successor preserves its generation and publishes paired remote evidence",
                  "[unit][save][cloud-transport][download]") {
            SaveSlotLifecycleTest::Fixture fixture;
            fixture.Import(10);
            const auto predecessor = fixture.ExportBytes(10);
            fixture.Import(10);
            fixture.Import(11);
            const auto original = fixture.ExportBytes(10);
            const auto target = fixture.Target(10);
            auto scope = Scope();
            scope.localNamespace = fixture.Access().expected;
            const auto baseline = fixture.owner->ReadCloudRevision(fixture.Access(), scope);
            REQUIRE(baseline.HasValue());
            auto inFlight = baseline.Value().Metadata();
            ++inFlight.revision;
            inFlight.records.back().state = SaveCloudGenerationState::Uploading;
            const auto uploading = SaveCloudRevisionSnapshot::Create(baseline.Value().Index(), scope, inFlight);
            REQUIRE(uploading.HasValue());
            REQUIRE(fixture.owner->PublishCloudRevision(fixture.Access(), baseline.Value(), uploading.Value()).HasValue());
            const auto expected = fixture.owner->ReadCloudRevision(fixture.Access(), scope);
            REQUIRE(expected.HasValue());
            const auto archive = SaveSlotLifecycleTest::ReadOwned(original);
            auto header = archive.Header();
            header.slotGeneration = Id<SlotGenerationId>(90);
            header.parentGeneration = target.generation;
            const auto candidate = SaveSlotLifecycleTest::RewriteHeader(archive, header);
            auto backend = std::make_shared<Cloud::RoutingBackend>();
            const auto session = Cloud::Session();
            auto frontend = CloudFrontend(backend, session, candidate.size() + 128);
            const auto transport = BoundTransport(frontend, session, scope, fixture.Access().expectedRevision);
            const auto revision = Cloud::ProviderObjectRevision::Copy(std::array{std::byte{8}});
            REQUIRE(revision.HasValue());
            const auto download = transport.DownloadRevision(32, target.address.slot, revision.Value(), candidate.size() + 128);
            REQUIRE(download.HasValue());
            REQUIRE(backend->lastCloudRead);
            const auto &handle = download.Value().Request().Handle();
            REQUIRE(backend->requests.MarkRunning(handle).HasValue());
            const auto subject = *session.Subject();
            const auto observe = [&](const std::vector<std::byte> &payload) {
                auto bytes = Cloud::CloudBlobOwnedBytes::Copy(payload);
                REQUIRE(bytes.HasValue());
                const Cloud::CloudObjectHead head{backend->lastCloudRead->key, revision.Value(), payload.size(), ComputeSha256(payload)};
                REQUIRE(
                    backend->requests
                        .CompleteSuccess(handle.Id(), handle.Generation(),
                                         Cloud::CloudBlobReadResult{subject, subject.SessionGeneration(), head, std::move(bytes).Value()})
                        .HasValue());
                const auto snapshot = backend->requests.Query(handle);
                REQUIRE(snapshot.HasValue());
                return snapshot.Value();
            };
            const auto complete = [&](const std::vector<std::byte> &payload,
                                      const Application::CloudSaveQuarantinePolicy *policy = nullptr) {
                return transport.ApplyDownload(*fixture.owner, download.Value(), observe(payload), target, expected.Value(), {}, policy);
            };
            const auto checkPublished = [&] {
                fixture.Reopen();
                CHECK(fixture.ExportBytes(10) == candidate);
                CHECK(fixture.Target(10).generation == header.slotGeneration);
                const auto pair = fixture.owner->ReadCloudRevision(fixture.Access(), scope);
                REQUIRE(pair.HasValue());
                REQUIRE(pair.Value().Metadata().records.size() == 2);
                CHECK(pair.Value().Metadata().records.back() == inFlight.records.back());
                const auto &record = pair.Value().Metadata().records.front();
                CHECK(record.generation == header.slotGeneration);
                CHECK(record.state == SaveCloudGenerationState::Clean);
                REQUIRE(record.object);
                REQUIRE(record.object->revision);
                CHECK(std::ranges::equal(record.object->revision.value(), revision.Value().Bytes()));
            };

            using Choice = Application::CloudSaveConflictChoice;
            using Outcome = Application::CloudSaveConflictOutcome;
            using Strategy = Application::CloudSaveConflictStrategy;
            const auto refresh = [&](const Application::CloudSaveConflictTransaction &transaction, const auto &bytes,
                                     const Cloud::ProviderObjectRevision &version) {
                const auto &fresh = transaction.Request().Handle();
                REQUIRE(backend->requests.MarkRunning(fresh).HasValue());
                auto owned = Cloud::CloudBlobOwnedBytes::Copy(bytes);
                REQUIRE(owned.HasValue());
                const Cloud::CloudObjectHead head{backend->lastCloudRead->key, version, bytes.size(), ComputeSha256(bytes)};
                REQUIRE(
                    backend->requests
                        .CompleteSuccess(fresh.Id(), fresh.Generation(),
                                         Cloud::CloudBlobReadResult{subject, subject.SessionGeneration(), head, std::move(owned).Value()})
                        .HasValue());
                const auto snapshot = backend->requests.Query(fresh);
                REQUIRE(snapshot.HasValue());
                return snapshot.Value();
            };
            SECTION("Detached cloud status cannot retain or accidentally confirm a previous choice") {
                using namespace Application;
                using Status = CloudSavePanelStatus;
                using Action = CloudSavePanelAction;
                CloudSaveConflictPresenter presenter;
                const auto initial = observe(candidate);
                const auto review = transport.ReviewConflict(*fixture.owner, download.Value(), initial, target, expected.Value());
                REQUIRE(review.HasValue());
                const CloudSavePanelPolicy rules{.keepBoth = true, .keepRemote = true, .retry = true};
                const auto shown = presenter.Publish(Status::Review, rules, &review.Value());
                REQUIRE(shown.HasValue());
                const auto &view = shown.Value();
                REQUIRE(view->comparison);
                CHECK(view->comparison->localGeneration == *target.generation);
                CHECK(view->comparison->remoteGeneration == review.Value().Comparison().remoteGeneration);
                CHECK(view->comparison->local.savedAtUnixMilliseconds ==
                      expected.Value().Index().entries.front().publication.savedAtUnixMilliseconds);
                CHECK(view->comparison->remote.savedAtUnixMilliseconds == header.capturedAtUnixMilliseconds);
                CHECK(view->initialFocus == Action::Defer);
                CHECK(view->Allows(Action::KeepBoth));
                CHECK_FALSE(view->Allows(Action::KeepLocal));
                CHECK(view->Allows(Action::KeepRemote));
                CHECK(presenter.Submit(view, Action::KeepLocal).HasError());
                CHECK(presenter.Submit(view, static_cast<Action>(255)).HasError());
                const auto refreshed = presenter.Publish(Status::Review, rules, &review.Value());
                REQUIRE(refreshed.HasValue());
                CHECK(presenter.Submit(view, Action::KeepRemote).HasError());
                const auto confirmed = presenter.Submit(refreshed.Value(), Action::KeepRemote);
                REQUIRE(confirmed.HasValue());
                REQUIRE(std::holds_alternative<CloudSaveManualConfirmation>(confirmed.Value()));
                const auto &command = std::get<CloudSaveManualConfirmation>(confirmed.Value());
                CHECK(command.choice == Choice::KeepRemote);
                CHECK(presenter.Submit(refreshed.Value(), Action::KeepRemote).HasError());
                const auto pending = transport.BeginResolution(34, command, candidate.size() + 128);
                REQUIRE(pending.HasValue());
                CHECK(pending.Value().Request().Handle().Id() != download.Value().Request().Handle().Id());
                CHECK(fixture.ExportBytes(10) == original);
            }
            SECTION("Resolution rechecks both heads after consent before publishing a causal successor") {
                const Tests::OwnedTestDirectory directory{"save-cloud-resolution"};
                auto storage = Platform::CreateNativeImmutableFileStorage(directory.Path(), "evidence");
                REQUIRE(storage.HasValue());
                Application::CloudSaveConflictPolicy policy{*storage.Value(), candidate.size() + 128, 1, 0, {"Conflict"}};
                const auto initial = observe(candidate);
                const auto review = transport.ReviewConflict(*fixture.owner, download.Value(), initial, target, expected.Value());
                REQUIRE(review.HasValue());
                CHECK(review.Value().Comparison().relation == SaveCloudHeadRelation::RemoteAhead);
                const auto pending =
                    transport.BeginResolution(34, Application::CloudSaveAutomaticDecision{review.Value()}, policy.maximumArchiveBytes);
                REQUIRE(pending.HasValue());
                const auto resolve = [&](const auto &read, const CancellationToken &stop = {}) {
                    return transport.ResolveConflict(*fixture.owner, pending.Value(), read, policy, stop);
                };
                Cloud::RequireError(resolve(initial), Cloud::RequestErrors::Stale);
                SECTION("Exact successor keeps recoverable original bytes and cannot replay a stale catalog") {
                    const auto fresh = refresh(pending.Value(), candidate, revision.Value());
                    const auto resolved = resolve(fresh);
                    REQUIRE(resolved.HasValue());
                    CHECK(resolved.Value().strategy == Strategy::MostRecent);
                    CHECK(resolved.Value().outcome == Outcome::RemoteApplied);
                    CHECK(resolved.Value().preferred == target.address.slot);
                    checkPublished();
                    Cloud::RequireError(resolve(fresh), SaveErrors::CloudMetadataStale);
                    std::vector<std::filesystem::path> retained;
                    for (const auto &entry : std::filesystem::recursive_directory_iterator(directory.Path() / "evidence")) {
                        if (entry.is_regular_file())
                            retained.push_back(entry.path());
                    }
                    REQUIRE(retained.size() == 1);
                    const auto bytes = SaveSlotLifecycleTest::DiskBytes(retained.front());
                    REQUIRE(bytes.size() > original.size() + Sha256Digest{}.bytes.size());
                    const auto body = std::span{bytes}.first(bytes.size() - Sha256Digest{}.bytes.size());
                    CHECK(std::ranges::equal(body.last(original.size()), original));
                }
                SECTION("Manual confirmation cannot bypass the local catalog publication gate") {
                    const auto manual =
                        transport.BeginResolution(35, Application::CloudSaveManualConfirmation{review.Value(), Choice::KeepRemote},
                                                  policy.maximumArchiveBytes);
                    REQUIRE(manual.HasValue());
                    const auto fresh = refresh(manual.Value(), candidate, revision.Value());
                    fixture.InjectFailure(SaveSlotLifecycleIoStage::Replace, SaveSlotLifecycleFileKind::Catalog);
                    REQUIRE(transport.ResolveConflict(*fixture.owner, manual.Value(), fresh, policy).HasError());
                    fixture.fault.enabled = false;
                    fixture.Reopen();
                    CHECK(fixture.ExportBytes(10) == original);
                    CHECK(fixture.owner->ReadCloudRevision(fixture.Access(), scope).Value().Metadata() == expected.Value().Metadata());
                }
                SECTION("A new provider revision invalidates even identical bytes") {
                    const auto changed = Cloud::ProviderObjectRevision::Copy(std::array{std::byte{9}});
                    REQUIRE(changed.HasValue());
                    Cloud::RequireError(resolve(refresh(pending.Value(), candidate, changed.Value())),
                                        Cloud::CloudObjectErrors::RevisionChanged);
                    CHECK(fixture.ExportBytes(10) == original);
                }
                SECTION("Reusing the same provider revision for a recaptured archive invalidates consent") {
                    ++header.capturedAtUnixMilliseconds;
                    const auto changed = SaveSlotLifecycleTest::RewriteHeader(archive, header);
                    Cloud::RequireError(resolve(refresh(pending.Value(), changed, revision.Value())),
                                        Cloud::CloudObjectErrors::IntegrityMismatch);
                    CHECK(fixture.ExportBytes(10) == original);
                }
                SECTION("Cancellation, failed retention or an intervening local save prevents replacement") {
                    const auto fresh = refresh(pending.Value(), candidate, revision.Value());
                    CancellationSource stop;
                    stop.RequestCancellation();
                    Cloud::RequireError(resolve(fresh, stop.Token()), SaveErrors::OperationCancelled);
                    policy.maximumEntries = 0;
                    Cloud::RequireError(resolve(fresh), FileStorageErrors::Capacity);
                    CHECK(fixture.ExportBytes(10) == original);
                    policy.maximumEntries = 1;
                    fixture.Import(10);
                    const auto changed = fixture.ExportBytes(10);
                    Cloud::RequireError(resolve(fresh), SaveErrors::CloudMetadataStale);
                    CHECK(fixture.ExportBytes(10) == changed);
                    CHECK_FALSE(std::filesystem::exists(directory.Path() / "evidence" / "conflicts"));
                }
            }
            SECTION("Local successor and identical heads are never implicitly uploaded") {
                const bool identical = GENERATE(true, false);
                const auto &bytes = identical ? original : predecessor;
                const auto review = transport.ReviewConflict(*fixture.owner, download.Value(), observe(bytes), target, expected.Value());
                REQUIRE(review.HasValue());
                const auto pending = transport.BeginResolution(34, Application::CloudSaveAutomaticDecision{review.Value()}, bytes.size());
                REQUIRE(pending.HasValue());
                const auto fresh = refresh(pending.Value(), bytes, revision.Value());
                const Tests::OwnedTestDirectory directory{"save-cloud-local"};
                auto storage = Platform::CreateNativeImmutableFileStorage(directory.Path(), "evidence");
                REQUIRE(storage.HasValue());
                const Application::CloudSaveConflictPolicy policy{*storage.Value(), bytes.size(), 1, 0, {"Conflict"}};
                const auto resolved = transport.ResolveConflict(*fixture.owner, pending.Value(), fresh, policy);
                REQUIRE(resolved.HasValue());
                CHECK(resolved.Value().outcome == (identical ? Outcome::AlreadyIdentical : Outcome::LocalUploadPending));
                CHECK(resolved.Value().preferred == target.address.slot);
                CHECK_FALSE(resolved.Value().publication);
                CHECK(fixture.ExportBytes(10) == original);
                CHECK(fixture.owner->ReadCloudRevision(fixture.Access(), scope).Value().Metadata() == expected.Value().Metadata());
                CHECK_FALSE(std::filesystem::exists(directory.Path() / "evidence" / "conflicts"));
            }
            SECTION("The exact remote archive is selected atomically") {
                const auto applied = complete(candidate);
                REQUIRE(applied.HasValue());
                REQUIRE(applied.Value().entry);
                CHECK(applied.Value().entry->publication.generation == header.slotGeneration);
                checkPublished();
            }
            SECTION("A multi-hop remote advance requires every verified parent in order") {
                auto older = header;
                older.slotGeneration = Id<SlotGenerationId>(91);
                auto newer = header;
                newer.slotGeneration = Id<SlotGenerationId>(92);
                newer.parentGeneration = older.slotGeneration;
                auto tip = header;
                tip.parentGeneration = newer.slotGeneration;
                const auto tipBytes = SaveSlotLifecycleTest::RewriteHeader(archive, tip);
                const auto own = [&](const SaveArchiveHeader &value) {
                    return ImmutableSaveArchive{
                        std::make_shared<const std::vector<std::byte>>(SaveSlotLifecycleTest::RewriteHeader(archive, value))};
                };
                const std::array parents{own(newer), own(older)};
                const auto snapshot = observe(tipBytes);
                const auto localBefore = fixture.Index();

                SECTION("Complete ancestry admits the exact tip and preserves its bytes") {
                    const auto compared =
                        transport.InspectDownload(*fixture.owner, download.Value(), snapshot, target, expected.Value(), {}, parents);
                    REQUIRE(compared.HasValue());
                    CHECK(compared.Value().relation == SaveCloudHeadRelation::RemoteAhead);
                    CHECK(fixture.Index().entries == localBefore.entries);
                    const auto applied =
                        transport.ApplyDownload(*fixture.owner, download.Value(), snapshot, target, expected.Value(), {}, nullptr, parents);
                    REQUIRE(applied.HasValue());
                    fixture.Reopen();
                    CHECK(fixture.ExportBytes(10) == tipBytes);
                }
                SECTION("Missing, out-of-order and excessive ancestry cannot change the slot") {
                    Cloud::RequireError(transport.ApplyDownload(*fixture.owner, download.Value(), snapshot, target, expected.Value(), {},
                                                                nullptr, std::span{parents}.first(1)),
                                        SaveErrors::SlotCommitGenerationStale);
                    auto swapped = parents;
                    std::swap(swapped[0], swapped[1]);
                    Cloud::RequireError(transport.ApplyDownload(*fixture.owner, download.Value(), snapshot, target, expected.Value(), {},
                                                                nullptr, swapped),
                                        SaveErrors::SlotCommitGenerationStale);
                    auto cyclic = newer;
                    cyclic.parentGeneration = tip.slotGeneration;
                    const std::array cycle{own(cyclic), parents[1]};
                    Cloud::RequireError(transport.ApplyDownload(*fixture.owner, download.Value(), snapshot, target, expected.Value(), {},
                                                                nullptr, cycle),
                                        SaveErrors::SlotCommitGenerationStale);
                    const std::vector tooMany(MaximumCloudAncestorArchives + 1, parents.front());
                    Cloud::RequireError(transport.InspectDownload(*fixture.owner, download.Value(), snapshot, target, expected.Value(), {},
                                                                  tooMany),
                                        SaveErrors::CloudMetadataLimitExceeded);
                    CHECK(fixture.Index().entries == localBefore.entries);
                    CHECK(fixture.ExportBytes(10) == original);
                }
            }
            SECTION("Inspection sees the local parent without changing either publication") {
                const auto snapshot = observe(predecessor);
                const auto compared = transport.InspectDownload(*fixture.owner, download.Value(), snapshot, target, expected.Value());
                REQUIRE(compared.HasValue());
                CHECK(compared.Value().slot == target.address.slot);
                CHECK(compared.Value().localGeneration == target.generation);
                CHECK(compared.Value().remoteGeneration == archive.Header().parentGeneration);
                CHECK(compared.Value().catalogRevision == expected.Value().Index().revision);
                CHECK(compared.Value().cloudRevision == expected.Value().Metadata().revision);
                CHECK(compared.Value().relation == SaveCloudHeadRelation::LocalAhead);
                CHECK(compared.Value().equivalentGameplay);
                CHECK(fixture.ExportBytes(10) == original);
                CHECK(fixture.owner->ReadCloudRevision(fixture.Access(), scope).Value().Metadata() == expected.Value().Metadata());
                REQUIRE(fixture.owner->Execute(fixture.Copy(11, 10)).HasValue());
                Cloud::RequireError(transport.InspectDownload(*fixture.owner, download.Value(), snapshot, target, expected.Value()),
                                    SaveErrors::CloudMetadataStale);
            }
            SECTION("Inspection distinguishes equivalent gameplay from a shared publication") {
                auto sibling = header;
                sibling.parentGeneration = archive.Header().parentGeneration;
                ++sibling.capturedAtUnixMilliseconds;
                const auto repackaged = SaveSlotLifecycleTest::RewriteHeader(archive, sibling);
                const auto snapshot = observe(repackaged);
                const auto compared = transport.InspectDownload(*fixture.owner, download.Value(), snapshot, target, expected.Value());
                REQUIRE(compared.HasValue());
                CHECK(compared.Value().relation == SaveCloudHeadRelation::EquivalentState);
                CHECK(compared.Value().equivalentGameplay);
                const auto review = transport.ReviewConflict(*fixture.owner, download.Value(), snapshot, target, expected.Value());
                REQUIRE(review.HasValue());
                const auto strategy = GENERATE(Strategy::MostRecent, Strategy::PreferLocal, Strategy::PreferCloud);
                const auto pending =
                    transport.BeginResolution(34, Application::CloudSaveAutomaticDecision{review.Value(), strategy}, repackaged.size());
                REQUIRE(pending.HasValue());
                const auto fresh = refresh(pending.Value(), repackaged, revision.Value());
                const Tests::OwnedTestDirectory directory{"save-cloud-equivalent"};
                auto storage = Platform::CreateNativeImmutableFileStorage(directory.Path(), "evidence");
                REQUIRE(storage.HasValue());
                const Application::CloudSaveConflictPolicy policy{*storage.Value(), repackaged.size(), 1, 0, {"Conflict"}};
                const auto resolved = transport.ResolveConflict(*fixture.owner, pending.Value(), fresh, policy);
                REQUIRE(resolved.HasValue());
                CHECK(resolved.Value().outcome == Outcome::EquivalentGameplayUnresolved);
                CHECK_FALSE(resolved.Value().publication);
                CHECK_FALSE(resolved.Value().preferred);
                CHECK_FALSE(std::filesystem::exists(directory.Path() / "evidence" / "conflicts"));
                CHECK(fixture.Index().entries == expected.Value().Index().entries);
                CHECK(fixture.ExportBytes(10) == original);
            }
            SECTION("Keep both retains a divergent remote branch without replacing or duplicating a publication") {
                auto sibling = header;
                sibling.parentGeneration = archive.Header().parentGeneration;
                auto manifest = archive.Manifest();
                manifest.canonicalState = CanonicalStateHash{Digest(9)};
                auto chunk = archive.Directory().Entries().front();
                const std::vector<std::byte> data(4, std::byte{9});
                chunk.decodedHash = ComputeSha256(data);
                const std::array chunks{PreservedSaveChunk{chunk, data}};
                const auto written = SaveArchiveContainerWriter::Write(sibling, manifest, chunks, archive.Preamble().archiveFormatVersion);
                REQUIRE(written.HasValue());
                const std::vector<std::byte> remote{written.Value().Bytes().begin(), written.Value().Bytes().end()};
                const auto snapshot = observe(remote);
                const Tests::OwnedTestDirectory directory{"save-cloud-conflict"};
                auto storage = Platform::CreateNativeImmutableFileStorage(directory.Path(), "evidence");
                REQUIRE(storage.HasValue());
                Application::CloudSaveConflictPolicy policy{*storage.Value(), remote.size(), 1, 0, {"Conflict ü"}};
                const auto keep = [&](const CancellationToken &stop = {}) {
                    const auto pair = fixture.owner->ReadCloudRevision(fixture.Access(), scope);
                    REQUIRE(pair.HasValue());
                    return transport.KeepBothDownload(*fixture.owner, download.Value(), snapshot, fixture.Target(10), pair.Value(), policy,
                                                      stop);
                };
                const auto before = fixture.Index();
                SECTION("Policies cannot turn a divergent choice into a destructive replacement") {
                    const auto reviewed = transport.ReviewConflict(*fixture.owner, download.Value(), snapshot, target, expected.Value());
                    REQUIRE(reviewed.HasValue());
                    REQUIRE(reviewed.Value().Comparison().relation == SaveCloudHeadRelation::Diverged);
                    const auto &review = reviewed.Value();
                    Cloud::RequireError(transport.BeginResolution(34, Application::CloudSaveAutomaticDecision{review, Strategy::Manual},
                                                                  remote.size()),
                                        SaveErrors::OperationInvalid);
                    const auto strategy =
                        GENERATE(Strategy::PreferLocal, Strategy::PreferCloud, Strategy::MostRecent, Strategy::Manual, Strategy::Project);
                    const auto decision = [&]() -> Application::CloudSaveConflictCommand {
                        if (strategy == Strategy::Manual)
                            return Application::CloudSaveManualConfirmation{review};
                        if (strategy == Strategy::Project)
                            return Application::CloudSaveProjectDecision{review, Choice::KeepBoth};
                        return Application::CloudSaveAutomaticDecision{review, strategy};
                    };
                    const auto pending = transport.BeginResolution(34, decision(), remote.size());
                    REQUIRE(pending.HasValue());
                    const auto fresh = refresh(pending.Value(), remote, revision.Value());
                    const auto resolved = transport.ResolveConflict(*fixture.owner, pending.Value(), fresh, policy);
                    REQUIRE(resolved.HasValue());
                    const auto &result = resolved.Value();
                    CHECK(result.strategy == strategy);
                    CHECK(result.relation == SaveCloudHeadRelation::Diverged);
                    CHECK(fixture.ExportBytes(10) == original);
                    if (strategy == Strategy::MostRecent || strategy == Strategy::Manual) {
                        CHECK(result.choice == Choice::Defer);
                        CHECK(result.outcome == (strategy == Strategy::Manual ? Outcome::Deferred : Outcome::IncomparableHistory));
                        CHECK_FALSE(result.preferred);
                        CHECK_FALSE(result.publication);
                        CHECK(fixture.Index().entries == before.entries);
                    } else {
                        REQUIRE(result.publication);
                        REQUIRE(result.publication->entry);
                        const auto &copy = result.publication->entry->publication;
                        CHECK(copy.slot != target.address.slot);
                        CHECK(copy.canonicalState == manifest.canonicalState);
                        CHECK(fixture.Index().entries.size() == before.entries.size() + 1);
                        if (strategy == Strategy::Project) {
                            CHECK(result.outcome == Outcome::BothPreserved);
                            CHECK_FALSE(result.preferred);
                        } else {
                            CHECK(result.outcome == Outcome::PreferredCopyUnresolved);
                            CHECK(result.preferred == (strategy == Strategy::PreferLocal ? target.address.slot : copy.slot));
                        }
                    }
                }
                SECTION("Cancelled, oversized or stale requests cannot create a copy") {
                    CancellationSource stop;
                    stop.RequestCancellation();
                    Cloud::RequireError(keep(stop.Token()), SaveErrors::OperationCancelled);
                    --policy.maximumArchiveBytes;
                    Cloud::RequireError(keep(), FileStorageErrors::Capacity);
                    ++policy.maximumArchiveBytes;
                    policy.display.summary.assign(SaveSlotMetadataLimits{}.maximumDisplaySummaryBytes + 1, 'x');
                    Cloud::RequireError(keep(), SaveErrors::SlotDisplayMetadataInvalid);
                    policy.display.summary.clear();
                    CHECK(fixture.Index().entries == before.entries);
                    fixture.Import(10);
                    Cloud::RequireError(transport.KeepBothDownload(*fixture.owner, download.Value(), snapshot, target, expected.Value(),
                                                                   policy),
                                        SaveErrors::CloudMetadataStale);
                    CHECK_FALSE(std::filesystem::exists(directory.Path() / "evidence" / "conflicts"));
                }
                SECTION("A clean attempt or a retry after catalog failure needs only one evidence slot") {
                    if (GENERATE(false, true)) {
                        fixture.InjectFailure(SaveSlotLifecycleIoStage::Replace, SaveSlotLifecycleFileKind::Catalog);
                        REQUIRE(keep().HasError());
                        fixture.fault.enabled = false;
                        fixture.Reopen();
                        REQUIRE(fixture.owner->Reconcile(fixture.Access()).HasValue());
                        CHECK(fixture.Index().entries == before.entries);
                    }
                    const auto preserved = keep();
                    REQUIRE(preserved.HasValue());
                    REQUIRE(preserved.Value().entry);
                    const auto &copy = *preserved.Value().entry;
                    CHECK(copy.publication.slot != target.address.slot);
                    CHECK(copy.publication.generation != sibling.slotGeneration);
                    CHECK(copy.publication.canonicalState == manifest.canonicalState);
                    CHECK(copy.display == policy.display);
                    fixture.Reopen();
                    const auto after = fixture.Index();
                    REQUIRE(after.entries.size() == before.entries.size() + 1);
                    CHECK(fixture.ExportBytes(10) == original);
                    const SaveSlotLifecycleTarget destination{{fixture.Access(), copy.publication.slot},
                                                              after.revision,
                                                              copy.publication.generation};
                    const auto exported = fixture.owner->ExportVerified(destination, remote.size() + 128);
                    REQUIRE(exported.HasValue());
                    const auto copied = SaveSlotLifecycleTest::ReadOwned(*exported.Value().archive.bytes);
                    CHECK(copied.Header().slot == destination.address.slot);
                    CHECK(copied.SelectChunk(chunk.record).Value() == data);
                    const auto repeated = transport.DownloadRevision(33, target.address.slot, revision.Value(), remote.size());
                    REQUIRE(repeated.HasValue());
                    const auto &retry = repeated.Value().Request().Handle();
                    REQUIRE(backend->requests.MarkRunning(retry).HasValue());
                    REQUIRE(backend->requests.CompleteSuccess(retry, *snapshot.terminal->Value()).HasValue());
                    const auto observed = backend->requests.Query(retry);
                    REQUIRE(observed.HasValue());
                    const auto pair = fixture.owner->ReadCloudRevision(fixture.Access(), scope);
                    REQUIRE(pair.HasValue());
                    const auto replay = transport.KeepBothDownload(*fixture.owner, repeated.Value(), observed.Value(), fixture.Target(10),
                                                                   pair.Value(), policy);
                    REQUIRE(replay.HasValue());
                    CHECK(replay.Value().entry == preserved.Value().entry);
                    CHECK(fixture.Index().revision == after.revision);

                    std::vector<std::filesystem::path> retained;
                    for (const auto &entry : std::filesystem::recursive_directory_iterator(directory.Path() / "evidence")) {
                        if (entry.is_regular_file())
                            retained.push_back(entry.path());
                    }
                    REQUIRE(retained.size() == 1);
                    const auto evidence = SaveSlotLifecycleTest::DiskBytes(retained.front());
                    REQUIRE(evidence.size() > Sha256Digest{}.bytes.size());
                    const auto body = std::span{evidence}.first(evidence.size() - Sha256Digest{}.bytes.size());
                    REQUIRE(body.size() > remote.size() + revision.Value().Bytes().size());
                    CHECK(std::ranges::equal(body.last(remote.size()), remote));
                    CHECK(std::ranges::equal(body.first(body.size() - remote.size()).last(revision.Value().Bytes().size()),
                                             revision.Value().Bytes()));

                    auto overwrite = fixture.Copy(11, 10);
                    overwrite.destination = destination;
                    const auto edited = fixture.owner->Execute(overwrite);
                    REQUIRE(edited.HasValue());
                    const auto protectedIndex = fixture.Index();
                    Cloud::RequireError(keep(), SaveErrors::SlotGenerationConflict);
                    auto damaged = evidence;
                    damaged.front() ^= std::byte{1};
                    SaveSlotLifecycleTest::WriteBytes(retained.front(), damaged);
                    Cloud::RequireError(keep(), SaveErrors::CloudMetadataInvalid);
                    CHECK(fixture.Index().entries == protectedIndex.entries);
                    CHECK(fixture.ExportBytes(10) == original);
                }
            }
            SECTION("Keep both requires conflicting ancestry") {
                const Tests::OwnedTestDirectory directory{"save-cloud-not-conflict"};
                auto storage = Platform::CreateNativeImmutableFileStorage(directory.Path(), "evidence");
                REQUIRE(storage.HasValue());
                const Application::CloudSaveConflictPolicy policy{*storage.Value(), candidate.size(), 1, 0, {"Conflict"}};
                Cloud::RequireError(transport.KeepBothDownload(*fixture.owner, download.Value(), observe(candidate), target,
                                                               expected.Value(), policy),
                                    SaveErrors::SlotCommitGenerationStale);
                CHECK(fixture.Index().entries == expected.Value().Index().entries);
            }
            SECTION("A divergent archive leaves both observations intact") {
                auto divergent = header;
                divergent.parentGeneration = Id<SlotGenerationId>(91);
                Cloud::RequireError(complete(SaveSlotLifecycleTest::RewriteHeader(archive, divergent)),
                                    SaveErrors::SlotCommitGenerationStale);
                CHECK(fixture.ExportBytes(10) == original);
                CHECK(fixture.owner->ReadCloudRevision(fixture.Access(), scope).Value().Metadata() == expected.Value().Metadata());
            }
            SECTION("Reusing the selected generation for different bytes is an integrity rejection") {
                auto reused = archive.Header();
                ++reused.capturedAtUnixMilliseconds;
                const auto changed = SaveSlotLifecycleTest::RewriteHeader(archive, reused);
                const auto snapshot = observe(changed);
                Cloud::RequireError(transport.ReviewConflict(*fixture.owner, download.Value(), snapshot, target, expected.Value()),
                                    SaveErrors::CloudArchiveRejected);
                const auto rejected = transport.ApplyDownload(*fixture.owner, download.Value(), snapshot, target, expected.Value());
                Cloud::RequireError(rejected, SaveErrors::CloudArchiveRejected);
                CHECK(ErrorChainContains(rejected.ErrorValue(), SaveErrors::ArchiveContentHashMismatch.domain,
                                         SaveErrors::ArchiveContentHashMismatch.code));
                CHECK(fixture.ExportBytes(10) == original);
            }
            SECTION("A concurrent local save invalidates the earlier selection") {
                fixture.Import(10);
                const auto newer = fixture.ExportBytes(10);
                Cloud::RequireError(complete(candidate), SaveErrors::CloudMetadataStale);
                CHECK(fixture.ExportBytes(10) == newer);
            }
            SECTION("A failed catalog replace keeps the old pair") {
                const Tests::OwnedTestDirectory directory{"save-cloud-apply-publication"};
                auto storage = Platform::CreateNativeImmutableFileStorage(directory.Path(), "evidence");
                REQUIRE(storage.HasValue());
                const Application::CloudSaveQuarantinePolicy policy{*storage.Value(), candidate.size(), 1};
                fixture.InjectFailure(SaveSlotLifecycleIoStage::Replace, SaveSlotLifecycleFileKind::Catalog);
                const auto failure = complete(candidate, &policy);
                REQUIRE(failure.HasError());
                CHECK(failure.ErrorValue().code.Value() != SaveErrors::CloudArchiveRejected.code.Value());
                CHECK_FALSE(std::filesystem::exists(directory.Path() / "evidence" / "quarantine"));
                fixture.fault.enabled = false;
                fixture.Reopen();
                CHECK(fixture.ExportBytes(10) == original);
                CHECK(fixture.owner->ReadCloudRevision(fixture.Access(), scope).Value().Metadata() == expected.Value().Metadata());
            }
            SECTION("A malformed same-slot download is quarantined without touching the selected pair") {
                const Tests::OwnedTestDirectory directory{"save-cloud-apply-rejected"};
                auto storage = Platform::CreateNativeImmutableFileStorage(directory.Path(), "evidence");
                REQUIRE(storage.HasValue());
                const Application::CloudSaveQuarantinePolicy policy{*storage.Value(), candidate.size(), 1};
                auto damaged = candidate;
                damaged.front() ^= std::byte{1};
                const auto rejected = complete(damaged, &policy);
                Cloud::RequireError(rejected, SaveErrors::CloudArchiveRejected);
                REQUIRE(rejected.ErrorValue().cause);
                std::size_t count{};
                for (const auto &entry : std::filesystem::recursive_directory_iterator(directory.Path() / "evidence")) {
                    if (entry.is_regular_file()) {
                        const auto bytes = SaveSlotLifecycleTest::DiskBytes(entry.path());
                        REQUIRE(bytes.size() > damaged.size());
                        CHECK(std::ranges::equal(std::span{bytes}.last(damaged.size()), damaged));
                        ++count;
                    }
                }
                CHECK(count == 1);
                fixture.Reopen();
                CHECK(fixture.ExportBytes(10) == original);
                CHECK(fixture.owner->ReadCloudRevision(fixture.Access(), scope).Value().Metadata() == expected.Value().Metadata());
            }
            SECTION("Recovery keeps the new archive and remote revision paired after visibility") {
                fixture.InjectFailure(SaveSlotLifecycleIoStage::DirectorySync, SaveSlotLifecycleFileKind::Catalog);
                Cloud::RequireError(complete(candidate), SaveErrors::SlotCommitOutcomeUnknown);
                fixture.fault.enabled = false;
                checkPublished();
            }
        }

        TEST_CASE("Cloud catalog publication preserves exact pairing across reload and local slot changes",
                  "[unit][save][cloud-transport][catalog]") {
            SaveSlotLifecycleTest::Fixture fixture;
            fixture.Import(10);
            fixture.Import(11);
            auto scope = Scope();
            scope.localNamespace = fixture.Access().expected;
            const auto initial = fixture.owner->ReadCloudRevision(fixture.Access(), scope);
            REQUIRE(initial.HasValue());
            CHECK(initial.Value().Metadata().revision == 1);
            CHECK(initial.Value().Metadata().records.front().state == SaveCloudGenerationState::Unknown);
            auto proposed = initial.Value().Metadata();
            ++proposed.revision;
            proposed.records.front().state = SaveCloudGenerationState::Clean;
            proposed.records.front().object = Object();
            proposed.records.front().lastConfirmed = Id<SaveCloudMutationId>(45);
            const auto candidate = SaveCloudRevisionSnapshot::Create(initial.Value().Index(), scope, proposed);
            REQUIRE(candidate.HasValue());

            SECTION("The old pair survives pre-visibility failure") {
                fixture.InjectFailure(SaveSlotLifecycleIoStage::Replace, SaveSlotLifecycleFileKind::Catalog);
                CHECK(fixture.owner->PublishCloudRevision(fixture.Access(), initial.Value(), candidate.Value()).HasError());
                fixture.fault.enabled = false;
                fixture.Reopen();
                const auto restored = fixture.owner->ReadCloudRevision(fixture.Access(), scope);
                REQUIRE(restored.HasValue());
                CHECK(restored.Value().Metadata() == initial.Value().Metadata());
            }
            SECTION("A visible replacement with failed directory sync is recoverable") {
                fixture.InjectFailure(SaveSlotLifecycleIoStage::DirectorySync, SaveSlotLifecycleFileKind::Catalog);
                Cloud::RequireError(fixture.owner->PublishCloudRevision(fixture.Access(), initial.Value(), candidate.Value()),
                                    SaveErrors::SlotCommitOutcomeUnknown);
                fixture.fault.enabled = false;
                fixture.Reopen();
                const auto restored = fixture.owner->ReadCloudRevision(fixture.Access(), scope);
                REQUIRE(restored.HasValue());
                CHECK(restored.Value().Metadata() == proposed);
                CHECK(fixture.owner->PublishCloudRevision(fixture.Access(), restored.Value(), candidate.Value()).HasValue());
            }
            SECTION("A newer catalog keeps only unchanged generation evidence") {
                REQUIRE(fixture.owner->PublishCloudRevision(fixture.Access(), initial.Value(), candidate.Value()).HasValue());
                Cloud::RequireError(fixture.owner->PublishCloudRevision(fixture.Access(), initial.Value(), candidate.Value()),
                                    SaveErrors::CloudMetadataStale);
                REQUIRE(fixture.owner->Execute(fixture.Copy(10, 11)).HasValue());
                fixture.Reopen();
                const auto newer = fixture.owner->ReadCloudRevision(fixture.Access(), scope);
                REQUIRE(newer.HasValue());
                CHECK(newer.Value().Metadata().indexRevision == newer.Value().Index().revision);
                CHECK(newer.Value().Metadata().records.front() == proposed.records.front());
                REQUIRE(fixture.owner->Execute(fixture.Copy(11, 10)).HasValue());
                fixture.Reopen();
                const auto replaced = fixture.owner->ReadCloudRevision(fixture.Access(), scope);
                REQUIRE(replaced.HasValue());
                CHECK(replaced.Value().Metadata().records.front().state == SaveCloudGenerationState::Unknown);
                CHECK_FALSE(replaced.Value().Metadata().records.front().lastConfirmed);
                auto different = scope;
                different.account = Id<SaveCloudAccountId>(16);
                Cloud::RequireError(fixture.owner->ReadCloudRevision(fixture.Access(), different), SaveErrors::CloudMetadataStale);
            }
            SECTION("Storage binding alone does not grant cloud publication") {
                fixture.policy.capabilities &= ~(1U << static_cast<unsigned>(SaveSlotLifecycleKind::CloudSync));
                fixture.Reopen();
                Cloud::RequireError(fixture.owner->ReadCloudRevision(fixture.Access(), scope), SaveErrors::StoragePermissionDenied);
                Cloud::RequireError(fixture.owner->PublishCloudRevision(fixture.Access(), initial.Value(), candidate.Value()),
                                    SaveErrors::StoragePermissionDenied);
            }
        }

        /** @brief Copies only a trusted caller-owned record's opaque transport fields and original mutation identity. */
        [[nodiscard]] Cloud::CloudBlobWriteRequest CoordinatorTransportIntent(const SaveCloudGenerationRecord &record,
                                                                              const SaveCloudMutationId &mutation) {
            REQUIRE(record.object.has_value());
            REQUIRE(record.object->revision.has_value());
            auto intent = Cloud::TestSupport::CloudWrite();
            const auto key = Cloud::CloudSaveObjectKey::Copy(record.object->key);
            const auto revision = Cloud::ProviderObjectRevision::Copy(*record.object->revision);
            REQUIRE(key.HasValue());
            REQUIRE(revision.HasValue());
            intent.key = key.Value();
            intent.precondition = Cloud::CloudMatchProviderRevision{revision.Value()};
            std::ranges::transform(mutation.Bytes(), intent.mutation.bytes.begin(), [](const std::uint8_t byte) {
                return static_cast<std::byte>(byte);
            });
            return intent;
        }

        /** @brief Verifies that late commit evidence cannot replace an already published terminal outcome. */
        void RequireImmutableCloudTerminal(Cloud::PlatformRequestStore &requests,
                                           const Cloud::PlatformRequestHandle<Cloud::CloudMutationResult> &handle,
                                           const Cloud::CloudMutationResult &completion, const bool succeeded) {
            const auto terminal = requests.Query(handle);
            REQUIRE(terminal.HasValue());
            REQUIRE(terminal.Value().terminal.has_value());
            CHECK(terminal.Value().terminal->HasValue() == succeeded);
            CHECK(requests.CompleteSuccess(handle.Id(), handle.Generation(), completion).Value() ==
                  Cloud::PlatformRequestMutation::Unchanged);
            CHECK(requests.Query(handle).Value().state == terminal.Value().state);
        }

        TEST_CASE("Cloud transport outcomes do not publish or rewrite Save coordinator state",
                  "[unit][save][cloud-transport][compatibility]") {
            const auto index = Index();
            auto metadata = Metadata(index);
            metadata.records.front().state = SaveCloudGenerationState::Uploading;
            metadata.records.front().object = Object();
            metadata.records.front().lastConfirmed = Id<SaveCloudMutationId>(8);
            REQUIRE(ValidateSaveCloudRevisionMetadata(index, Scope(), metadata).HasValue());
            const auto before = metadata.records;
            auto intent = CoordinatorTransportIntent(metadata.records.front(), Id<SaveCloudMutationId>(9));
            const auto callerOwnedIntent = intent;
            const auto completion = Cloud::TestSupport::CloudCommit(intent);
            REQUIRE(Cloud::ValidateCloudWriteCompletion(completion, intent, intent.subject, {}).HasValue());

            Cloud::PlatformRequestStore requests{{.activeCapacity = 1, .terminalCapacity = 1, .observerCapacity = 1, .generation = {1}}};
            auto admitted = requests.Admit<Cloud::CloudMutationResult>();
            REQUIRE(admitted.HasValue());
            auto handle = std::move(admitted).Value();
            REQUIRE(requests.MarkRunning(handle).HasValue());
            bool succeeded = false;
            SECTION("remote success still requires coordinator-owned local publication") {
                REQUIRE(requests.CompleteSuccess(handle.Id(), handle.Generation(), completion).Value() ==
                        Cloud::PlatformRequestMutation::Applied);
                succeeded = true;
            }
            SECTION("acknowledged cancellation keeps the caller intent") {
                REQUIRE(requests.RequestCancel(handle).HasValue());
                REQUIRE(requests
                            .CompleteCancelled<Cloud::CloudMutationResult>(handle.Id(), handle.Generation(),
                                                                           MakeError(Cloud::RequestErrors::Cancelled))
                            .Value() == Cloud::PlatformRequestMutation::Applied);
            }
            SECTION("timeout preserves uncertainty when commit evidence arrives late") {
                REQUIRE(requests
                            .CompleteTimedOut<Cloud::CloudMutationResult>(handle.Id(), handle.Generation(),
                                                                          MakeError(Cloud::RequestErrors::TimedOut))
                            .Value() == Cloud::PlatformRequestMutation::Applied);
            }
            SECTION("quota does not authorize local cleanup or a new mutation identity") {
                REQUIRE(requests
                            .CompleteFailure<Cloud::CloudMutationResult>(handle.Id(), handle.Generation(),
                                                                         MakeError(Cloud::CloudObjectErrors::QuotaExceeded))
                            .Value() == Cloud::PlatformRequestMutation::Applied);
            }
            RequireImmutableCloudTerminal(requests, handle, completion, succeeded);
            CHECK(Cloud::SameCloudWriteIntent(intent, callerOwnedIntent));
            CHECK(metadata.records == before);
            CHECK(ValidateSaveCloudRevisionMetadata(index, Scope(), metadata).HasValue());
        }

        TEST_CASE("Save cloud evidence is rejected rather than truncated at narrower transport bounds",
                  "[unit][save][cloud-transport][compatibility]") {
            const auto index = Index();
            auto metadata = Metadata(index);
            metadata.records.front().object = Object();
            auto &object = *metadata.records.front().object;
            SECTION("opaque key") {
                object.key.assign(Cloud::MaximumCloudObjectAddressBytes + 1, std::byte{0xff});
                REQUIRE(ValidateSaveCloudRevisionMetadata(index, Scope(), metadata).HasValue());
                const auto original = object;
                const auto converted = Cloud::CloudSaveObjectKey::Copy(object.key);
                REQUIRE(converted.HasError());
                CHECK(converted.ErrorValue().code.Value() == Cloud::CloudObjectErrors::InvalidOpaqueValue.code.Value());
                CHECK(object == original);
            }
            SECTION("opaque revision") {
                object.revision->assign(Cloud::MaximumCloudObjectAddressBytes + 1, std::byte{0xfe});
                REQUIRE(ValidateSaveCloudRevisionMetadata(index, Scope(), metadata).HasValue());
                const auto original = object;
                const auto converted = Cloud::ProviderObjectRevision::Copy(*object.revision);
                REQUIRE(converted.HasError());
                CHECK(converted.ErrorValue().code.Value() == Cloud::CloudObjectErrors::InvalidOpaqueValue.code.Value());
                CHECK(object == original);
            }
        }

        TEST_CASE("A cloud sidecar is bound to the exact index revision generation and archive", "[unit][save][cloud-metadata]") {
            auto index = Index();
            auto metadata = Metadata(index);
            REQUIRE(ValidateSaveCloudRevisionMetadata(index, Scope(), metadata).HasValue());

            metadata.indexRevision = 2;
            REQUIRE(ValidateSaveCloudRevisionMetadata(index, Scope(), metadata).ErrorValue().code.Value() ==
                    SaveErrors::CloudMetadataStale.code.Value());
            metadata.indexRevision = 1;
            metadata.records[0].generation = Id<SlotGenerationId>(11);
            REQUIRE(ValidateSaveCloudRevisionMetadata(index, Scope(), metadata).ErrorValue().code.Value() ==
                    SaveErrors::CloudMetadataStale.code.Value());
            metadata.records[0].generation = Id<SlotGenerationId>(10);
            metadata.records[0].archive = Entry(1, 11).publication.archiveContent;
            REQUIRE(ValidateSaveCloudRevisionMetadata(index, Scope(), metadata).ErrorValue().code.Value() ==
                    SaveErrors::CloudMetadataStale.code.Value());
        }

        TEST_CASE("Profiles providers and accounts cannot borrow one another's cloud evidence", "[unit][save][cloud-metadata]") {
            const auto index = Index();
            auto prior = Metadata(index);
            prior.records[0].state = SaveCloudGenerationState::Clean;
            prior.records[0].object = Object();
            prior.records[0].lastConfirmed = Id<SaveCloudMutationId>(8);
            REQUIRE(ValidateSaveCloudRevisionMetadata(index, Scope(7), prior).ErrorValue().code.Value() ==
                    SaveErrors::CloudMetadataInvalid.code.Value());
            REQUIRE(SaveCloudRevisionSnapshot::Create(index, Scope(7), prior).HasError());

            for (const auto scope : {Scope(7, 5, 6), Scope(4, 7, 6), Scope(4, 5, 7)}) {
                const auto rebuilt = ReconcileSaveCloudRevisionMetadata(index, scope, prior, 2).Value();
                REQUIRE(rebuilt.records[0].state == SaveCloudGenerationState::Unknown);
                REQUIRE_FALSE(rebuilt.records[0].object);
                REQUIRE_FALSE(rebuilt.records[0].lastConfirmed);
            }
            const auto retained = ReconcileSaveCloudRevisionMetadata(index, Scope(), prior, 2).Value();
            REQUIRE(retained.records[0].state == SaveCloudGenerationState::Clean);
            REQUIRE(retained.records[0].object == prior.records[0].object);
            REQUIRE(retained.records[0].lastConfirmed == prior.records[0].lastConfirmed);
        }

        TEST_CASE("Reconciliation resets replaced generations and interrupted transfers", "[unit][save][cloud-metadata]") {
            auto oldIndex = Index();
            auto prior = Metadata(oldIndex);
            prior.records[0].state = SaveCloudGenerationState::Uploading;
            prior.records[0].object = Object();
            prior.records[1].state = SaveCloudGenerationState::Dirty;
            prior.records[1].object = Object();

            const auto restarted = ReconcileSaveCloudRevisionMetadata(oldIndex, Scope(), prior, 2).Value();
            REQUIRE(restarted.records[0].state == SaveCloudGenerationState::Unknown);
            REQUIRE(restarted.records[0].object == prior.records[0].object);
            REQUIRE(restarted.records[1].state == SaveCloudGenerationState::Dirty);

            auto current = Index(2);
            current.entries[1] = Entry(2, 21);
            const auto rebuilt = ReconcileSaveCloudRevisionMetadata(current, Scope(), prior, 2).Value();
            REQUIRE(rebuilt.indexRevision == 2);
            REQUIRE(rebuilt.records[0].state == SaveCloudGenerationState::Unknown);
            REQUIRE(rebuilt.records[0].object == prior.records[0].object);
            REQUIRE(rebuilt.records[1].generation == Id<SlotGenerationId>(21));
            REQUIRE(rebuilt.records[1].state == SaveCloudGenerationState::Unknown);
            REQUIRE_FALSE(rebuilt.records[1].object);
            REQUIRE(ValidateSaveCloudRevisionMetadata(current, Scope(), rebuilt).HasValue());
        }

        TEST_CASE("A missing or invalid sidecar rebuilds without inventing remote authority", "[unit][save][cloud-metadata]") {
            const auto index = Index(3);
            const auto absent = ReconcileSaveCloudRevisionMetadata(index, Scope(), std::nullopt, 1).Value();
            REQUIRE(absent.records.size() == 2);
            REQUIRE_FALSE(absent.records[0].object);
            REQUIRE(absent.records[0].state == SaveCloudGenerationState::Unknown);

            auto corrupt = absent;
            corrupt.schemaVersion = 99;
            corrupt.records[0].state = SaveCloudGenerationState::Clean;
            corrupt.records[0].object = Object();
            const auto rebuilt = ReconcileSaveCloudRevisionMetadata(index, Scope(), corrupt, 2).Value();
            REQUIRE(rebuilt.records[0].state == SaveCloudGenerationState::Unknown);
            REQUIRE_FALSE(rebuilt.records[0].object);
        }

        TEST_CASE("An unchanged generation retains confirmed provider evidence across an index revision", "[unit][save][cloud-metadata]") {
            const auto oldIndex = Index();
            auto prior = Metadata(oldIndex);
            prior.records[0].state = SaveCloudGenerationState::Clean;
            prior.records[0].object = Object();
            const auto current = Index(2);
            const auto rebuilt = ReconcileSaveCloudRevisionMetadata(current, Scope(), prior, 2).Value();
            REQUIRE(rebuilt.records[0].state == SaveCloudGenerationState::Clean);
            REQUIRE(rebuilt.records[0].object == prior.records[0].object);
            REQUIRE(ValidateSaveCloudRevisionMetadata(current, Scope(), rebuilt).HasValue());
        }

        TEST_CASE("Reconciliation never rolls a newer confirmed sidecar back onto an older index", "[unit][save][cloud-metadata]") {
            const auto current = Index(2);
            auto confirmed = Metadata(current);
            confirmed.records[0].state = SaveCloudGenerationState::Clean;
            confirmed.records[0].object = Object();
            const auto older = Index(1);
            REQUIRE(ReconcileSaveCloudRevisionMetadata(older, Scope(), confirmed, 2).ErrorValue().code.Value() ==
                    SaveErrors::CloudMetadataStale.code.Value());
            REQUIRE(confirmed.records[0].state == SaveCloudGenerationState::Clean);
        }

        TEST_CASE("Validation rejects malformed and unbounded provider evidence", "[unit][save][cloud-metadata]") {
            const auto index = Index();
            auto metadata = Metadata(index);
            metadata.records[0].state = SaveCloudGenerationState::Clean;
            REQUIRE(ValidateSaveCloudRevisionMetadata(index, Scope(), metadata).ErrorValue().code.Value() ==
                    SaveErrors::CloudMetadataInvalid.code.Value());
            metadata.records[0].object = Object();
            REQUIRE(ValidateSaveCloudRevisionMetadata(index, Scope(), metadata).HasValue());
            metadata.records[0].object->key.clear();
            REQUIRE(ValidateSaveCloudRevisionMetadata(index, Scope(), metadata).HasError());
            metadata.records[0].object->key.resize(513);
            REQUIRE(ValidateSaveCloudRevisionMetadata(index, Scope(), metadata).ErrorValue().code.Value() ==
                    SaveErrors::CloudMetadataLimitExceeded.code.Value());
            metadata.records[0].object = Object();
            metadata.records[0].object->revision->resize(513);
            REQUIRE(ValidateSaveCloudRevisionMetadata(index, Scope(), metadata).ErrorValue().code.Value() ==
                    SaveErrors::CloudMetadataLimitExceeded.code.Value());
            metadata.records[0].object = Object();
            metadata.records[0].state = static_cast<SaveCloudGenerationState>(255);
            REQUIRE(ValidateSaveCloudRevisionMetadata(index, Scope(), metadata).HasError());
        }

        TEST_CASE("Every declared sync state remains generation-bound", "[unit][save][cloud-metadata]") {
            const auto index = Index();
            auto metadata = Metadata(index);
            for (const auto state :
                 {SaveCloudGenerationState::Unknown, SaveCloudGenerationState::Clean, SaveCloudGenerationState::Dirty,
                  SaveCloudGenerationState::Uploading, SaveCloudGenerationState::Downloading, SaveCloudGenerationState::Conflicted,
                  SaveCloudGenerationState::Deleted, SaveCloudGenerationState::Failed}) {
                metadata.records[0].state = state;
                metadata.records[0].object = Object();
                REQUIRE(ValidateSaveCloudRevisionMetadata(index, Scope(), metadata).HasValue());
                REQUIRE(metadata.records[0].generation == index.entries[0].publication.generation);
            }
        }

        TEST_CASE("Snapshot owns a deep immutable copy of the validated index and sidecar", "[unit][save][cloud-metadata]") {
            auto index = Index();
            auto metadata = Metadata(index);
            metadata.records[0].object = Object();
            const auto snapshot = SaveCloudRevisionSnapshot::Create(index, Scope(), metadata).Value();
            index.entries[0] = Entry(1, 11);
            metadata.records[0].object->key[0] = std::byte{0x55};
            REQUIRE(snapshot.Index().entries[0].publication.generation == Id<SlotGenerationId>(10));
            REQUIRE(snapshot.Metadata().records[0].object->key[0] == std::byte{0x00});
            REQUIRE(ValidateSaveCloudRevisionMetadata(snapshot.Index(), Scope(), snapshot.Metadata()).HasValue());
        }

        TEST_CASE("Invalid bounds and duplicate records fail closed", "[unit][save][cloud-metadata]") {
            const auto index = Index();
            auto metadata = Metadata(index);
            metadata.records[1] = metadata.records[0];
            REQUIRE(ValidateSaveCloudRevisionMetadata(index, Scope(), metadata).HasError());
            const SaveCloudRevisionMetadataLimits limits{.maximumRecords = 1};
            REQUIRE(ValidateSaveCloudRevisionMetadata(index, Scope(), Metadata(index), limits).ErrorValue().code.Value() ==
                    SaveErrors::CloudMetadataLimitExceeded.code.Value());
            REQUIRE(ReconcileSaveCloudRevisionMetadata(index, Scope(), std::nullopt, 1, limits).HasError());
            REQUIRE(SaveCloudRevisionSnapshot::Create(index, Scope(), metadata).HasError());
        }
    }  // namespace
}  // namespace Horo::Runtime
