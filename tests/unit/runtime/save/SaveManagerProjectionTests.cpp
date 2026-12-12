#include "Horo/Runtime/Save/SaveErrors.h"
#include "Horo/Runtime/Save/SaveManagerProjection.h"
#include "SaveCatalogTestUtils.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <string>
#include <utility>
#include <vector>

namespace Horo::Runtime {
    namespace {
        using namespace Test;

        struct ProjectionFixture final {
            SaveNamespaceBindingSnapshot binding{.active = CatalogNamespace(),
                                                 .state = SaveNamespaceBindingState::Available,
                                                 .revision = 7};
            SaveSlotIndex catalog{.revision = 11, .entries = {Entry(1, 10), Entry(2, 20), Entry(3, 30)}};
            std::vector<SaveManagerProfileSource> profiles{{*binding.active, true}};
            std::vector<SaveManagerSlotAssessment> assessments{{Id<SaveGameSlotId>(1), Id<SlotGenerationId>(10),
                                                                SaveManagerCompatibility::Direct, SaveManagerIntegrity::Verified},
                                                               {Id<SaveGameSlotId>(3), Id<SlotGenerationId>(30),
                                                                SaveManagerCompatibility::Unsupported,
                                                                SaveManagerIntegrity::VerificationRequired}};
            std::vector<SaveManagerOperationSource> operations;
            std::vector<SaveManagerDiagnostic> diagnostics;
            std::uint64_t publicationRevision{13};

            [[nodiscard]] SaveManagerProjectionInput Input() const {
                return {binding, catalog, publicationRevision, profiles, assessments, operations, diagnostics};
            }
        };

        TEST_CASE("Manager projection owns detached values without retaining source mutations or raw errors",
                  "[unit][save][manager-projection]") {
            ProjectionFixture source;
            source.catalog.entries[0].display.displayName = "Alpha";
            source.catalog.entries[1].display.displayName = "München";
            source.operations.push_back({.snapshot = {.operation = 42,
                                                      .kind = SaveOperationKind::Load,
                                                      .state = SaveOperationState::Failed,
                                                      .stage = SaveOperationStage::VerifyingArchive,
                                                      .progress = {.completedUnits = 1, .totalUnits = 4},
                                                      .terminalError = MakeError(SaveErrors::SlotIndexCorrupt)},
                                         .slot = Id<SaveGameSlotId>(1),
                                         .generation = Id<SlotGenerationId>(10),
                                         .failureCategory = SaveManagerDiagnosticKind::Storage});
            source.diagnostics.push_back({.kind = SaveManagerDiagnosticKind::Corrupt, .slot = Id<SaveGameSlotId>(3)});
            REQUIRE(source.operations.front().snapshot.IsTerminal());
            auto projection = SaveManagerProjection::Create(source.Input()).Value();
            auto retained = projection;
            source.catalog.entries[0].display.displayName = "Changed";
            source.catalog.entries.clear();
            source.operations.clear();

            REQUIRE(retained.Profiles().size() == 1);
            REQUIRE(retained.Profiles()[0].active);
            REQUIRE(retained.Operations().size() == 1);
            REQUIRE(retained.Operations()[0].failureCategory == SaveManagerDiagnosticKind::Storage);
            REQUIRE(retained.Operations()[0].progress.Fraction() == 0.25);
            REQUIRE(retained.Diagnostics().size() == 1);
            REQUIRE(retained.Detail(Id<SaveGameSlotId>(1))->displayName == "Alpha");
            REQUIRE(retained.Detail(Id<SaveGameSlotId>(2))->displayName == "München");
            REQUIRE_FALSE(retained.Detail(Id<SaveGameSlotId>(9)));
        }

        TEST_CASE("Manager rejects contradictory publication evidence and missing operation revisions",
                  "[unit][save][manager-projection]") {
            ProjectionFixture source;
            source.operations.push_back({.snapshot = {.operation = 7}});
            auto &snapshot = source.operations.front().snapshot;
            SECTION("missing revision") {
                snapshot.revision = 0;
            }
            SECTION("commit before terminal publication") {
                snapshot.commit = SaveOperationCommitOutcome::Committed;
            }
            SECTION("cancelled after publication") {
                snapshot.state = SaveOperationState::Cancelled;
                snapshot.commit = SaveOperationCommitOutcome::Committed;
            }
            SECTION("ambiguous success") {
                snapshot.state = SaveOperationState::Completed;
                snapshot.commit = SaveOperationCommitOutcome::Unknown;
            }
            CHECK(SaveManagerProjection::Create(source.Input()).HasError());
        }

        TEST_CASE("Manager cancellation requires the exact still-cancellable publication", "[unit][save][manager-projection]") {
            ProjectionFixture source;
            source.operations.push_back({.snapshot = {.operation = 7,
                                                      .kind = SaveOperationKind::Load,
                                                      .state = SaveOperationState::Running,
                                                      .stage = SaveOperationStage::ReadyToCommit,
                                                      .revision = 4},
                                         .slot = Id<SaveGameSlotId>(1),
                                         .generation = Id<SlotGenerationId>(10),
                                         .elapsedMilliseconds = 81});
            const auto view = SaveManagerProjection::Create(source.Input()).Value();
            const auto intent = view.CancelIntent(7).Value();
            CHECK(view.Operations().front().elapsedMilliseconds == 81);
            CHECK(view.Operations().front().cancellation == SaveManagerCancellation::Available);
            CHECK(view.ValidateCancelIntent(intent).HasValue());
            CHECK(view.CancelIntent(0).HasError());
            CHECK(view.CancelIntent(8).HasError());
            auto forged = intent;
            forged.generation = Id<SlotGenerationId>(11);
            CHECK(view.ValidateCancelIntent(forged).HasError());
            auto &operation = source.operations.front().snapshot;
            auto expected = SaveManagerCancellation::Unavailable;
            SECTION("Earlier cancellation already won") {
                operation.cancellationRequested = true;
                operation.cancellationReason = SaveCancellationReason::Caller;
                expected = SaveManagerCancellation::Requested;
            }
            SECTION("Activation gate wins even over an inconsistent cancellable flag") {
                operation.stage = SaveOperationStage::ApplyingState;
                expected = SaveManagerCancellation::CommitLocked;
            }
            SECTION("Publication has begun") {
                operation.kind = SaveOperationKind::Save;
                operation.stage = SaveOperationStage::CommitStarted;
                operation.cancellable = false;
                expected = SaveManagerCancellation::CommitLocked;
            }
            SECTION("Producer has disabled cancellation") {
                operation.cancellable = false;
            }
            SECTION("A terminal operation cannot be cancelled even with the default flag") {
                operation.state = SaveOperationState::Cancelled;
            }
            SECTION("A fresh publication requires fresh intent") {
                ++source.publicationRevision;
                expected = SaveManagerCancellation::Available;
            }
            SECTION("Changed operation revision invalidates stale intent independently") {
                ++operation.revision;
                expected = SaveManagerCancellation::Available;
            }
            const auto current = SaveManagerProjection::Create(source.Input()).Value();
            CHECK(current.Operations().front().cancellation == expected);
            CHECK(current.CancelIntent(7).HasValue() == (expected == SaveManagerCancellation::Available));
            CHECK(current.ValidateCancelIntent(intent).HasError());
        }

        TEST_CASE("Host completion delivery survives panel detachment without crossing publications or profiles",
                  "[unit][save][manager-projection]") {
            ProjectionFixture source;
            source.operations.push_back({.snapshot = {.operation = 21}});
            SaveManagerCompletionObserver observer(SaveManagerProjection::Create(source.Input()).Value(), 21);
            {
                const auto panel = SaveManagerProjection::Create(source.Input()).Value();
                REQUIRE_FALSE(observer.Take(panel).Value());
            }
            auto &snapshot = source.operations.front().snapshot;
            CHECK_FALSE(snapshot.cancellationRequested);
            snapshot.state = SaveOperationState::Running;
            snapshot.stage = SaveOperationStage::CapturingSnapshot;
            ++snapshot.revision;
            ++source.publicationRevision;
            const auto running = SaveManagerProjection::Create(source.Input()).Value();
            REQUIRE_FALSE(observer.Take(running).Value());
            snapshot.state = SaveOperationState::Completed;
            snapshot.stage = SaveOperationStage::CommitStarted;
            snapshot.commit = SaveOperationCommitOutcome::Committed;
            CHECK(observer.Take(SaveManagerProjection::Create(source.Input()).Value()).HasError());
            ++snapshot.revision;
            ++source.publicationRevision;
            ++source.binding.revision;
            CHECK(observer.Take(SaveManagerProjection::Create(source.Input()).Value()).HasError());
            --source.binding.revision;
            const auto completed = SaveManagerProjection::Create(source.Input()).Value();
            const auto notice = observer.Take(completed).Value();
            REQUIRE(notice);
            CHECK(notice->message == SaveManagerFeedbackMessage::Completed);
            CHECK(notice->surface == SaveManagerFeedbackSurface::Notification);
            CHECK(notice->row.operation == 21);
            CHECK_FALSE(observer.Take(completed).Value());
            ++source.publicationRevision;
            CHECK_FALSE(observer.Take(SaveManagerProjection::Create(source.Input()).Value()).Value());
        }

        TEST_CASE("A completion observer rejects a substituted load generation but accepts a committed save generation",
                  "[unit][save][manager-projection]") {
            for (const auto kind : {SaveOperationKind::Load, SaveOperationKind::Save}) {
                ProjectionFixture source;
                source.operations.push_back({.snapshot = {.operation = 7, .kind = kind},
                                             .slot = Id<SaveGameSlotId>(1),
                                             .generation = Id<SlotGenerationId>(10)});
                SaveManagerCompletionObserver observer(SaveManagerProjection::Create(source.Input()).Value(), 7);
                auto &operation = source.operations.front();
                operation.snapshot.state = SaveOperationState::Completed;
                operation.snapshot.stage = kind == SaveOperationKind::Save ? SaveOperationStage::CommitStarted
                                                                           : SaveOperationStage::ApplyingState;
                operation.snapshot.commit = SaveOperationCommitOutcome::Committed;
                ++operation.snapshot.revision;
                operation.generation = Id<SlotGenerationId>(11);
                CHECK(observer.Take(SaveManagerProjection::Create(source.Input()).Value()).HasError());
                ++source.publicationRevision;
                const auto result = observer.Take(SaveManagerProjection::Create(source.Input()).Value());
                if (kind == SaveOperationKind::Load)
                    CHECK(result.HasError());
                else {
                    REQUIRE(result.HasValue());
                    REQUIRE(result.Value());
                    CHECK(result.Value()->row.generation == operation.generation);
                }
            }
        }

        TEST_CASE("Manager failure feedback uses only closed actionable localization identities",
                  "[unit][save][manager-projection]") {
            using Diagnostic = SaveManagerDiagnosticKind;
            using enum SaveManagerFeedbackMessage;
            constexpr std::array actions{std::pair{Diagnostic::Storage, CheckStorage},
                                         std::pair{Diagnostic::Corrupt, CheckBackup},
                                         std::pair{Diagnostic::Incompatible, CheckCompatibility},
                                         std::pair{Diagnostic::Conflict, ResolveConflict},
                                         std::pair{Diagnostic::Quota, FreeSpace},
                                         std::pair{Diagnostic::Unknown, ReviewDiagnostics}};
            for (const auto &[category, message] : actions) {
                ProjectionFixture source;
                source.operations.push_back({.snapshot = {.operation = 8,
                                                          .state = SaveOperationState::Failed,
                                                          .stage = SaveOperationStage::WritingTemporary,
                                                          .terminalError = MakeError(SaveErrors::SlotIndexCorrupt, "private context")},
                                             .slot = Id<SaveGameSlotId>(1),
                                             .generation = Id<SlotGenerationId>(10),
                                             .failureCategory = category});
                const auto view = SaveManagerProjection::Create(source.Input()).Value();
                SaveManagerCompletionObserver observer(view, 8);
                const auto notice = observer.Take(view).Value();
                REQUIRE(notice);
                CHECK(notice->message == message);
                CHECK(notice->row.generation == source.operations.front().generation);
                const auto expected =
                    category == Diagnostic::Conflict ? SaveManagerFeedbackSurface::Modal : SaveManagerFeedbackSurface::Snackbar;
                CHECK(notice->surface == expected);
            }
        }

        TEST_CASE("Manager feedback keeps uncertain publication and elapsed deadline distinct from cancellation",
                  "[unit][save][manager-projection]") {
            ProjectionFixture source;
            source.operations.push_back({.snapshot = {.operation = 7, .state = SaveOperationState::Cancelled}});
            auto &operation = source.operations.front().snapshot;
            auto expected = SaveManagerFeedbackMessage::Cancelled;
            auto surface = SaveManagerFeedbackSurface::Notification;
            SECTION("Ordinary cancellation") {
                operation.cancellationReason = SaveCancellationReason::Caller;
            }
            SECTION("Cooperative deadline") {
                operation.cancellationReason = SaveCancellationReason::Deadline;
                expected = SaveManagerFeedbackMessage::DeadlineExceeded;
                surface = SaveManagerFeedbackSurface::Snackbar;
            }
            SECTION("Publication needs verification before any recovery advice") {
                operation.state = SaveOperationState::Failed;
                operation.stage = SaveOperationStage::CommitStarted;
                operation.commit = SaveOperationCommitOutcome::Unknown;
                source.operations.front().failureCategory = SaveManagerDiagnosticKind::Quota;
                expected = SaveManagerFeedbackMessage::VerifyPublication;
                surface = SaveManagerFeedbackSurface::Modal;
            }
            const auto view = SaveManagerProjection::Create(source.Input()).Value();
            SaveManagerCompletionObserver observer(view, 7);
            const auto notice = observer.Take(view).Value();
            REQUIRE(notice);
            CHECK(notice->message == expected);
            CHECK(notice->surface == surface);
            CHECK_FALSE(observer.Take(view).Value());
        }

        TEST_CASE("Manager pages are bounded and cursors bind exact publication and filter", "[unit][save][manager-projection]") {
            ProjectionFixture source;
            source.catalog.entries[0].display.displayName = "slot-a";
            source.catalog.entries[1].display.displayName = "other";
            source.catalog.entries[2].display.displayName = "slot-c";
            const auto projection = SaveManagerProjection::Create(source.Input()).Value();
            SaveManagerPageRequest request{.filter = {.nameContains = "slot"}, .maximumRows = 1};
            const auto first = projection.Page(request).Value();
            REQUIRE(first.totalMatches == 2);
            REQUIRE(first.rows.size() == 1);
            REQUIRE(first.rows[0].slot == Id<SaveGameSlotId>(1));
            REQUIRE(first.next);
            request.cursor = first.next;
            const auto second = projection.Page(request).Value();
            REQUIRE(second.rows.size() == 1);
            REQUIRE(second.rows[0].slot == Id<SaveGameSlotId>(3));
            REQUIRE_FALSE(second.next);

            request.filter.nameContains = "other";
            REQUIRE(projection.Page(request).ErrorValue().code.Value() == SaveErrors::ManagerProjectionStale.code.Value());
            request.filter.nameContains = "slot";
            ++source.publicationRevision;
            const auto refreshed = SaveManagerProjection::Create(source.Input()).Value();
            REQUIRE(refreshed.Page(request).ErrorValue().code.Value() == SaveErrors::ManagerProjectionStale.code.Value());
            request.cursor->nextMatch = 99;
            REQUIRE(projection.Page(request).ErrorValue().code.Value() == SaveErrors::ManagerProjectionInvalid.code.Value());
        }

        TEST_CASE("Manager commands carry catalog and generation preconditions", "[unit][save][manager-projection]") {
            ProjectionFixture source;
            const auto oldView = SaveManagerProjection::Create(source.Input()).Value();
            const auto command = oldView.Command(SaveManagerCommandKind::Delete, Id<SaveGameSlotId>(1)).Value();
            REQUIRE(oldView.ValidateCommand(command).HasValue());
            REQUIRE(command.expectedSnapshot.catalogRevision == 11);
            REQUIRE(command.expectedSnapshot.bindingRevision == 7);
            REQUIRE(command.expectedGeneration == Id<SlotGenerationId>(10));
            REQUIRE(oldView.Command(SaveManagerCommandKind::Load, Id<SaveGameSlotId>(9)).ErrorValue().code.Value() ==
                    SaveErrors::ManagerProjectionStale.code.Value());

            source.catalog.revision = 12;
            source.catalog.entries[0] = Entry(1, 11);
            source.assessments[0].generation = Id<SlotGenerationId>(11);
            ++source.publicationRevision;
            const auto newView = SaveManagerProjection::Create(source.Input()).Value();
            REQUIRE(newView.ValidateCommand(command).ErrorValue().code.Value() == SaveErrors::ManagerProjectionStale.code.Value());
            auto forged = newView.Command(SaveManagerCommandKind::Load, Id<SaveGameSlotId>(1)).Value();
            forged.expectedGeneration = Id<SlotGenerationId>(10);
            REQUIRE(newView.ValidateCommand(forged).ErrorValue().code.Value() == SaveErrors::ManagerProjectionStale.code.Value());
            ++source.binding.revision;
            ++source.publicationRevision;
            REQUIRE(SaveManagerProjection::Create(source.Input()).Value().ValidateCommand(forged).HasError());
        }

        TEST_CASE("Manager rejects stale assessments, malformed source and excessive input before copy",
                  "[unit][save][manager-projection]") {
            ProjectionFixture source;
            source.assessments[0].generation = Id<SlotGenerationId>(99);
            REQUIRE(SaveManagerProjection::Create(source.Input()).ErrorValue().code.Value() ==
                    SaveErrors::ManagerProjectionStale.code.Value());
            source.assessments[0].generation = Id<SlotGenerationId>(10);
            source.assessments.push_back(source.assessments[0]);
            REQUIRE(SaveManagerProjection::Create(source.Input()).HasError());
            source.assessments.pop_back();
            source.catalog.entries[0].publication.slot = {};
            REQUIRE(SaveManagerProjection::Create(source.Input()).ErrorValue().code.Value() ==
                    SaveErrors::ManagerProjectionInvalid.code.Value());
            source.catalog.entries[0] = Entry(1, 10);
            REQUIRE(SaveManagerProjection::Create(source.Input(), {.maximumSlots = 2}).ErrorValue().code.Value() ==
                    SaveErrors::ManagerProjectionLimitExceeded.code.Value());
            source.binding.active.reset();
            REQUIRE(SaveManagerProjection::Create(source.Input()).HasError());
        }

        TEST_CASE("Profile rows cannot cross product scope or mark the active profile unavailable", "[unit][save][manager-projection]") {
            ProjectionFixture source;
            SaveNamespaceId second = *source.binding.active;
            second.owner = ServerWorldOwner{Id<ServerStorageOwnerId>(4)};
            source.profiles.push_back({second, true});
            const auto projection = SaveManagerProjection::Create(source.Input()).Value();
            REQUIRE(projection.Profiles().size() == 2);
            REQUIRE(projection.Profiles()[0].active);
            REQUIRE_FALSE(projection.Profiles()[1].active);
            source.profiles[0].available = false;
            REQUIRE(SaveManagerProjection::Create(source.Input()).HasError());
            source.profiles[0].available = true;
            source.profiles[1].namespaceId.product = Id<ProductStorageId>(9);
            REQUIRE(SaveManagerProjection::Create(source.Input()).HasError());
        }

        TEST_CASE("Manager page limits and typed filters are cross-platform deterministic", "[unit][save][manager-projection]") {
            ProjectionFixture source;
            source.catalog.entries[0].display.displayName = "München/Slot";
            source.catalog.entries[1].display.displayName = "München\\Slot";
            source.catalog.entries[2].publication.cloudState = SaveSlotCloudState::Conflict;
            const auto projection = SaveManagerProjection::Create(source.Input()).Value();
            SaveManagerPageRequest request{.filter = {.cloud = SaveSlotCloudState::Conflict}, .maximumRows = 1};
            REQUIRE(projection.Page(request).Value().rows[0].slot == Id<SaveGameSlotId>(3));
            request.filter = {.nameContains = "München/"};
            REQUIRE(projection.Page(request).Value().totalMatches == 1);
            request.filter.nameContains = std::string(257, 'x');
            REQUIRE(projection.Page(request).HasError());
            request.filter.nameContains = std::string(1, static_cast<char>(0xff));
            REQUIRE(projection.Page(request).HasError());
            request.filter = {};
            request.maximumRows = 129;
            REQUIRE(projection.Page(request).HasError());
            request.maximumRows = 0;
            REQUIRE(projection.Page(request).HasError());
        }
    }  // namespace
}  // namespace Horo::Runtime
