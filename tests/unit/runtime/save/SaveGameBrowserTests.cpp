#include "Horo/Runtime/Save/SaveErrors.h"
#include "Horo/Runtime/Save/SaveGameBrowser.h"
#include "SaveCatalogTestUtils.h"

#include <catch2/catch_test_macros.hpp>
#include <vector>

namespace Horo::Runtime {
    namespace {
        using namespace Test;

        /** @brief Uses the real command policy and arbiter without a storage adapter. */
        struct Fixture final {
            std::vector<SaveManagerSlotAssessment> assessments{
                {Id<SaveGameSlotId>(1), Id<SlotGenerationId>(10), SaveManagerCompatibility::Direct, SaveManagerIntegrity::Verified}};
            SaveCommandHostState host{.binding = {.active = CatalogNamespace(),
                                                  .state = SaveNamespaceBindingState::Available,
                                                  .revision = 7},
                                      .catalog = {.revision = 11, .entries = {Entry(1, 10), Entry(2, 20)}},
                                      .assessments = assessments,
                                      .authority = SaveCommandAuthority::Authorized,
                                      .runtime = SaveCommandRuntimeState::ActiveGameplay,
                                      .runtimeRevision = 13};
            SaveOperationArbiter arbiter = CreateSaveOperationArbiter({8}).Value();
            SaveCommands commands{Policy(), host, arbiter};

            static CookedSaveProjectPolicy Policy() {
                SaveProjectPolicy policy;
                policy.modes[static_cast<std::size_t>(SavePolicyMode::Manual)] = {.enabled = true,
                                                                                  .rotation = {.maximumRetainedSlots = 3},
                                                                                  .presentation = {
                                                                                      .confirmation = SaveConfirmationPolicy::OnOverwrite}};
                policy.modes[static_cast<std::size_t>(SavePolicyMode::Load)] = {.enabled = true};
                return CookedSaveProjectPolicy::Create(policy, SaveRuntimeCapabilities::AllSupported()).Value();
            }

            SaveManagerProjection View(std::uint64_t publication = 1, std::span<const SaveManagerOperationSource> operations = {}) const {
                const SaveManagerProfileSource profile{*host.binding.active, true};
                return SaveManagerProjection::Create(
                           {host.binding, host.catalog, publication, std::span{&profile, 1}, assessments, operations, {}})
                    .Value();
            }
        };

        SaveOperationDescriptor Operation(OperationId id = 1, SaveOperationKind kind = SaveOperationKind::Save) {
            return {.operation = id, .kind = kind, .maximumCompletionCallbacks = 4};
        }

        template <typename T> void CheckError(const Result<T> &result, const ErrorCodeDescriptor &error) {
            REQUIRE(result.HasError());
            CHECK(result.ErrorValue().code.Value() == error.code.Value());
        }

        TEST_CASE("Save browser follows stable generations across sorted pages and exposes runtime UI focus", "[save][browser]") {
            Fixture f;
            const auto view = f.View();
            auto browser = SaveGameBrowser::Open(view, f.host.runtimeRevision).Value();
            REQUIRE(browser.Page().rows.size() == 2);
            REQUIRE(browser.Item(0));
            const auto first = *browser.Item(0);
            CHECK(first.role == Ui::UiAccessibilityRole::ListItem);
            CHECK(first.nameSource == Ui::UiAccessibilityTextSource::UserContent);
            CHECK(first.state.Has(Ui::UiAccessibilityStateFlag::Focused));
            CHECK_FALSE(browser.Item(2));
            CHECK_FALSE(browser.Move(SaveBrowserMove::Previous));
            CHECK(browser.Move(SaveBrowserMove::Next));
            CHECK_FALSE(browser.Move(SaveBrowserMove::Next));
            CHECK_FALSE(browser.Item(0)->state.Has(Ui::UiAccessibilityStateFlag::Focused));
            CHECK(browser.Item(1)->state.Has(Ui::UiAccessibilityStateFlag::Selected));
            auto sorted = SaveGameBrowser::Open(f.View(2), f.host.runtimeRevision,
                                                {.sort = SaveManagerSlotSort::SavedAt, .direction = SaveManagerSortDirection::Descending})
                              .Value();
            REQUIRE(sorted.Focus(first.selection).HasValue());
            CHECK(sorted.Item(1)->state.Has(Ui::UiAccessibilityStateFlag::Focused));
            auto small = SaveGameBrowser::Open(view, f.host.runtimeRevision, {.maximumRows = 1}).Value();
            REQUIRE(small.Page().next);
            CHECK_FALSE(small.Move(SaveBrowserMove::Next));
            CHECK(small.Focus(browser.Item(1)->selection).HasError());
            auto empty = SaveGameBrowser::Open(view, f.host.runtimeRevision, {.filter = {.nameContains = "absent"}}).Value();
            CHECK_FALSE(empty.Item(0));
            CHECK_FALSE(empty.Move(SaveBrowserMove::Next));
            CheckError(empty.Intent(SaveBrowserAction::Load), SaveErrors::CommandTargetUnavailable);
            CHECK(SaveGameBrowser::Open(view, f.host.runtimeRevision, {.maximumRows = 129}).HasError());
        }

        TEST_CASE("Save browser confirmation is bound to the exact prompt and consumed only once", "[save][browser]") {
            Fixture f;
            const auto view = f.View();
            auto browser = SaveGameBrowser::Open(view, f.host.runtimeRevision).Value();
            const auto action = browser.Intent(SaveBrowserAction::Overwrite).Value();
            const auto submission = browser.Submit(f.commands, view, action, Operation());
            REQUIRE(submission.HasValue());
            CHECK(submission.Value().disposition == SaveCommandDisposition::ConfirmationRequired);
            REQUIRE(browser.Prompt());
            const auto old = *browser.Prompt();
            CHECK(f.arbiter.QueuedCount() == 0);
            browser.Dismiss();
            CheckError(browser.Confirm(f.commands, view, old, Operation(2)), SaveErrors::CommandStale);
            REQUIRE(browser.Submit(f.commands, view, action, Operation(3)).HasValue());
            CheckError(browser.Confirm(f.commands, view, old, Operation(4)), SaveErrors::CommandStale);
            REQUIRE(browser.Prompt());
            const auto current = *browser.Prompt();
            const auto confirmed = browser.Confirm(f.commands, view, current, Operation(5));
            REQUIRE(confirmed.HasValue());
            CHECK(confirmed.Value().disposition == SaveCommandDisposition::Admitted);
            CHECK(confirmed.Value().target.generation == Id<SlotGenerationId>(10));
            CheckError(browser.Confirm(f.commands, view, current, Operation(6)), SaveErrors::CommandStale);
            CHECK(f.arbiter.QueuedCount() == 1);
        }

        TEST_CASE("Save browser keeps a pending confirmation modal until the owner responds", "[save][browser]") {
            Fixture f;
            const auto view = f.View();
            auto browser = SaveGameBrowser::Open(view, f.host.runtimeRevision).Value();
            const auto overwrite = browser.Intent(SaveBrowserAction::Overwrite).Value();
            const auto load = browser.Intent(SaveBrowserAction::Load).Value();
            REQUIRE(browser.Submit(f.commands, view, overwrite, Operation()).HasValue());
            const auto pending = browser.Prompt();
            REQUIRE(pending);
            CHECK(pending->Role == Ui::UiAccessibilityRole::Dialog);
            CHECK(pending->State.Has(Ui::UiAccessibilityStateFlag::Modal));
            CHECK_FALSE(browser.Item(0)->state.Has(Ui::UiAccessibilityStateFlag::Focused));
            CHECK(browser.Item(0)->state.Has(Ui::UiAccessibilityStateFlag::Selected));
            CHECK_FALSE(browser.Move(SaveBrowserMove::Next));
            CheckError(browser.Focus(browser.Item(1)->selection), SaveErrors::OperationInProgress);
            CheckError(browser.Submit(f.commands, view, load, Operation(2, SaveOperationKind::Load)), SaveErrors::OperationInProgress);
            CHECK(browser.Prompt() == pending);
            CHECK(f.arbiter.QueuedCount() == 0);
            browser.Dismiss();
            CHECK(browser.Item(0)->state.Has(Ui::UiAccessibilityStateFlag::Focused));
            CHECK(browser.Move(SaveBrowserMove::Next));
        }

        TEST_CASE("Save browser rejects stale or denied actions before any work is queued", "[save][browser]") {
            Fixture f;
            const auto view = f.View();
            auto browser = SaveGameBrowser::Open(view, f.host.runtimeRevision).Value();
            auto action = browser.Intent(SaveBrowserAction::Overwrite).Value();
            SECTION("publication changed while waiting for confirmation") {
                REQUIRE(browser.Submit(f.commands, view, action, Operation()).HasValue());
                REQUIRE(browser.Prompt());
                CheckError(browser.Confirm(f.commands, f.View(2), *browser.Prompt(), Operation(2)), SaveErrors::CommandStale);
                CHECK_FALSE(browser.Prompt());
            }
            SECTION("owner revoked permission after the prompt") {
                REQUIRE(browser.Submit(f.commands, view, action, Operation()).HasValue());
                REQUIRE(browser.Prompt());
                f.host.authority = SaveCommandAuthority::Denied;
                CheckError(browser.Confirm(f.commands, view, *browser.Prompt(), Operation(2)), SaveErrors::CommandDenied);
            }
            SECTION("delayed input cannot target a different focused row") {
                REQUIRE(browser.Move(SaveBrowserMove::Next));
                CheckError(browser.Submit(f.commands, view, action, Operation()), SaveErrors::CommandStale);
            }
            SECTION("generation changed on the host") {
                f.host.catalog.entries[0] = Entry(1, 11);
                CheckError(browser.Submit(f.commands, view, action, Operation()), SaveErrors::CommandStale);
            }
            SECTION("runtime changed on the host") {
                ++f.host.runtimeRevision;
                CheckError(browser.Submit(f.commands, view, action, Operation()), SaveErrors::CommandStale);
            }
            SECTION("forged generation") {
                action.generation = Id<SlotGenerationId>(20);
                CheckError(browser.Submit(f.commands, view, action, Operation()), SaveErrors::CommandStale);
            }
            CHECK(f.arbiter.QueuedCount() == 0);
        }

        TEST_CASE("Save browser admits new manual saves and loads only through trusted command policy", "[save][browser]") {
            Fixture f;
            const auto view = f.View();
            auto browser = SaveGameBrowser::Open(view, f.host.runtimeRevision).Value();
            SECTION("new slot") {
                const auto action = browser.Intent(SaveBrowserAction::Create, Id<SaveGameSlotId>(3)).Value();
                const auto result = browser.Submit(f.commands, view, action, Operation());
                REQUIRE(result.HasValue());
                CHECK_FALSE(result.Value().target.generation);
            }
            SECTION("load") {
                const auto action = browser.Intent(SaveBrowserAction::Load).Value();
                REQUIRE(browser.Submit(f.commands, view, action, Operation(1, SaveOperationKind::Load)).HasValue());
            }
            CHECK(f.arbiter.QueuedCount() == 1);
        }

        TEST_CASE("Save browser presents a conflict without dispatch and matches progress to exact generations", "[save][browser]") {
            Fixture f;
            f.host.catalog.entries[0].publication.cloudState = SaveSlotCloudState::Conflict;
            const SaveManagerOperationSource job{.snapshot = {.operation = 7,
                                                              .state = SaveOperationState::Running,
                                                              .progress = {.completedUnits = 1, .totalUnits = 4}},
                                                 .slot = Id<SaveGameSlotId>(2),
                                                 .generation = Id<SlotGenerationId>(20)};
            const auto view = f.View(1, std::span{&job, 1});
            auto browser = SaveGameBrowser::Open(view, f.host.runtimeRevision).Value();
            REQUIRE(browser.Item(0)->message == SaveBrowserMessage::ReviewConflict);
            CheckError(browser.Intent(SaveBrowserAction::Overwrite), SaveErrors::CommandIneligible);
            const auto busy = *browser.Item(1);
            REQUIRE(busy.activity);
            CHECK(busy.activity->progress.Fraction() == 0.25);
            CHECK(busy.state.Has(Ui::UiAccessibilityStateFlag::Busy));
            f.host.catalog.entries[1] = Entry(2, 21);
            ++f.host.catalog.revision;
            auto next = SaveGameBrowser::Open(f.View(2, std::span{&job, 1}), f.host.runtimeRevision).Value();
            CHECK_FALSE(next.Item(1)->activity);
            CHECK(next.Focus(busy.selection).HasError());
            CHECK(f.arbiter.QueuedCount() == 0);
        }
    }  // namespace
}  // namespace Horo::Runtime
