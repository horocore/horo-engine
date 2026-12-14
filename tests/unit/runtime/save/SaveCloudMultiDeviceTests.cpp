/**
 * @file SaveCloudMultiDeviceTests.cpp
 * @brief Two isolated Save installations share one scripted conditional cloud object.
 */

#include "Horo/Application/CloudSaveReplayQueue.h"
#include "Horo/Platform/NativeImmutableFileStorage.h"
#include "OwnedTestDirectory.h"
#include "PlatformCloudTestSupport.h"
#include "PlatformServicesFrontendTestSupport.h"
#include "SaveSlotLifecycleTestSupport.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace Horo::Runtime {
    namespace {
        namespace Cloud = Horo::PlatformServices;
        using Test::Id;
        using Queue = Application::CloudSaveReplayQueue;
        using State = Application::CloudSaveReplayState;
        using Outcome = Application::CloudSaveReplayOutcome;
        using Bytes = std::vector<std::byte>;

        /** @brief Stop the schedule at the exact failed admission or completion. */
        template <class T> T Checked(Result<T> result) {
            if (result.HasError())
                FAIL(result.ErrorValue().code.Value());
            return std::move(result).Value();
        }

        /** @brief Produce two distinct valid archives with independent canonical state from a common baseline. */
        Bytes Branch(std::uint8_t value) {
            const auto archive = SaveSlotLifecycleTest::ReadOwned(ArchiveReaderTest::MakeArchive().bytes);
            auto chunk = archive.Directory().Entries().front();
            const Bytes data(4, static_cast<std::byte>(value));
            chunk.decodedHash = ComputeSha256(data);
            auto manifest = archive.Manifest();
            manifest.canonicalState = ComputeCanonicalStateHash(data);
            const std::array chunks{PreservedSaveChunk{chunk, data}};
            const auto written =
                Checked(SaveArchiveContainerWriter::Write(archive.Header(), manifest, chunks, archive.Preamble().archiveFormatVersion));
            return {written.Bytes().begin(), written.Bytes().end()};
        }

        /** @brief Only the portable account and slot match. Catalogs, queue files and payloads are privately owned. */
        struct Device final {
            SaveSlotLifecycleTest::Fixture local;
            Tests::OwnedTestDirectory files{"save-cloud-device"};
            NativeDurableFileSystem disk;
            SaveCloudMetadataScope scope{local.Access().expected, Id<SaveCloudProviderId>(5), Id<SaveCloudAccountId>(6)};
            SaveCloudMutationId mutation;
            Bytes original;

            explicit Device(std::uint8_t identity) : mutation(Id<SaveCloudMutationId>(identity)) {
                local.Import(10);
                local.host.nextGeneration = identity;
                local.Import(10, Branch(identity));
                original = local.ExportBytes(10);
            }

            /** @brief Bind immutable entries under this device's own journal root. */
            Application::CloudSaveMutationJournal Journal(Application::CloudSaveTransport &transport) const {
                return Checked(Application::CloudSaveMutationJournal::Bind(Checked(Platform::CreateNativeImmutableFileStorage(files.Path(),
                                                                                                                              "journal")),
                                                                           transport));
            }

            /** @brief Enqueue without write capability, then discard the entire session before reconnecting. */
            void Offline() {
                const auto session = Cloud::Session();
                auto backend = std::make_shared<Cloud::NullPlatformServicesBackend>(session.ProviderGeneration());
                auto frontend =
                    Checked(Cloud::PlatformServicesFrontend::Create(backend, Checked(Cloud::ActivatePlatformServicesBackend(*backend, {})),
                                                                    session));
                auto transport = Checked(Application::CloudSaveTransport::Create(frontend, scope, *session.Subject(), local.Access()));
                const auto journal = Journal(transport);
                auto queue = Checked(Queue::Open(disk, files.Path() / "queue", journal, 1));
                const auto exported = Checked(local.owner->ExportVerified(local.Target(10), original.size()));
                const auto &row = exported.entry.publication;
                const Application::CloudSaveMutationIntent intent{.mutation = mutation,
                                                                  .slot = row.slot,
                                                                  .generation = row.generation,
                                                                  .parent = exported.parent,
                                                                  .archive = row.archiveContent,
                                                                  .upload = Application::CloudSaveUploadEvidence{ComputeSha256(original),
                                                                                                                 original.size()}};
                REQUIRE(Checked(queue.Enqueue(*local.owner, local.Access(), intent, 10, 5000, 2)).state == State::Pending);
                Cloud::RequireError(queue.Begin(*local.owner, local.Access(), mutation, 11), Cloud::FrontendErrors::NullProvider);
                CHECK(queue.Records().front().attempts == 0);
                CHECK(local.ExportBytes(10) == original);
            }
        };

        /** @brief One authenticated frontend lifetime. Reopening retains only the original device's durable Save evidence. */
        struct Connection final {
            Device &device;
            std::shared_ptr<Cloud::RoutingBackend> backend{std::make_shared<Cloud::RoutingBackend>()};
            Cloud::PlatformSessionSnapshot session;
            Cloud::PlatformServicesFrontend frontend;
            Application::CloudSaveTransport transport;
            Application::CloudSaveMutationJournal journal;
            Queue queue;

            Connection(Device &source, std::uint64_t generation, std::size_t limit)
                : device(source), session(Cloud::Session({7}, {generation})), frontend(Open(limit)),
                  transport(
                      Checked(Application::CloudSaveTransport::Create(frontend, device.scope, *session.Subject(), device.local.Access()))),
                  journal(device.Journal(transport)), queue(Checked(Queue::Open(device.disk, device.files.Path() / "queue", journal, 1))) {}

            /** @brief Advertise a single bounded conditional object, with a genuine frontend and request store. */
            Cloud::PlatformServicesFrontend Open(std::size_t limit) {
                backend->snapshot = Cloud::Capabilities(session.ProviderGeneration());
                auto &service = backend->snapshot.services[static_cast<std::size_t>(Cloud::PlatformServiceKind::Cloud)];
                service.limits.maxPayloadBytes = limit;
                service.cloudMutation = Cloud::MutationFacts();
                service.cloudMutation->maxNamespaceBytes = limit;
                service.cloudMutation->maxObjectCount = 1;
                service.cloudMutation->maxConcurrentMutations = 1;
                return Checked(Cloud::PlatformServicesFrontend::Create(backend, backend->snapshot, session));
            }

            /** @brief Both devices probe the absent head before either write commits. */
            Application::StagedCloudSaveUpload Prepare(const Application::CloudSaveReplayAttempt &attempt) {
                const auto probe = Checked(transport.ProbeUpload(1, attempt.mutation));
                const auto &handle = probe.Request().Handle();
                REQUIRE(backend->requests.MarkRunning(handle).HasValue());
                REQUIRE(backend->requests.CompleteFailure(handle, MakeError(Cloud::CloudObjectErrors::NotFound)).HasValue());
                auto recovered = Checked(
                    transport.ReconcileUpload(*device.local.owner, device.local.Access(), probe, Checked(backend->requests.Query(handle))));
                REQUIRE(recovered.retry);
                REQUIRE(recovered.retry->mutation.Intent() == attempt.mutation.Intent());
                REQUIRE(std::ranges::equal(recovered.retry->bytes.Bytes(), device.original));
                return std::move(*recovered.retry);
            }

            /** @brief Observe the one immutable winning object in the requesting subject's own session. */
            Cloud::PlatformRequestSnapshot<Cloud::CloudBlobReadResult> Read(
                const Application::CloudSaveRequest<Cloud::CloudBlobReadResult> &request, const Cloud::CloudBlobWriteRequest &winner,
                bool corrupt = false) {
                REQUIRE(backend->lastCloudRead);
                REQUIRE(backend->lastCloudRead->key == winner.key);
                REQUIRE(backend->lastCloudRead->maximumBytes >= winner.bytes.Bytes().size());
                auto bytes = winner.bytes;
                if (corrupt) {
                    Bytes damaged(bytes.Bytes().begin(), bytes.Bytes().end());
                    damaged.back() ^= std::byte{1};
                    bytes = Checked(Cloud::CloudBlobOwnedBytes::Copy(damaged));
                }
                const auto &handle = request.Handle();
                const auto subject = *session.Subject();
                const auto head = *Cloud::TestSupport::CloudCommit(winner).committedObject;
                REQUIRE(backend->requests.MarkRunning(handle).HasValue());
                REQUIRE(backend->requests
                            .CompleteSuccess(handle.Id(), handle.Generation(),
                                             Cloud::CloudBlobReadResult{subject, subject.SessionGeneration(), head, std::move(bytes)})
                            .HasValue());
                return Checked(backend->requests.Query(handle));
            }
        };

        /** @brief A conditional create remains pending until the test selects the provider's commit order. */
        struct Pending final {
            Connection &link;
            Application::CloudSaveReplayAttempt attempt;
            Application::CloudSaveRequest<Cloud::CloudMutationResult> request;

            explicit Pending(Connection &connection)
                : link(connection),
                  attempt(Checked(link.queue.Begin(*link.device.local.owner, link.device.local.Access(), link.device.mutation, 20))),
                  request(Checked(link.transport.DispatchMutation(2, attempt.mutation, link.Prepare(attempt).bytes))) {
                REQUIRE(link.backend->lastCloudWrite);
                REQUIRE(std::holds_alternative<Cloud::CloudCreateIfAbsent>(link.backend->lastCloudWrite->precondition));
                REQUIRE(link.backend->requests.MarkRunning(request.Handle()).HasValue());
            }

            /** @brief Provider commit and acknowledgement are independent. Failure of the losing CAS is definitive. */
            void Finish(bool committed) {
                auto &store = link.backend->requests;
                const auto &handle = request.Handle();
                if (committed)
                    REQUIRE(store.CompleteTimedOut(handle, MakeError(Cloud::RequestErrors::TimedOut)).HasValue());
                else
                    REQUIRE(store.CompleteFailure(handle, MakeError(Cloud::CloudObjectErrors::PreconditionFailed)).HasValue());
                auto &local = link.device.local;
                Cloud::RequireError(link.transport.PublishUploadConfirmation(*local.owner, local.Access(), attempt.mutation, request,
                                                                             Checked(store.Query(handle))),
                                    committed ? Cloud::RequestErrors::TimedOut : Cloud::CloudObjectErrors::PreconditionFailed);
                const auto outcome = committed ? Outcome::Unknown : Outcome::PermanentFailure;
                const auto result = Checked(link.queue.Resolve(local.Access(), attempt, 21, outcome));
                CHECK(result.state == (committed ? State::Reconciling : State::Failed));
                CHECK(result.attempts == 1);
                CHECK(link.queue.Begin(*local.owner, local.Access(), link.device.mutation, 22).HasError());
                CHECK(local.ExportBytes(10) == link.device.original);
            }
        };

        /** @brief Reconcile through an independent read after losing the provider receipt and reopening the local catalog. */
        void RecoverWinner(Device &winner, const Cloud::CloudBlobWriteRequest &remote) {
            winner.local.Reopen();
            Connection link(winner, 8, winner.original.size());
            REQUIRE(link.queue.Records().size() == 1);
            REQUIRE(link.queue.Records().front().state == State::Reconciling);
            const auto recovered = Checked(link.journal.Load(winner.mutation));
            REQUIRE(recovered);
            const Application::CloudSaveReplayAttempt attempt{*recovered, link.queue.Records().front().attempts};
            const auto probe = Checked(link.transport.ProbeUpload(3, *recovered));
            const auto damaged = link.Read(probe.Request(), remote, true);
            auto &local = winner.local;
            Cloud::RequireError(link.transport.ReconcileUpload(*local.owner, local.Access(), probe, damaged),
                                Cloud::CloudObjectErrors::IntegrityMismatch);
            CHECK(link.queue.Records().front().state == State::Reconciling);
            CHECK(local.ExportBytes(10) == winner.original);
            const auto interrupted = Checked(link.transport.ProbeUpload(4, *recovered));
            const auto &handle = interrupted.Request().Handle();
            REQUIRE(link.backend->requests.MarkRunning(handle).HasValue());
            REQUIRE(link.frontend.RequestCancel(handle).HasValue());
            REQUIRE(link.backend->requests.CompleteCancelled(handle, MakeError(Cloud::RequestErrors::Cancelled)).HasValue());
            Cloud::RequireError(link.transport.ReconcileUpload(*local.owner, local.Access(), interrupted,
                                                               Checked(link.backend->requests.Query(handle))),
                                Cloud::RequestErrors::Cancelled);
            CHECK(link.queue.Records().front().state == State::Reconciling);
            CHECK(local.ExportBytes(10) == winner.original);
            const auto fresh = Checked(link.transport.ProbeUpload(5, *recovered));
            const auto clean = link.Read(fresh.Request(), remote);
            const auto result = Checked(link.transport.ReconcileUpload(*local.owner, local.Access(), fresh, clean));
            CHECK_FALSE(result.retry);
            const auto confirmed = Checked(link.queue.ConfirmUpload(*local.owner, local.Access(), attempt, 23));
            CHECK(confirmed.state == State::Confirmed);
            CHECK(confirmed.attempts == 1);
            CHECK_FALSE(link.backend->lastCloudWrite);
            CHECK_FALSE(link.backend->lastCloudDelete);
            CHECK(link.backend->TotalCalls() == 3);
            CHECK(link.backend->cancelCalls == 1);
            local.Reopen();
            const auto pair = Checked(local.owner->ReadCloudRevision(local.Access(), winner.scope));
            CHECK(pair.Metadata().records.front().lastConfirmed == winner.mutation);
            CHECK(local.ExportBytes(10) == winner.original);
        }

        /** @brief A different authenticated account cannot find the interrupted upload on the same installation. */
        void CheckAccountIsolation(Device &device, std::size_t limit) {
            Connection owner(device, 8, limit);
            auto scope = device.scope;
            scope.account = Id<SaveCloudAccountId>(33);
            const auto session =
                Cloud::Session({7}, {9}, Cloud::PlatformSessionPhase::Active, Cloud::PlatformSessionAccessState::Granted, std::byte{33});
            auto other = Checked(Cloud::PlatformServicesFrontend::Create(owner.backend, owner.backend->snapshot, session));
            auto transport = Checked(Application::CloudSaveTransport::Create(other, scope, *session.Subject(), device.local.Access()));
            const auto journal = device.Journal(transport);
            const auto queue = Checked(Queue::Open(device.disk, device.files.Path() / "queue", journal, 1));
            CHECK(queue.Records().empty());
            CHECK_FALSE(Checked(journal.Load(device.mutation)));
            const auto original = Checked(owner.journal.Load(device.mutation));
            REQUIRE(original);
            Cloud::RequireError(transport.ProbeUpload(3, *original), SaveErrors::CloudMetadataStale);
            CHECK(owner.backend->TotalCalls() == 0);
        }

        TEST_CASE("Two offline installations race a single create and recover a lost winning response",
                  "[unit][save][cloud-transport][cloud-multi-device]") {
            Device first(110);
            Device second(120);
            first.Offline();
            second.Offline();
            REQUIRE(first.original != second.original);
            const bool leftWins = GENERATE(true, false);
            auto &winner = leftWins ? first : second;
            auto &loser = leftWins ? second : first;
            const auto limit = std::max(first.original.size(), second.original.size());
            const auto start = std::chrono::steady_clock::now();
            const auto remote = [&] {
                Connection one(first, 6, limit);
                Connection two(second, 7, limit);
                Pending left(one);
                Pending right(two);
                const auto &a = *one.backend->lastCloudWrite;
                const auto &b = *two.backend->lastCloudWrite;
                REQUIRE(a.key == b.key);
                REQUIRE(a.mutation != b.mutation);
                std::optional<Cloud::CloudBlobWriteRequest> selected;
                const auto create = [&](Pending &pending) {
                    const bool absent = !selected;
                    if (absent)
                        selected = *pending.link.backend->lastCloudWrite;
                    pending.Finish(absent);
                };
                create(leftWins ? left : right);
                create(leftWins ? right : left);
                CHECK(one.backend->TotalCalls() == 2);
                CHECK(two.backend->TotalCalls() == 2);
                REQUIRE(selected);
                return std::move(*selected);
            }();
            REQUIRE(std::ranges::equal(remote.bytes.Bytes(), winner.original));
            CheckAccountIsolation(winner, limit);
            RecoverWinner(winner, remote);
            loser.local.Reopen();
            Connection other(loser, 9, limit);
            REQUIRE(other.queue.Records().size() == 1);
            CHECK(other.queue.Records().front().state == State::Failed);
            auto &local = loser.local;
            const auto pair = Checked(local.owner->ReadCloudRevision(local.Access(), loser.scope));
            const auto target = local.Target(10);
            const auto refresh = Checked(other.transport.RefreshForInspection(5, target.address.slot, limit));
            const auto snapshot = other.Read(refresh.Request(), remote);
            const auto comparison = Checked(other.transport.InspectDownload(*local.owner, refresh, snapshot, target, pair));
            CHECK(comparison.relation == SaveCloudHeadRelation::Diverged);
            CHECK_FALSE(comparison.equivalentGameplay);
            CHECK_FALSE(other.backend->lastCloudWrite);
            CHECK_FALSE(other.backend->lastCloudDelete);
            CHECK(local.ExportBytes(10) == loser.original);
            CHECK(std::ranges::equal(remote.bytes.Bytes(), winner.original));
            const auto duration = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start);
            std::cout << "cloud_qualification=null_and_scripted_cas devices=2 objects=1 max_object_bytes=" << limit
                      << " concurrent_write_payload_bytes=" << first.original.size() + second.original.size()
                      << " attempts_per_device=1 retry_limit=2 recovery_reads=3 race_and_reopen_us=" << duration.count() << '\n';
        }

        TEST_CASE("A reduced provider limit and quota failures cannot consume unbounded offline retries",
                  "[unit][save][cloud-transport][cloud-multi-device]") {
            Device device(110);
            device.Offline();
            auto &local = device.local;
            {
                Connection small(device, 6, device.original.size() - 1);
                Cloud::RequireError(small.queue.Begin(*local.owner, local.Access(), device.mutation, 20),
                                    Cloud::CloudObjectErrors::PayloadTooLarge);
                CHECK(small.queue.Records().front().attempts == 0);
                CHECK(small.backend->TotalCalls() == 0);
            }
            Connection link(device, 7, device.original.size());
            link.backend->cloudWriteFailure = MakeError(Cloud::CloudObjectErrors::QuotaExceeded);
            std::uint64_t now = 30;
            for (std::uint8_t number = 1; number <= 2; ++number) {
                const auto attempt = Checked(link.queue.Begin(*local.owner, local.Access(), device.mutation, now));
                REQUIRE(attempt.number == number);
                const auto staged = link.Prepare(attempt);
                Cloud::RequireError(link.transport.DispatchMutation(2, attempt.mutation, staged.bytes),
                                    Cloud::CloudObjectErrors::QuotaExceeded);
                const auto record = Checked(link.queue.Resolve(local.Access(), attempt, now, Outcome::ProvenNotCommitted));
                if (number == 1) {
                    REQUIRE(record.state == State::Pending);
                    REQUIRE(record.due > now);
                    Cloud::RequireError(link.queue.Begin(*local.owner, local.Access(), device.mutation, record.due - 1),
                                        SaveErrors::OperationInProgress);
                    now = record.due;
                } else {
                    CHECK(record.state == State::Failed);
                }
            }
            CHECK(link.queue.Begin(*local.owner, local.Access(), device.mutation, now + 1).HasError());
            CHECK_FALSE(link.backend->lastCloudWrite);
            CHECK_FALSE(link.backend->lastCloudDelete);
            local.Reopen();
            CHECK(local.ExportBytes(10) == device.original);
        }
    }  // namespace
}  // namespace Horo::Runtime
