#include "Horo/Runtime/Save/SaveErrors.h"
#include "Horo/Runtime/Save/SaveSlotCommitTransaction.h"
#include "SaveTestUtils.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <functional>
#include <latch>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

namespace Horo::Runtime {
    namespace {
        using namespace Test;

        [[nodiscard]] Error InjectedFailure() {
            return MakeError(SaveErrors::StorageResultInvalid, "Injected durable-store interruption.");
        }

        [[nodiscard]] SaveSlotCatalogEntry Entry(const std::uint8_t generation) {
            return Test::Entry(4, generation);
        }

        [[nodiscard]] ImmutableSaveArchive Archive() {
            return {.bytes =
                        std::make_shared<const std::vector<std::byte>>(std::initializer_list<std::byte>{std::byte{0x48}, std::byte{0x53}})};
        }

        class FakeCommitStore final : public ISaveSlotCommitStore {
        public:
            class Lease final : public ISaveSlotOperationLease {
            public:
                explicit Lease(std::unique_lock<std::mutex> lock) : lock_(std::move(lock)) {}

            private:
                std::unique_lock<std::mutex> lock_;
            };

            std::mutex operationMutex;
            std::function<void()> onPrepare;
            bool emptyLease{};

            Result<std::unique_ptr<ISaveSlotOperationLease>> AcquireLease(const SaveStorageAddress &) override {
                if (emptyLease)
                    return Result<std::unique_ptr<ISaveSlotOperationLease>>::Success(nullptr);
                std::unique_lock lock(operationMutex, std::try_to_lock);
                if (!lock.owns_lock())
                    return Result<std::unique_ptr<ISaveSlotOperationLease>>::Failure(MakeError(SaveErrors::OperationInProgress));
                return Result<std::unique_ptr<ISaveSlotOperationLease>>::Success(std::make_unique<Lease>(std::move(lock)));
            }

            std::optional<SaveSlotCommitJournal> journal;
            std::optional<SaveSlotCatalogEntry> published;
            bool candidatePrepared{};
            bool retainedPrevious{};
            std::size_t failCall{};
            std::size_t calls{};
            std::size_t publishEffects{};
            std::size_t discardEffects{};
            bool publishBeforeFailure{};
            bool losePublishingAcknowledgement{};
            bool shortWrite{};
            std::vector<std::byte> partial;

            [[nodiscard]] Result<std::optional<SaveSlotCommitJournal>> LoadJournal(const SaveStorageAddress &) override {
                if (ShouldFail())
                    return Result<std::optional<SaveSlotCommitJournal>>::Failure(InjectedFailure());
                return Result<std::optional<SaveSlotCommitJournal>>::Success(journal);
            }

            [[nodiscard]] Result<void> StoreJournal(const SaveSlotCommitJournal &value) override {
                if (ShouldFail())
                    return Result<void>::Failure(InjectedFailure());
                journal = value;
                if (losePublishingAcknowledgement && value.phase == SaveSlotCommitPhase::Publishing)
                    return Result<void>::Failure(MakeError(SaveErrors::StorageVolumeUnavailable));
                return Result<void>::Success();
            }

            [[nodiscard]] Result<void> PrepareGeneration(const SaveSlotCommitJournal &, const ImmutableSaveArchive &archive) override {
                if (shortWrite) {
                    partial.push_back(archive.bytes->front());
                    return Result<void>::Failure(MakeError(SaveErrors::StorageDiskFull));
                }
                if (ShouldFail())
                    return Result<void>::Failure(InjectedFailure());
                if (onPrepare)
                    onPrepare();
                candidatePrepared = true;
                return Result<void>::Success();
            }

            [[nodiscard]] Result<SaveSlotCommitObservation> Observe(const SaveSlotCommitJournal &) override {
                if (ShouldFail())
                    return Result<SaveSlotCommitObservation>::Failure(InjectedFailure());
                return Result<SaveSlotCommitObservation>::Success({.published = published, .candidatePrepared = candidatePrepared});
            }

            [[nodiscard]] Result<void> PublishGeneration(const SaveSlotCommitJournal &value) override {
                const bool fails = ShouldFail();
                if (!candidatePrepared)
                    return Result<void>::Failure(InjectedFailure());
                if ((!fails || publishBeforeFailure) && (!published || *published != value.candidate)) {
                    retainedPrevious = !value.previous || published == value.previous;
                    published = value.candidate;
                    ++publishEffects;
                }
                if (fails)
                    return Result<void>::Failure(InjectedFailure());
                return Result<void>::Success();
            }

            [[nodiscard]] Result<void> DiscardPrepared(const SaveSlotCommitJournal &value) override {
                if (ShouldFail())
                    return Result<void>::Failure(InjectedFailure());
                if (published && *published == value.candidate)
                    return Result<void>::Failure(InjectedFailure());
                if (candidatePrepared || !partial.empty()) {
                    partial.clear();
                    candidatePrepared = false;
                    ++discardEffects;
                }
                return Result<void>::Success();
            }

            [[nodiscard]] Result<void> RemoveJournal(const SaveSlotCommitJournal &) override {
                if (ShouldFail())
                    return Result<void>::Failure(InjectedFailure());
                journal.reset();
                return Result<void>::Success();
            }

        private:
            [[nodiscard]] bool ShouldFail() {
                ++calls;
                return failCall != 0 && calls == failCall;
            }
        };

        void RequirePublishedRecoveryConverges(SaveSlotCommitTransaction &transaction, FakeCommitStore &store,
                                               const SaveSlotRecoveryAction expected) {
            CHECK(transaction.Recover(Address()).Value() == expected);
            CHECK(transaction.Recover(Address()).Value() == SaveSlotRecoveryAction::None);
            CHECK(store.publishEffects == 1);
            CHECK(store.discardEffects == 0);
        }

        TEST_CASE("Slot commits reject concurrent ownership and stale base generations", "[unit][save][slot-commit]") {
            FakeCommitStore store;
            store.published = Entry(1);
            SaveSlotCommitTransaction first(store), second(store);
            store.onPrepare = [&] {
                bool writeRejected = false, recoveryRejected = false;
                std::thread contender([&] {
                    const auto competing = second.Execute(12, Address(), Entry(1), Entry(3), Archive());
                    writeRejected =
                        competing.HasError() && competing.ErrorValue().code.Value() == SaveErrors::OperationInProgress.code.Value();
                    const auto recovery = second.Recover(Address());
                    recoveryRejected =
                        recovery.HasError() && recovery.ErrorValue().code.Value() == SaveErrors::OperationInProgress.code.Value();
                });
                contender.join();
                CHECK(writeRejected);
                CHECK(recoveryRejected);
                CHECK(store.discardEffects == 0);
                REQUIRE(store.journal.has_value());
                CHECK(store.journal->operation == 11);
            };
            REQUIRE(first.Execute(11, Address(), Entry(1), Entry(2), Archive()).HasValue());
            const auto stale = second.Execute(12, Address(), Entry(1), Entry(3), Archive());
            REQUIRE(stale.HasError());
            CHECK(stale.ErrorValue().code.Value() == SaveErrors::SlotCommitGenerationStale.code.Value());
            CHECK(store.published == Entry(2));
            CHECK(store.publishEffects == 1);
        }

        TEST_CASE("Concurrent writes cannot both publish from one base", "[unit][save][slot-commit]") {
            FakeCommitStore store;
            store.published = Entry(1);
            std::latch start{2};
            std::array<bool, 2> succeeded{};
            auto write = [&](const std::size_t index) {
                SaveSlotCommitTransaction transaction(store);
                start.arrive_and_wait();
                succeeded[index] =
                    transaction.Execute(11 + index, Address(), Entry(1), Entry(static_cast<std::uint8_t>(2 + index)), Archive()).HasValue();
            };
            std::thread first(write, 0), second(write, 1);
            first.join();
            second.join();
            CHECK(succeeded[0] != succeeded[1]);
            CHECK(store.publishEffects == 1);
            CHECK_FALSE(store.journal.has_value());
        }

        TEST_CASE("Empty operation leases fail before journal access", "[unit][save][slot-commit]") {
            FakeCommitStore store;
            store.emptyLease = true;
            SaveSlotCommitTransaction transaction(store);
            CHECK(transaction.Execute(11, Address(), std::nullopt, Entry(2), Archive()).HasError());
            CHECK(transaction.Recover(Address()).HasError());
            CHECK(store.calls == 0);
        }

        TEST_CASE("Slot commit publishes one complete generation and retains the previous generation", "[unit][save][slot-commit]") {
            FakeCommitStore store;
            store.published = Entry(1);
            SaveSlotCommitTransaction transaction(store);

            const auto result = transaction.Execute(11, Address(), Entry(1), Entry(2), Archive());

            REQUIRE(result.HasValue());
            CHECK_FALSE(result.Value().cleanupDeferred);
            REQUIRE(store.published);
            CHECK(store.published == Entry(2));
            CHECK(store.retainedPrevious);
            CHECK(store.publishEffects == 1);
            CHECK_FALSE(store.journal);
        }

        TEST_CASE("Every pre-publication interruption recovers without changing the visible generation", "[unit][save][slot-commit]") {
            // Calls 1..6 interrupt preflight, journal, prepare, or phase transitions before publication.
            for (std::size_t failCall = 1; failCall <= 6; ++failCall) {
                FakeCommitStore store;
                store.published = Entry(1);
                store.failCall = failCall;
                SaveSlotCommitTransaction transaction(store);

                REQUIRE(transaction.Execute(12, Address(), Entry(1), Entry(2), Archive()).HasError());
                CHECK(store.published == Entry(1));

                store.failCall = 0;
                const auto recovered = transaction.Recover(Address());
                REQUIRE(recovered.HasValue());
                CHECK((recovered.Value() == SaveSlotRecoveryAction::None ||
                       recovered.Value() == SaveSlotRecoveryAction::DiscardedUnpublished));
                CHECK(store.published == Entry(1));
                CHECK_FALSE(store.journal);
                CHECK(transaction.Recover(Address()).Value() == SaveSlotRecoveryAction::None);
                CHECK(store.discardEffects <= 1);
            }
        }

        TEST_CASE("Recovery retains ownership of a short write until cleanup succeeds across repeated cleanup failures",
                  "[unit][save][slot-commit][failure]") {
            FakeCommitStore store;
            store.published = Entry(1);
            store.shortWrite = true;
            const auto attempt = SaveSlotCommitTransaction(store).Execute(19, Address(), Entry(1), Entry(2), Archive());
            REQUIRE(attempt.HasError());
            CHECK(attempt.ErrorValue().code.Value() == SaveErrors::StorageDiskFull.code.Value());
            REQUIRE(store.journal);
            CHECK(store.journal->phase == SaveSlotCommitPhase::Preparing);
            CHECK_FALSE(store.candidatePrepared);
            REQUIRE(store.partial.size() == 1);

            // Replay observes the previous generation. Interrupt first the discard, then the journal removal.
            for (std::size_t failAt : {3U, 4U}) {
                store.failCall = store.calls + failAt;
                CHECK(SaveSlotCommitTransaction(store).Recover(Address()).HasError());
                REQUIRE(store.journal);
                CHECK(store.published == Entry(1));
                CHECK(store.publishEffects == 0);
            }
            store.failCall = 0;
            CHECK(SaveSlotCommitTransaction(store).Recover(Address()).Value() == SaveSlotRecoveryAction::DiscardedUnpublished);
            CHECK(store.partial.empty());
            CHECK(store.discardEffects == 1);
            CHECK_FALSE(store.journal);
            CHECK(SaveSlotCommitTransaction(store).Recover(Address()).Value() == SaveSlotRecoveryAction::None);
            CHECK(store.discardEffects == 1);
            CHECK(store.published == Entry(1));
        }

        TEST_CASE("Losing the publishing journal acknowledgement cannot report an ordinary failed save before replay commits it",
                  "[unit][save][slot-commit][failure]") {
            FakeCommitStore store;
            store.published = Entry(1);
            store.losePublishingAcknowledgement = true;
            const auto attempt = SaveSlotCommitTransaction(store).Execute(20, Address(), Entry(1), Entry(2), Archive());
            REQUIRE(attempt.HasError());
            CHECK(attempt.ErrorValue().code.Value() == SaveErrors::SlotCommitOutcomeUnknown.code.Value());
            REQUIRE(attempt.ErrorValue().cause);
            CHECK(attempt.ErrorValue().cause.Get()->code.Value() == SaveErrors::StorageVolumeUnavailable.code.Value());
            REQUIRE(store.journal);
            CHECK(store.journal->phase == SaveSlotCommitPhase::Publishing);
            CHECK(store.published == Entry(1));
            CHECK(store.publishEffects == 0);
            CHECK(SaveSlotCommitTransaction(store).Execute(21, Address(), Entry(1), Entry(3), Archive()).HasError());
            store.losePublishingAcknowledgement = false;
            CHECK(SaveSlotCommitTransaction(store).Recover(Address()).Value() == SaveSlotRecoveryAction::PublishedCandidate);
            CHECK(SaveSlotCommitTransaction(store).Recover(Address()).Value() == SaveSlotRecoveryAction::None);
            CHECK(store.retainedPrevious);
            CHECK(store.published == Entry(2));
            CHECK(store.publishEffects == 1);
        }

        TEST_CASE("A stale prepublication journal cannot authorize cleanup of the selected candidate",
                  "[unit][save][slot-commit][failure]") {
            for (const auto phase : {SaveSlotCommitPhase::Preparing, SaveSlotCommitPhase::Prepared}) {
                FakeCommitStore store;
                store.published = Entry(2);
                store.candidatePrepared = true;
                store.journal = SaveSlotCommitJournal{.operation = 22,
                                                      .address = Address(),
                                                      .previous = Entry(1),
                                                      .candidate = Entry(2),
                                                      .phase = phase};
                for (int restart = 0; restart < 2; ++restart) {
                    const auto result = SaveSlotCommitTransaction(store).Recover(Address());
                    REQUIRE(result.HasError());
                    CHECK(result.ErrorValue().code.Value() == SaveErrors::SlotCommitInvalid.code.Value());
                    CHECK(store.published == Entry(2));
                    CHECK(store.journal.has_value());
                    CHECK(store.discardEffects == 0);
                    CHECK(store.publishEffects == 0);
                }
            }
        }

        TEST_CASE("An outcome-unknown publication converges once and replay becomes a no-op", "[unit][save][slot-commit]") {
            FakeCommitStore store;
            store.published = Entry(1);
            store.failCall = 7;  // PublishGeneration fails after the durable Publishing journal.
            SaveSlotCommitTransaction transaction(store);

            const auto attempt = transaction.Execute(13, Address(), Entry(1), Entry(2), Archive());
            REQUIRE(attempt.HasError());
            CHECK(attempt.ErrorValue().code.Value() == SaveErrors::SlotCommitOutcomeUnknown.code.Value());
            CHECK(store.published == Entry(1));

            store.failCall = 0;
            REQUIRE(transaction.Recover(Address()).Value() == SaveSlotRecoveryAction::PublishedCandidate);
            CHECK(store.published == Entry(2));
            CHECK(store.publishEffects == 1);
            CHECK(transaction.Recover(Address()).Value() == SaveSlotRecoveryAction::None);
            CHECK(store.publishEffects == 1);
            CHECK(store.retainedPrevious);
        }

        TEST_CASE("Recovery finalizes a candidate already selected before journal advancement", "[unit][save][slot-commit]") {
            FakeCommitStore store;
            store.published = Entry(1);
            store.failCall = 8;  // Published generation is visible; advancing the journal fails.
            SaveSlotCommitTransaction transaction(store);

            REQUIRE(transaction.Execute(14, Address(), Entry(1), Entry(2), Archive()).HasError());
            REQUIRE(store.journal);
            CHECK(store.journal->phase == SaveSlotCommitPhase::Publishing);
            CHECK(store.published == Entry(2));

            store.failCall = 0;
            RequirePublishedRecoveryConverges(transaction, store, SaveSlotRecoveryAction::PublishedCandidate);
        }

        TEST_CASE("A publish error after replacement is reconciled without repeating the catalog mutation", "[unit][save][slot-commit]") {
            FakeCommitStore store;
            store.published = Entry(1);
            store.failCall = 7;
            store.publishBeforeFailure = true;
            SaveSlotCommitTransaction transaction(store);

            REQUIRE(transaction.Execute(18, Address(), Entry(1), Entry(2), Archive()).HasError());
            CHECK(store.published == Entry(2));
            CHECK(store.publishEffects == 1);

            store.failCall = 0;
            RequirePublishedRecoveryConverges(transaction, store, SaveSlotRecoveryAction::PublishedCandidate);
        }

        TEST_CASE("Cleanup failure cannot turn durable publication into failure or repeat publication", "[unit][save][slot-commit]") {
            FakeCommitStore store;
            store.failCall = 9;  // Journal removal only.
            SaveSlotCommitTransaction transaction(store);

            const auto committed = transaction.Execute(15, Address(), std::nullopt, Entry(2), Archive());
            REQUIRE(committed.HasValue());
            CHECK(committed.Value().cleanupDeferred);
            CHECK(store.published == Entry(2));
            REQUIRE(store.journal);
            CHECK(store.journal->phase == SaveSlotCommitPhase::Published);

            store.failCall = 0;
            RequirePublishedRecoveryConverges(transaction, store, SaveSlotRecoveryAction::FinalizedPublished);
        }

        TEST_CASE("Recovery refuses unrelated or incomplete publication evidence", "[unit][save][slot-commit]") {
            FakeCommitStore unrelated;
            unrelated.journal = SaveSlotCommitJournal{.operation = 16,
                                                      .address = Address(),
                                                      .previous = Entry(1),
                                                      .candidate = Entry(2),
                                                      .phase = SaveSlotCommitPhase::Publishing};
            unrelated.published = Entry(3);
            unrelated.candidatePrepared = true;
            SaveSlotCommitTransaction unrelatedTransaction(unrelated);
            CHECK(unrelatedTransaction.Recover(Address()).HasError());
            CHECK(unrelated.published == Entry(3));
            CHECK(unrelated.publishEffects == 0);

            FakeCommitStore incomplete;
            incomplete.journal = SaveSlotCommitJournal{.operation = 17,
                                                       .address = Address(),
                                                       .previous = Entry(1),
                                                       .candidate = Entry(2),
                                                       .phase = SaveSlotCommitPhase::Publishing};
            incomplete.published = Entry(1);
            SaveSlotCommitTransaction incompleteTransaction(incomplete);
            CHECK(incompleteTransaction.Recover(Address()).HasError());
            CHECK(incomplete.published == Entry(1));
        }
    }  // namespace
}  // namespace Horo::Runtime
